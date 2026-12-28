#include "AcWinterAudio.h"

#include "AcBridgeLog.h"
#include "Async/Async.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Sound/SoundClass.h"
#include "Util/AcWindGust.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

static TAutoConsoleVariable<float> CVarSnowCrunchVolume(TEXT("ac.audio.SnowCrunchVolume"), 1.0f,
	TEXT("Footsteps on settled Winter snow on the World bus. Zero silences them."));
static TAutoConsoleVariable<float> CVarLeafScuffVolume(TEXT("ac.audio.LeafScuffVolume"), 1.0f,
	TEXT("Footsteps through visible Autumn litter on the World bus. Zero silences them."));
static TAutoConsoleVariable<float> CVarWinterBedVolume(TEXT("ac.audio.WinterBedVolume"), 1.0f,
	TEXT("The Winter ambience bed on the Ambience bus. Zero silences it and gives the ambience back to the region."));

// A teleport or a portal moves the body farther than any stride in one frame.
static constexpr float MaxStrideTravelCm = 600.0f;
static constexpr float BedFadeSeconds = 3.0f;
static constexpr float BedLevel = 0.234f; // -3.5 dB at full wind, before the Ambience bus.
static constexpr float CrunchLevel = 0.17782794f; // -15 dB on the Winter crunch set, matched to shallow wading.
static constexpr float LeafScuffTrim = 0.12589254f; // -18 dB on the softer, peak-limited leaf takes.
static constexpr int32 MaxStepVoices = 3;
// A crunch lasts a walking stride. The next foot down fades it out this fast, so a run stays crisp without clicks.
static constexpr float CrunchFadeSeconds = 0.08f;

bool FAcStepPace::Advance(float StepSeconds)
{
	// The first step, or the first after a pause: nothing to be quick about yet.
	constexpr float PauseSeconds = 0.6f;
	if (StepSeconds <= 0.0f || StepSeconds > PauseSeconds)
	{
		AverageSeconds = 0.0f;
		bQuick = false;
		return false;
	}
	AverageSeconds = AverageSeconds > 0.0f ? FMath::Lerp(AverageSeconds, StepSeconds, 0.3f) : StepSeconds;
	bQuick = AverageSeconds < (bQuick ? LeaveSeconds : EnterSeconds);
	return bQuick;
}

float FAcStepPace::GetQuickGain() const
{
	// The quick takes are stored 6 dB down for headroom. At the slow end they come close to the full crunch.
	constexpr float FastestSeconds = 0.105f;
	return 2.0f * FMath::Lerp(1.0f, 1.4f, FMath::Clamp((AverageSeconds - FastestSeconds) / (LeaveSeconds - FastestSeconds),
		0.0f, 1.0f));
}

bool FAcSeasonStride::Advance(const FVector& BodyAbsoluteCm, bool bEnabled, float DeltaSeconds,
	const FAcFootfall& Footfall)
{
	if (DeltaSeconds <= 0.0f)
	{
		return false;
	}
	const float Travel = bHaveBody ? FVector::Dist2D(BodyAbsoluteCm, LastBody) : 0.0f;
	LastBody = BodyAbsoluteCm;
	bHaveBody = true;
	if (Travel > MaxStrideTravelCm)
	{
		Speed = 0.0f;
		Phase = 0.0f;
		bMoving = false;
		return false;
	}
	Speed = FMath::Lerp(Speed, Travel / DeltaSeconds, FMath::Min(1.0f, DeltaSeconds * 8.0f));
	// A longer stride as the pace rises, so a run is quicker than a walk but never a drum roll.
	const float Effort = FMath::Min(Speed / 700.0f, 1.0f);
	// Shape each stride by speed before the bank trim.
	Gain = FMath::Lerp(1.4f, 2.2f, FMath::Sqrt(Effort));
	if (Footfall.bAirborne)
	{
		// No feet on the ground: nothing crunches until one lands, and the fallback stride starts again after it.
		Phase = 0.0f;
		bMoving = false;
		return false;
	}
	if (Footfall.bClocked)
	{
		// The drawn animation decides: a step exactly when a foot it shows comes down.
		Phase = 0.0f;
		bMoving = Footfall.bPlant;
		return bEnabled && Footfall.bPlant;
	}
	if (!bEnabled || Speed <= (bMoving ? StopSpeedCmPerSecond : StartSpeedCmPerSecond))
	{
		// Standing still or stepping off the snow lets the last crunch finish; the next stride starts fresh.
		Phase = 0.0f;
		bMoving = false;
		return false;
	}
	const float StepsPerSecond = FMath::Clamp(Speed / FMath::Lerp(130.0f, 200.0f, Effort), 0.8f, 3.0f);
	if (!bMoving)
	{
		bMoving = true;
		Phase = 0.0f;
		return true;
	}
	Phase += StepsPerSecond * FMath::Min(DeltaSeconds, 0.1f);
	if (Phase < 1.0f)
	{
		return false;
	}
	Phase -= 1.0f;
	return true;
}

