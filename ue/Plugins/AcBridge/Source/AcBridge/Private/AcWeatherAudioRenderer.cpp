#include "AcWeatherAudioRenderer.h"

#include "AcRuntimeSound.h"            // UAcRuntimeSoundWave (runtime PCM, looping or one-shot)
#include "AcWeatherDomain.h"           // UAcWeatherDomain public seam + FAcThunderTrigger
#include "AcWeatherSoundBank.h"        // the prepared recordings + AcWeatherAudio presentation rules
#include "AcAudioEnvironmentPolicy.h"  // FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape
#include "AcFrameContext.h"            // FAcFrameContextV2
#include "AcBridgeLog.h"

#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"
#include "Components/AudioComponent.h"
#include "AudioDevice.h" // FAudioDevice::CreateComponent
#include "Async/Async.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

#include "ac_bridge_protocol.h" // Ctx.Frame->weather.weather_epoch (kept out of the UCLASS header)

void UAcWeatherAudioRenderer::BeginLoadSounds()
{
	if (PendingBank.IsValid() || RainLoopSound)
	{
		return;
	}
	// A few MB of PCM: read and parse on the thread pool so world start never waits on it. The task
	// touches no UObject; ConsumeLoadedSounds builds the waves on the game thread.
	PendingBank = Async(EAsyncExecution::ThreadPool, []()
	{
		FString Error;
		FBankPtr Bank = FAcWeatherSoundBank::LoadShipped(Error);
		return TPair<FBankPtr, FString>(MoveTemp(Bank), MoveTemp(Error));
	});
}

void UAcWeatherAudioRenderer::ConsumeLoadedSounds()
{
	if (!PendingBank.IsValid() || !PendingBank.IsReady())
	{
		return;
	}
	const TPair<FBankPtr, FString> Result = PendingBank.Consume();
	const FBankPtr& Bank = Result.Key;
	if (!Bank)
	{
		// Weather simply stays silent; nothing else depends on these sounds.
		UE_LOG(LogAcAudio, Warning, TEXT("[audio] weather sounds unavailable, rain and thunder stay silent: %s"),
			*Result.Value);
		return;
	}
	const auto MakeWave = [this](const FAcRuntimeSoundData& Data, EAcRuntimeSoundPlayback Playback)
	{
		UAcRuntimeSoundWave* Wave = NewObject<UAcRuntimeSoundWave>(this);
		Wave->InitializeFromRuntimeData(Data, Playback);
		return Wave;
	};
	RainLoopSound = MakeWave(Bank->GetRain(), EAcRuntimeSoundPlayback::Loop);
	for (const FAcRuntimeSoundData& Take : Bank->GetThunder(EAcThunderRange::Near))
	{
		ThunderNearSounds.Add(MakeWave(Take, EAcRuntimeSoundPlayback::OneShot));
	}
	for (const FAcRuntimeSoundData& Take : Bank->GetThunder(EAcThunderRange::Far))
	{
		ThunderFarSounds.Add(MakeWave(Take, EAcRuntimeSoundPlayback::OneShot));
	}
	UE_LOG(LogAcAudio, Log, TEXT("[audio] weather sounds loaded: rain bed %.1f s, thunder near=%d far=%d"),
		static_cast<float>(Bank->GetRain().FrameCount) / FMath::Max(1, Bank->GetRain().SampleRate),
		ThunderNearSounds.Num(), ThunderFarSounds.Num());
}

void UAcWeatherAudioRenderer::Stop()
{
	// Silence the rain bed and drop any scheduled-but-unsounded thunder. Called on out-of-world, a weather
	// epoch change (reload), and teardown. The rain component is kept (reused) but stopped; PendingThunder
	// is cleared so a reload's stale strikes never sound.
	if (WeatherRainAudio)
	{
		WeatherRainAudio->Stop();
	}
	bWeatherRainPlaying = false;
	PendingThunder.Reset();
	StopActiveThunder();
}

void UAcWeatherAudioRenderer::Reset()
{
	// Full teardown for UAcAudioDomain::Deinitialize: stop the rig, then destroy the persistent rain component.
	Stop();
	if (WeatherRainAudio)
	{
		WeatherRainAudio->DestroyComponent();
	}
	WeatherRainAudio = nullptr;
}

void UAcWeatherAudioRenderer::StopActiveThunder()
{
	// Stop AND destroy every in-progress thunder one-shot, then clear the list. Stop() alone does not
	// trigger bAutoDestroy (that fires only on natural playback completion), so a canceled thunder would
	// otherwise leak its registered component (rv-15572-9 #1). DestroyComponent is safe
	// on a stale weak ref (guarded by Get()).
	for (const TWeakObjectPtr<UAudioComponent>& T : ActiveThunder)
	{
		if (UAudioComponent* Comp = T.Get())
		{
			Comp->Stop();
			Comp->DestroyComponent();
		}
	}
	ActiveThunder.Reset();
}