void UAcWinterAudio::BeginLoad()
{
	Pending = Async(EAsyncExecution::ThreadPool, []()
	{
		FBank Bank;
		AcPreparedSounds::Load(AcPreparedSounds::ShippedDirectory(TEXT("Winter")), Bank.Sounds, Bank.Error);
		TArray<AcPreparedSounds::FSound> Autumn;
		FString Error;
		if (AcPreparedSounds::Load(AcPreparedSounds::ShippedDirectory(TEXT("Autumn")), Autumn, Error))
		{
			Bank.Sounds.Append(MoveTemp(Autumn));
		}
		else
		{
			UE_LOG(LogAcAudio, Warning, TEXT("[audio] Autumn sounds unavailable: %s"), *Error);
		}
		return Bank;
	});
}

void UAcWinterAudio::ConsumeBank()
{
	if (!Pending.IsValid() || !Pending.IsReady())
	{
		return;
	}
	FBank Bank = Pending.Consume();
	for (AcPreparedSounds::FSound& Sound : Bank.Sounds)
	{
		UAcRuntimeSoundWave* Wave = NewObject<UAcRuntimeSoundWave>(this);
		if (Sound.Role == TEXT("bed"))
		{
			Wave->InitializeFromRuntimeData(MoveTemp(Sound.Data), EAcRuntimeSoundPlayback::Loop);
			Bed = Wave;
		}
		else if (Sound.Role == TEXT("crunch"))
		{
			Wave->InitializeFromRuntimeData(MoveTemp(Sound.Data));
			Crunches.Add(Wave);
		}
		else if (Sound.Role == TEXT("quick"))
		{
			Wave->InitializeFromRuntimeData(MoveTemp(Sound.Data));
			QuickCrunches.Add(Wave);
		}
		else if (Sound.Role == TEXT("scuff"))
		{
			Wave->InitializeFromRuntimeData(MoveTemp(Sound.Data));
			Scuffs.Add(Wave);
		}
		else if (Sound.Role == TEXT("rustle") || Sound.Role == TEXT("strong_rustle"))
		{
			Wave->InitializeFromRuntimeData(MoveTemp(Sound.Data));
			(Sound.Role == TEXT("rustle") ? Rustles : StrongRustles).Add(Wave);
		}
		else if (Sound.Role == TEXT("bush"))
		{
			Wave->InitializeFromRuntimeData(MoveTemp(Sound.Data));
			BushSwishes.Add(Wave);
		}
		else if (Sound.Role == TEXT("geese"))
		{
			Wave->InitializeFromRuntimeData(MoveTemp(Sound.Data));
			Geese = Wave;
		}
	}
	if (!Bed || Crunches.IsEmpty())
	{
		UE_LOG(LogAcAudio, Warning, TEXT("[audio] incomplete Winter bank: %s"), *Bank.Error);
	}
}

void UAcWinterAudio::UpdateSteps(const FVector& BodyAbsoluteCm, bool bOnSnow, bool bAutumn, float DeltaSeconds,
	const FAcFootfall& Footfall, TFunctionRef<float()> SampleLitter, FSpawn Spawn)
{
	ConsumeBank();
	const float Trim = bAutumn ? LeafScuffTrim * CVarLeafScuffVolume.GetValueOnGameThread() :
		CrunchLevel * CVarSnowCrunchVolume.GetValueOnGameThread();
	const TArray<TObjectPtr<UAcRuntimeSoundWave>>& Takes = bAutumn ? Scuffs : Crunches;
	if (!Stride.Advance(BodyAbsoluteCm, (bAutumn || bOnSnow) && Trim > 0.0f, DeltaSeconds, Footfall) || Takes.IsEmpty())
	{
		return;
	}
	const float Volume = bAutumn ? Trim * SampleLitter() : Trim;
	if (Volume <= 0.0f)
	{
		return;
	}
	Voices.RemoveAll([](const TWeakObjectPtr<UAudioComponent>& Voice)
	{
		return !Voice.IsValid() || !Voice->IsPlaying();
	});
	if (!bAutumn)
	{
		for (const TWeakObjectPtr<UAudioComponent>& Weak : Voices)
		{
			if (UAudioComponent* Voice = Weak.Get())
			{
				Voice->FadeOut(CrunchFadeSeconds, 0.0f);
			}
		}
		Voices.Reset();
	}
	if (Voices.Num() >= MaxStepVoices)
	{
		if (UAudioComponent* Oldest = Voices[0].Get())
		{
			Oldest->Stop();
			Oldest->DestroyComponent();
		}
		Voices.RemoveAt(0, 1, EAllowShrinking::No);
	}
	bOtherFoot = !bOtherFoot;
	const bool bQuickPace = Pace.Advance(Footfall.StepSeconds);
	if (!bAutumn && bQuickPace && !QuickCrunches.IsEmpty())
	{
		// Any of the half played longest ago, a little higher on one foot than the other: at nine steps a second
		// a repeat or a fixed level would rattle.
		const int32 Pick = FMath::RandHelper((QuickCrunches.Num() + 1) / 2);
		UAcRuntimeSoundWave* const Take = QuickCrunches[Pick];
		QuickCrunches.RemoveAt(Pick, 1, EAllowShrinking::No);
		QuickCrunches.Add(Take);
		const float Pitch = (bOtherFoot ? 1.025f : 0.975f) * FMath::FRandRange(0.97f, 1.03f);
		const float Level = Pace.GetQuickGain() * FMath::FRandRange(0.85f, 1.15f);
		UAudioComponent* const Voice = Spawn(*Take, Volume * Stride.GetGain() * Level);
		if (Voice)
		{
			Voice->SetPitchMultiplier(Pitch);
			Voices.Add(Voice);
		}
		if (AcFootstepDebugLevel() > 0)
		{
			UE_LOG(LogAcAudio, Log, TEXT("AC_FOOTSTEP audio quick take=%s step=%.3f pitch=%.3f level=%.2f started=%d"),
				*Take->GetName(), Footfall.StepSeconds, Pitch, Level, Voice ? 1 : 0);
		}
		return;
	}
	// Never the same take twice in a row.
	int32& Last = bAutumn ? LastScuff : LastCrunch;
	Last = Last == INDEX_NONE ? FMath::RandHelper(Takes.Num()) :
		(Last + FMath::RandRange(1, FMath::Max(1, Takes.Num() - 1))) % Takes.Num();
	UAudioComponent* const Voice = Spawn(*Takes[Last], Volume * Stride.GetGain());
	if (Voice)
	{
		Voices.Add(Voice);
	}
	if (AcFootstepDebugLevel() > 0)
	{
		UE_LOG(LogAcAudio, Log, TEXT("AC_FOOTSTEP audio %s take=%d started=%d step=%.3f"),
			bAutumn ? TEXT("scuff") : TEXT("crunch"), Last + 1, Voice ? 1 : 0, Footfall.StepSeconds);
	}
}