void UAcWeatherAudioRenderer::Update(const FAcFrameContextV2& Ctx, UAcWeatherDomain* Weather,
	USoundClass* WeatherBus, bool bMattekarAudible)
{
	// ADR 0025 P3 PR-F: this renders weather audio (rain bed + thunder) on the Weather bus, driven by
	// UAcWeatherDomain's public seam. Independent of the client-sound REPLAY ownership -- Mattekar's own
	// weather audio plays whenever weather is active, whether or not the client is suppressed. The audible
	// owner gate (bMattekarAudible) and the authored Weather bus are resolved by the owning domain.
	ConsumeLoadedSounds();
	UWorld* const World = Ctx.World;
	if (!bMattekarAudible || !Ctx.bInWorld || World == nullptr || Weather == nullptr ||
		GEngine == nullptr || !GEngine->UseSound())
	{
		// Drain + discard the producer queue so it cannot accumulate/overflow while weather audio is
		// unavailable (e.g. global audio off while in-world), which would otherwise burst-render stale due
		// records when it re-enables (rv-15572-9 #3). Weather may be null here, so guard it.
		if (Weather != nullptr)
		{
			TArray<FAcThunderTrigger> Discard;
			Weather->DrainThunderTriggers(Discard);
		}
		Stop();
		return;
	}

	// Weather epoch (from the client frame) tracks a reload: on a change, drop the rain rig + stale thunder.
	const uint32 WeatherEpoch = Ctx.Frame ? Ctx.Frame->weather.weather_epoch : 0u;
	if (WeatherEpoch != WeatherAudioEpoch)
	{
		Stop();
		WeatherAudioEpoch = WeatherEpoch;
	}
	if (!FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape(Ctx.WorldPresentation().bSuppressOverworld))
	{
		// The weather domain retains the exterior state so surfaces visible through openings keep reacting,
		// but an enclosed listener gets no local rain bed or thunder. Drain while ineligible so stale strikes
		// cannot burst after leaving the interior.
		TArray<FAcThunderTrigger> Discard;
		Weather->DrainThunderTriggers(Discard);
		Stop();
		return;
	}

	const bool bAudioOn = Weather->IsWeatherAudioEnabled();
	if (WeatherBus == nullptr)
	{
		// A missing authored route must fail closed. Drain producer events so a repaired/reloaded graph
		// cannot burst-render stale thunder, and never let weather audio fall through to master.
		TArray<FAcThunderTrigger> Discard;
		Weather->DrainThunderTriggers(Discard);
		Stop();
		return;
	}

	// --- Rain bed: a looping voice, volume from the rain seam, low-pass from shelter (silent until the
	// recordings have loaded) ---
	const float RainIntensity = Weather->GetSurfaceRainIntensity();
	const float Shelter = Weather->GetShelterAmount();
	if (bAudioOn && RainLoopSound && RainIntensity > 0.01f && World->bAllowAudioPlayback &&
		!World->IsNetMode(NM_DedicatedServer))
	{
		if (!WeatherRainAudio)
		{
			// Persistent looping bed: bAutoDestroy=false so it survives across ticks (reused, stopped on
			// reset). FAudioDevice::CreateComponent is the same factory SpawnBusVoice uses (device-wired).
			FAudioDevice::FCreateComponentParams Params(World);
			Params.bAutoDestroy = false;
			WeatherRainAudio = FAudioDevice::CreateComponent(RainLoopSound, Params);
			if (WeatherRainAudio)
			{
				WeatherRainAudio->bAllowSpatialization = false; // 2D bed
				WeatherRainAudio->bIsUISound = false;
				WeatherRainAudio->SoundClassOverride = WeatherBus;
			}
		}
		if (WeatherRainAudio)
		{
			WeatherRainAudio->SetVolumeMultiplier(AcWeatherAudio::RainVolume(RainIntensity));
			WeatherRainAudio->SetLowPassFilterEnabled(true);
			WeatherRainAudio->SetLowPassFilterFrequency(AcWeatherAudio::RainLowPassHz(Shelter));
			if (!WeatherRainAudio->IsPlaying())
			{
				WeatherRainAudio->Play();
			}
			bWeatherRainPlaying = true;
		}
	}
	else if (WeatherRainAudio)
	{
		// Stop the persistent source while muted instead of leaving a zero-volume voice consuming mixer
		// work. The component remains reusable when rain returns.
		WeatherRainAudio->Stop();
		bWeatherRainPlaying = false;
	}

	// Prune finished thunder one-shots (bAutoDestroy reaps them -> the weak ref goes stale / stops playing),
	// so ActiveThunder only holds voices we could still need to stop on a reset.
	ActiveThunder.RemoveAll([](const TWeakObjectPtr<UAudioComponent>& T)
	{
		const UAudioComponent* C = T.Get();
		return C == nullptr || !C->IsPlaying();
	});

	// --- Thunder ---
	// CANCEL all scheduled + in-flight thunder when it must be silenced NOW: thunder scheduling is
	// INELIGIBLE (Weather Effects off / lightning off / invalid frame -- IsLightningActive) OR the
	// ac.weather.Audio gate is off. Both are "silence weather audio entirely" (rv-15572-8 #2 / -9 #2):
	// stop+destroy active thunder, clear pending, and drain-discard the producer queue so nothing replays.
	if (!Weather->IsLightningActive() || !bAudioOn)
	{
		TArray<FAcThunderTrigger> Discard;
		Weather->DrainThunderTriggers(Discard);
		PendingThunder.Reset();
		StopActiveThunder();
		return;
	}

	// Drain the weather trigger queue (same-frame; Weather ticked first), schedule each by its DUE time, and
	// render due ones on the Weather bus. Exactly-once: each trigger is drained once; a stale pre-reload
	// record (epoch mismatch) is dropped; the in-flight list is bounded (overflow = counted anomaly).
	TArray<FAcThunderTrigger> Drained;
	Weather->DrainThunderTriggers(Drained);
	for (const FAcThunderTrigger& T : Drained)
	{
		if (T.Epoch != WeatherEpoch)
		{
			continue; // stale pre-reload strike -- drop (the producer also clears on epoch change)
		}
		if (PendingThunder.Num() >= kThunderInFlightCap)
		{
			++ThunderInFlightOverflow;
			UE_LOG(LogAcAudio, Warning,
				TEXT("[audio] thunder in-flight overflow (cap=%d) -- dropping strike seq=%u (ANOMALY: should never occur in-spec)"),
				kThunderInFlightCap, T.Seq);
			continue;
		}
		PendingThunder.Add(FAcScheduledThunder{ T.DueSeconds, T.DistanceMeters, T.Exposure, T.bReduced, T.Seq,
			T.Epoch });
	}

	const float Now = Weather->GetWeatherClockSeconds();
	for (int32 i = PendingThunder.Num() - 1; i >= 0; --i)
	{
		const FAcScheduledThunder& S = PendingThunder[i];
		if (S.Epoch != WeatherEpoch)
		{
			PendingThunder.RemoveAtSwap(i); // reload between enqueue and due -> drop
			continue;
		}
		if (S.DueSeconds > Now)
		{
			continue; // not yet due -- keep scheduled (this is what preserves the distance delay)
		}
		// Due now. Render on the Weather bus iff the audio gate is on (else it is an intentional mute), the
		// strike is close enough to hear, and the recordings have loaded (else it is consumed silently).
		// The voice and take are fixed per (epoch, seq).
		const AcWeatherAudio::FAcThunderVoice Voice =
			AcWeatherAudio::ShapeThunder(S.Epoch, S.Seq, S.DistanceMeters, S.Exposure, S.bReduced);
		EAcThunderRange Range = Voice.Range;
		const int32 Take = Voice.bAudible ? AcWeatherAudio::PickThunderTake(S.Epoch, S.Seq,
			ThunderNearSounds.Num(), ThunderFarSounds.Num(), Voice.Range, Range) : INDEX_NONE;
		USoundBase* const ThunderSound = Take == INDEX_NONE ? nullptr
			: (Range == EAcThunderRange::Near ? ThunderNearSounds[Take] : ThunderFarSounds[Take]).Get();
		if (bAudioOn && ThunderSound && World->bAllowAudioPlayback && !World->IsNetMode(NM_DedicatedServer))
		{
			FAudioDevice::FCreateComponentParams Params(World);
			if (UAudioComponent* Comp = FAudioDevice::CreateComponent(ThunderSound, Params))
			{
				// bAutoDestroy must be set EXPLICITLY: CreateComponent only copies it from params when
				// bPlay=true, and we Play() manually -- without this the one-shot component would leak
				// (rv-15572-8 #1). Track it so Stop() can silence an in-progress rumble.
				Comp->bAutoDestroy = true;
				Comp->bAllowSpatialization = false; // diffuse rumble, 2D
				Comp->bIsUISound = false;
				Comp->SoundClassOverride = WeatherBus;
				Comp->SetVolumeMultiplier(Voice.Volume);
				Comp->SetLowPassFilterEnabled(true);
				Comp->SetLowPassFilterFrequency(Voice.LowPassHz);
				Comp->Play();
				if (Comp->IsPlaying())
				{
					ActiveThunder.Add(Comp);
					++ThundersRendered;
				}
				else
				{
					Comp->DestroyComponent(); // device declined -- do not leak
				}
			}
		}
		PendingThunder.RemoveAtSwap(i);
	}
}