float FAcWinterWindMix::Level() const
{
	constexpr float PeakSpeed = AcWindGust::SteadyAirCmPerSecond + AcWindGust::GustAirCmPerSecond;
	const float Pressure = FMath::Clamp(AirSpeedCmPerSecond / PeakSpeed, 0.0f, 1.0f);
	const float Storm = FMath::SmoothStep(0.4f, 0.8f, Pressure);
	const float Fullness = FMath::Clamp(FMath::Max3(Night, Precipitation, Storm), 0.0f, 1.0f);
	const float Exposure = FMath::Lerp(1.0f, 0.18f, FMath::Clamp(Shelter, 0.0f, 1.0f));
	return BedLevel * FMath::Lerp(0.02f, 1.0f, Pressure) * FMath::Lerp(0.7f, 1.0f, Fullness) * Exposure;
}

bool UAcWinterAudio::UpdateBed(UWorld& World, USoundClass& Bus, bool bWinterGround, const FAcWinterWindMix& Mix)
{
	ConsumeBank();
	const float Volume = CVarWinterBedVolume.GetValueOnGameThread();
	const bool bWasActive = bBedActive;
	bBedActive = bWinterGround && Bed && Volume > 0.0f;
	if (!bBedActive)
	{
		if (bWasActive && BedVoice)
		{
			BedVoice->FadeOut(BedFadeSeconds, 0.0f);
		}
		return false;
	}
	if (BedVoice && BedVoice->GetWorld() != &World)
	{
		StopBed();
		bBedActive = true;
	}
	if (!BedVoice)
	{
		FAudioDevice::FCreateComponentParams Params(&World);
		Params.bAutoDestroy = false;
		BedVoice = FAudioDevice::CreateComponent(Bed, Params);
		if (!BedVoice)
		{
			bBedActive = false;
			return false;
		}
		BedVoice->SoundClassOverride = &Bus;
		BedVoice->bAllowSpatialization = false;
	}
	// Keep the loop and its region ownership through lulls. Modulate the voice
	// independently so a gust never restarts or interrupts the season fade.
	const bool bStart = !bWasActive || !BedVoice->IsPlaying();
	const float Target = Mix.Level();
	WindLevel = bStart ? Target : FMath::FInterpTo(WindLevel, Target, World.GetDeltaSeconds(),
		Target > WindLevel ? 4.0f : 1.25f);
	BedVoice->SetVolumeMultiplier(Volume * WindLevel);
	if (bStart)
	{
		BedVoice->FadeIn(BedFadeSeconds, 1.0f);
	}
	return true;
}

void UAcWinterAudio::StopBed()
{
	if (BedVoice)
	{
		BedVoice->Stop();
		BedVoice->DestroyComponent();
		BedVoice = nullptr;
	}
	bBedActive = false;
}

void UAcWinterAudio::Stop()
{
	StopGeese();
	StopRustle();
	DestroyMoundAudioPool();
	StopBed();
	Stride = FAcSeasonStride();
	Pace = FAcStepPace();
	Footfalls.Reset();
	for (const TWeakObjectPtr<UAudioComponent>& Weak : Voices)
	{
		if (UAudioComponent* Voice = Weak.Get())
		{
			Voice->Stop();
			Voice->DestroyComponent();
		}
	}
	Voices.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterWindTest, "Mattekar.Audio.WinterWind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterWindTest::RunTest(const FString&)
{
	FAcWinterWindMix Mix;
	const float Calm = Mix.Level();
	Mix.AirSpeedCmPerSecond = 70.0f;
	const float Breeze = Mix.Level();
	TestTrue(TEXT("Calm nearly subsides"), Calm < 0.005f && Calm < Breeze);
	Mix.AirSpeedCmPerSecond = 160.0f;
	const float Gust = Mix.Level();
	TestTrue(TEXT("Wind rises with the passing front"), Gust > Breeze * 2.0f);
	Mix.Night = 1.0f;
	TestTrue(TEXT("Night fills out the same gust"), Mix.Level() > Gust);
	Mix.Night = 0.0f;
	Mix.Precipitation = 0.6f;
	TestTrue(TEXT("Snow fills out the same gust"), Mix.Level() > Gust);
	Mix.Shelter = 1.0f;
	TestTrue(TEXT("Under an eave the wind recedes"), Mix.Level() < Breeze);
	Mix.Shelter = 0.0f;
	Mix.AirSpeedCmPerSecond = 600.0f;
	TestTrue(TEXT("Storm peaks are capped at the reduced base"), FMath::IsNearlyEqual(Mix.Level(), BedLevel));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLeafScuffTest, "Mattekar.Audio.Autumn.LeafScuffs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLeafScuffTest::RunTest(const FString&)
{
	UAcWinterAudio* Audio = NewObject<UAcWinterAudio>();
	Audio->Scuffs.Add(NewObject<UAcRuntimeSoundWave>(Audio));
	FVector Body = FVector::ZeroVector;
	int32 Samples = 0;
	int32 Steps = 0;
	float Peak = 0.0f;
	auto Walk = [&](bool bAutumn, float Coverage)
	{
		for (int32 Index = 0; Index < 150; ++Index)
		{
			Body.X += 5.0;
			Audio->UpdateSteps(Body, false, bAutumn, 0.02f, FAcFootfall{},
				[&]() { ++Samples; return Coverage; },
				[&](USoundWave&, float Level) -> UAudioComponent*
				{
					++Steps;
					Peak = FMath::Max(Peak, Level);
					return nullptr;
				});
		}
	};
	Walk(false, 1.0f);
	TestEqual(TEXT("Default does not query litter"), Samples, 0);
	Walk(true, 0.0f);
	TestEqual(TEXT("No leaf layer on bare ground"), Steps, 0);
	TestTrue(TEXT("Sample at stride cadence"), Samples > 0 && Samples < 10);
	Walk(true, 1.0f);
	TestTrue(TEXT("A few quiet scuffs when crossing a drift"), Steps > 0 && Steps < 10 && Peak < 0.3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterAudioTest, "Mattekar.Audio.WinterCrunch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterAudioTest::RunTest(const FString& Parameters)
{
	FAcSeasonStride Stride;
	FVector Body = FVector::ZeroVector;
	constexpr float Dt = 0.02f;
	const auto Tick = [&](float SpeedCmPerSecond, bool bOnSnow)
	{
		Body.X += SpeedCmPerSecond * Dt;
		return Stride.Advance(Body, bOnSnow, Dt);
	};
	const auto CountSteps = [&](float SpeedCmPerSecond, bool bOnSnow, float Seconds)
	{
		int32 Steps = 0;
		for (float Time = 0.0f; Time < Seconds; Time += Dt)
		{
			Steps += Tick(SpeedCmPerSecond, bOnSnow) ? 1 : 0;
		}
		return Steps;
	};

	TestEqual(TEXT("Standing on snow is quiet"), CountSteps(0.0f, true, 2.0f), 0);
	TestEqual(TEXT("Small pose shifts are quiet"), CountSteps(20.0f, true, 2.0f), 0);
	// Leaves the smoothed pace high, as walking off a road onto snow would; the off-snow case below covers that.
	TestEqual(TEXT("Bare ground is quiet"), CountSteps(400.0f, false, 2.0f), 0);
	const int32 Walk = CountSteps(250.0f, true, 4.0f);
	const float WalkGain = Stride.GetGain();
	TestTrue(TEXT("Walking crunches at a walking pace"), Walk >= 6 && Walk <= 10);
	CountSteps(0.0f, true, 1.0f);
	const int32 Run = CountSteps(800.0f, true, 4.0f);
	TestTrue(TEXT("Running crunches faster than walking"), Run > Walk && Run <= 13);
	TestTrue(TEXT("Running is louder than walking"), Stride.GetGain() > WalkGain);
	TestEqual(TEXT("Stepping off the snow stops the crunch"), CountSteps(800.0f, false, 1.0f), 0);
	TestTrue(TEXT("Stepping back on crunches at once"), Tick(800.0f, true));

	// A teleport is not a stride: no crunch, and the next real stride starts from rest.
	Body.X += 50000.0f;
	TestFalse(TEXT("A teleport makes no crunch"), Stride.Advance(Body, true, Dt));
	TestEqual(TEXT("Standing after a teleport is quiet"), CountSteps(0.0f, true, 1.0f), 0);

	// #8649: a jump that carries the body sideways is not a stride, from the timer or the animation.
	CountSteps(800.0f, true, 1.0f);
	FAcFootfall Air;
	Air.bAirborne = true;
	int32 AirSteps = 0;
	for (int32 Index = 0; Index < 50; ++Index)
	{
		Body.X += 800.0f * Dt;
		AirSteps += Stride.Advance(Body, true, Dt, Air) ? 1 : 0;
	}
	TestEqual(TEXT("No crunch while airborne"), AirSteps, 0);
	Air.bClocked = true;
	Air.bPlant = true;
	TestFalse(TEXT("No crunch for a plant in the air"), Stride.Advance(Body, true, Dt, Air));

	// #8649: with the drawn animation's plants, a crunch is exactly a plant, whatever the pace.
	FAcFootfall Clocked;
	Clocked.bClocked = true;
	int32 ClockedSteps = 0;
	for (int32 Index = 0; Index < 100; ++Index)
	{
		Body.X += 1400.0f * Dt;
		Clocked.bPlant = Index % 6 == 0;
		ClockedSteps += Stride.Advance(Body, true, Dt, Clocked) ? 1 : 0;
	}
	TestEqual(TEXT("One crunch per plant"), ClockedSteps, 17);
	Clocked.bPlant = true;
	TestFalse(TEXT("A plant off the snow is quiet"), Stride.Advance(Body, false, Dt, Clocked));

	// #9825: the time between steps picks the takes, and a pace near the limit keeps the set it has.
	FAcStepPace Pace;
	const auto Quick = [&Pace](float StepSeconds, float JitterSeconds)
	{
		int32 Steps = 0;
		for (int32 Index = 0; Index < 40; ++Index)
		{
			const bool bQuick = Pace.Advance(StepSeconds + (Index % 2 ? JitterSeconds : -JitterSeconds));
			Steps += bQuick ? 1 : 0;
		}
		return Steps;
	};
	TestEqual(TEXT("A normal run keeps the full crunches"), Quick(0.25f, 0.02f), 0);
	TestEqual(TEXT("So does a pace just above the limit"), Quick(0.162f, 0.015f), 0);
	TestTrue(TEXT("The fastest run changes within a few steps"), Quick(0.108f, 0.015f) >= 34);
	const float FastestGain = Pace.GetQuickGain();
	TestEqual(TEXT("Once quick, the same middle pace stays quick"), Quick(0.162f, 0.015f), 40);
	TestTrue(TEXT("Closer steps are softer"), FastestGain < Pace.GetQuickGain());
	TestTrue(TEXT("Slowing to a run goes back to the full crunches"), Quick(0.25f, 0.02f) <= 2);
	Quick(0.108f, 0.0f);
	TestFalse(TEXT("The first step after a pause is a full crunch"), Pace.Advance(1.2f));
	return true;
}
#endif
