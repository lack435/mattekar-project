// AcAudioDomainSpatial.cpp -- Modern-only spatial extras for UAcAudioDomain (#1567): the environment
// reverb on the SMX_AcWorldReverb send bus, trace-based occlusion, and distance low-pass. Faithful and
// Original View never reach this code: their voices keep the client's dry retail mix (ADR 0025 sec 8).

#include "AcAudioDomain.h"

#include "AcFrameContext.h"
#include "AcBridgeLog.h"
#include "MattekarPlayerSettings.h" // #1570 headphones (HRTF) setting
#include "Util/AcAudioDeviceBinding.h"
#include "Util/AcMeshCollision.h" // AcUtil::IsOpaqueCameraBlocker (the camera's wall test)

#include "AudioDevice.h" // FAudioDevice::IsSpatializationPluginEnabled (#1570)
#include "AudioMixerBlueprintLibrary.h"
#include "Components/AudioComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundSubmix.h"
#include "Stats/Stats.h"
#include "SubmixEffects/AudioMixerSubmixEffectReverb.h"

// #1577: game-thread cost of the occlusion pass, on `stat AcAudio` / Insights and in a CSV profile
// (`csvprofile start` with the AcAudio category). The HRTF render cost is the engine's own
// `stat AudioMixer` "HRTF" / CSV Audio/HRTF; HrtfVoices is how many voices feed it.
CSV_DEFINE_CATEGORY(AcAudio, true);

namespace
{
	DECLARE_STATS_GROUP(TEXT("AcAudio"), STATGROUP_AcAudio, STATCAT_Advanced);
	DECLARE_CYCLE_STAT(TEXT("Voice Occlusion"), STAT_AcAudioOcclusion, STATGROUP_AcAudio);
	DECLARE_DWORD_COUNTER_STAT(TEXT("Occlusion Voices"), STAT_AcAudioOcclusionVoices, STATGROUP_AcAudio);
	DECLARE_DWORD_COUNTER_STAT(TEXT("Occlusion Traces"), STAT_AcAudioOcclusionTraces, STATGROUP_AcAudio);
	DECLARE_DWORD_COUNTER_STAT(TEXT("HRTF Voices"), STAT_AcAudioHrtfVoices, STATGROUP_AcAudio);

	// Environment reverb. Wet level and decay per environment are live-tunable; the remaining shape
	// (early/late timing, density, damping) is fixed per environment in MakeReverbSettings. The dungeon
	// defaults are the owner's listening result in a dense EnvCell dungeon (0.35 / 2.4 s was too wet).
	TAutoConsoleVariable<float> CVarReverbSend(
		TEXT("ac.audio.ReverbSend"), 1.0f,
		TEXT("Modern reverb send level per world/ambience voice into SMX_AcWorldReverb (0 = no reverb)."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarReverbWetOutdoor(
		TEXT("ac.audio.ReverbWetOutdoor"), 0.0f,
		TEXT("Modern reverb wet level outdoors (not in an EnvCell)."), ECVF_Default);
	TAutoConsoleVariable<float> CVarReverbWetBuilding(
		TEXT("ac.audio.ReverbWetBuilding"), 0.25f,
		TEXT("Modern reverb wet level in a building (an EnvCell that sees outside)."), ECVF_Default);
	TAutoConsoleVariable<float> CVarReverbWetDungeon(
		TEXT("ac.audio.ReverbWetDungeon"), 0.25f,
		TEXT("Modern reverb wet level in a dungeon (an enclosed EnvCell)."), ECVF_Default);
	TAutoConsoleVariable<float> CVarReverbDecayBuilding(
		TEXT("ac.audio.ReverbDecayBuilding"), 0.9f,
		TEXT("Modern reverb decay time (s) in a building."), ECVF_Default);
	TAutoConsoleVariable<float> CVarReverbDecayDungeon(
		TEXT("ac.audio.ReverbDecayDungeon"), 1.5f,
		TEXT("Modern reverb decay time (s) in a dungeon."), ECVF_Default);

	// Occlusion: an opaque wall between the listener and a placed voice low-passes and dips it.
	TAutoConsoleVariable<int32> CVarOcclusion(
		TEXT("ac.audio.Occlusion"), 1,
		TEXT("Modern occlusion of placed world/ambience voices behind walls (0 = off)."), ECVF_Default);
	TAutoConsoleVariable<float> CVarOcclusionLpfHz(
		TEXT("ac.audio.OcclusionLpfHz"), 1500.0f,
		TEXT("Low-pass cutoff (Hz) of a fully occluded Modern voice."), ECVF_Default);
	TAutoConsoleVariable<float> CVarOcclusionGain(
		TEXT("ac.audio.OcclusionGain"), 0.5f,
		TEXT("Linear volume of a fully occluded Modern voice (0.5 = -6 dB)."), ECVF_Default);
	TAutoConsoleVariable<float> CVarOcclusionTime(
		TEXT("ac.audio.OcclusionTime"), 0.2f,
		TEXT("Seconds for a Modern voice to move fully between clear and occluded."), ECVF_Default);

	// Distance low-pass (air absorption) on top of retail's distance level.
	TAutoConsoleVariable<int32> CVarDistanceLpf(
		TEXT("ac.audio.DistanceLpf"), 1,
		TEXT("Modern distance low-pass on placed world/ambience voices (0 = off)."), ECVF_Default);
	TAutoConsoleVariable<float> CVarDistanceLpfNearCm(
		TEXT("ac.audio.DistanceLpfNearCm"), 1500.0f,
		TEXT("Distance (UE cm) inside which a Modern voice is unfiltered."), ECVF_Default);
	TAutoConsoleVariable<float> CVarDistanceLpfFarCm(
		TEXT("ac.audio.DistanceLpfFarCm"), 6000.0f,
		TEXT("Distance (UE cm) at which a Modern voice reaches DistanceLpfFarHz."), ECVF_Default);
	TAutoConsoleVariable<float> CVarDistanceLpfFarHz(
		TEXT("ac.audio.DistanceLpfFarHz"), 5000.0f,
		TEXT("Low-pass cutoff (Hz) of a Modern voice at DistanceLpfFarCm and beyond."), ECVF_Default);

	// #1570: headphones (HRTF) override for listening tests, same convention as ac.audio.Faithful.
	TAutoConsoleVariable<int32> CVarHeadphones3D(
		TEXT("ac.audio.Headphones3D"), -1,
		TEXT("Modern headphones (HRTF) spatialization: -1 = player setting, 0 = off, 1 = on. Applies to "
		     "voices that start after the change."),
		ECVF_Default);

	constexpr float kOpenLpfHz = 20000.0f;
	// Placed voices sit at a mirrored object's origin, which is at its feet. Trace to chest height so a
	// ray grazing uneven floor or terrain does not read as a wall.
	constexpr float kOcclusionTargetHeightCm = 100.0f;
	constexpr int32 kMaxOcclusionTraceSteps = 8;

	// The interior classification already drives the P4 ambience: an EnvCell that cannot see outside
	// suppresses the overworld (a dungeon); one that can is a building.
	constexpr EAcReverbEnvironment ResolveReverbEnvironment(bool bInEnvCell, bool bSuppressOverworld)
	{
		return !bInEnvCell ? EAcReverbEnvironment::Outdoor
			: bSuppressOverworld ? EAcReverbEnvironment::Dungeon
			: EAcReverbEnvironment::Building;
	}
	static_assert(ResolveReverbEnvironment(false, false) == EAcReverbEnvironment::Outdoor);
	static_assert(ResolveReverbEnvironment(true, false) == EAcReverbEnvironment::Building);
	static_assert(ResolveReverbEnvironment(true, true) == EAcReverbEnvironment::Dungeon);

	// Move Current toward Target at a rate that crosses 0..1 in TimeSeconds.
	constexpr float StepOcclusion(float Current, float Target, float DeltaSeconds, float TimeSeconds)
	{
		const float Step = TimeSeconds > 0.0f ? DeltaSeconds / TimeSeconds : 1.0f;
		return Current < Target ? (Current + Step < Target ? Current + Step : Target)
			: (Current - Step > Target ? Current - Step : Target);
	}
	static_assert(StepOcclusion(0.0f, 1.0f, 0.1f, 0.2f) == 0.5f);
	static_assert(StepOcclusion(0.9f, 1.0f, 0.1f, 0.2f) == 1.0f);  // never overshoots
	static_assert(StepOcclusion(1.0f, 0.0f, 0.1f, 0.0f) == 0.0f);  // zero time snaps

	FSubmixEffectReverbSettings MakeReverbSettings(EAcReverbEnvironment Environment, float Wet, float Decay)
	{
		FSubmixEffectReverbSettings Settings;
		// A send-only bus: never bypass (a bypassed reverb passes its input through dry, which would
		// double every sending voice) and never pass dry. Gain 0 silences the late reflections.
		Settings.bBypass = false;
		Settings.DryLevel = 0.0f;
		Settings.WetLevel = FMath::Max(0.0f, Wet);
		Settings.Gain = 1.0f;
		Settings.DecayTime = FMath::Clamp(Decay, 0.1f, 20.0f);
		if (Environment == EAcReverbEnvironment::Dungeon)
		{
			// Stone halls: later, denser, darker tail.
			Settings.ReflectionsDelay = 0.015f;
			Settings.LateDelay = 0.03f;
			Settings.Density = 1.0f;
			Settings.Diffusion = 0.9f;
			Settings.GainHF = 0.6f;
			Settings.DecayHFRatio = 0.6f;
			Settings.ReflectionsGain = 0.4f;
			Settings.LateGain = 1.2f;
		}
		else
		{
			// Rooms (and the outdoor fallback, silent at the default wet 0): short and brighter.
			Settings.ReflectionsDelay = 0.005f;
			Settings.LateDelay = 0.012f;
			Settings.Density = 0.8f;
			Settings.Diffusion = 0.8f;
			Settings.GainHF = 0.85f;
			Settings.DecayHFRatio = 0.85f;
			Settings.ReflectionsGain = 0.3f;
			Settings.LateGain = 1.0f;
		}
		return Settings;
	}
}

void UAcAudioDomain::UpdateReverbEnvironment(const FAcFrameContextV2& Ctx)
{
	UWorld* const World = Ctx.World;
	if (WorldReverbSubmix == nullptr || World == nullptr)
	{
		return;
	}
	if (WorldReverbPreset == nullptr)
	{
		WorldReverbPreset = NewObject<USubmixEffectReverbPreset>(this);
	}
	// The chain override lives on the world's audio device, which can change under the same world
	// (#1956), so the binding follows the device as well as the world.
	const Audio::FDeviceId Device = AcUtil::AcGetWorldAudioDeviceId(World);
	if (ReverbBoundWorld.Get() != World || ReverbBoundDeviceId != Device)
	{
		ReleaseReverbBinding();
		UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(
			World, WorldReverbSubmix, { WorldReverbPreset.Get() }, 0.0f);
		ReverbBoundWorld = World;
		ReverbBoundDeviceId = Device;
		AppliedReverbWet = -1.0f;
	}
	const EAcReverbEnvironment PreviousEnvironment = ReverbEnvironment;
	if (Ctx.bInWorld)
	{
		const FWorldPresentationContextV1& Presentation = Ctx.WorldPresentation();
		ReverbEnvironment = ResolveReverbEnvironment(Presentation.bInEnvCell, Presentation.bSuppressOverworld);
	}
	const float Wet = ReverbEnvironment == EAcReverbEnvironment::Dungeon ? CVarReverbWetDungeon.GetValueOnGameThread()
		: ReverbEnvironment == EAcReverbEnvironment::Building ? CVarReverbWetBuilding.GetValueOnGameThread()
		: CVarReverbWetOutdoor.GetValueOnGameThread();
	const float Decay = ReverbEnvironment == EAcReverbEnvironment::Dungeon ? CVarReverbDecayDungeon.GetValueOnGameThread()
		: CVarReverbDecayBuilding.GetValueOnGameThread();
	// Push only on a change: the submix effect interpolates wet level across a buffer, so a door or
	// portal transition ramps rather than clicks, and live CVar edits land on the next tick.
	if (Wet != AppliedReverbWet || Decay != AppliedReverbDecay || ReverbEnvironment != PreviousEnvironment)
	{
		WorldReverbPreset->SetSettings(MakeReverbSettings(ReverbEnvironment, Wet, Decay));
		AppliedReverbWet = Wet;
		AppliedReverbDecay = Decay;
	}
}

void UAcAudioDomain::ReleaseReverbBinding()
{
	if (WorldReverbSubmix != nullptr)
	{
		AcUtil::AcClearSubmixEffectChainOverride(ReverbBoundDeviceId, WorldReverbSubmix);
	}
	ReverbBoundWorld = nullptr;
	ReverbBoundDeviceId = AcUtil::AcNoAudioDevice;
	AppliedReverbWet = -1.0f;
	AppliedReverbDecay = -1.0f;
}

bool UAcAudioDomain::IsHeadphones3D() const
{
	const int32 Override = CVarHeadphones3D.GetValueOnGameThread();
	if (Override >= 0)
	{
		return Override != 0;
	}
	const UMattekarPlayerSettings* const Settings = UMattekarPlayerSettings::Get();
	return Settings != nullptr && Settings->GetHeadphones3D();
}

float UAcAudioDomain::ConfigureModernSpatialVoice(
	UWorld& World, UAudioComponent& Comp, const FVector& Location, float Level)
{
	// Modern reverb is the SMX_AcWorldReverb send below; the engine reverb path (the Resonance reverb
	// plugin since #1570, which only renders the binaural mix) must not receive sources.
	Comp.AttenuationOverrides.bEnableReverbSend = false;
	// #1570: headphones mode renders through Resonance's HRTF spatializer. It is an external send: the
	// voice's binaural result leaves its bus submix and is mixed on SMX_AcWorldBinaural (a child of
	// Effects), so Effects volume and the Original View crossfade still govern it. Speakers keep the
	// stock panner, which never enters Resonance.
	const FAudioDevice* const Device = World.GetAudioDeviceRaw();
	if (bBinauralRouteValid && Device != nullptr && Device->IsSpatializationPluginEnabled() && IsHeadphones3D())
	{
		Comp.AttenuationOverrides.SpatializationAlgorithm = ESoundSpatializationAlgorithm::SPATIALIZATION_HRTF;
	}
	if (CVarDistanceLpf.GetValueOnGameThread() != 0)
	{
		// The attenuation low-pass runs whether or not volume attenuation is on, so it layers on top of
		// retail's distance level for ClientLevel voices and on top of Unreal falloff for ambience.
		FSoundAttenuationSettings& Atten = Comp.AttenuationOverrides;
		Atten.bAttenuateWithLPF = true;
		Atten.LPFRadiusMin = FMath::Max(0.0f, CVarDistanceLpfNearCm.GetValueOnGameThread());
		Atten.LPFRadiusMax = FMath::Max(Atten.LPFRadiusMin + 1.0f, CVarDistanceLpfFarCm.GetValueOnGameThread());
		Atten.LPFFrequencyAtMin = kOpenLpfHz;
		Atten.LPFFrequencyAtMax = FMath::Clamp(CVarDistanceLpfFarHz.GetValueOnGameThread(), 20.0f, kOpenLpfHz);
	}
	const float Send = CVarReverbSend.GetValueOnGameThread();
	if (WorldReverbSubmix != nullptr && Send > 0.0f)
	{
		Comp.SetSubmixSend(WorldReverbSubmix, Send);
	}
	// Start at the traced occlusion rather than ramping in from clear, so a voice that begins behind a
	// wall never blips at full brightness.
	int32 Traces = 0;
	const float Occlusion = TraceOcclusion(World, Location, Traces);
	ApplyOcclusion(Comp, Level, Occlusion);
	return Occlusion;
}

float UAcAudioDomain::TraceOcclusion(UWorld& World, const FVector& Location, int32& InOutTraces) const
{
	if (CVarOcclusion.GetValueOnGameThread() == 0 || !bHaveListenerPose)
	{
		return 0.0f; // disabled, or no listener pose yet (out of world / no camera)
	}
	const FVector Target = Location + FVector(0.0f, 0.0f, kOcclusionTargetHeightCm);
	const FVector Direction = (Target - ListenerLocation).GetSafeNormal();
	if (Direction.IsNearlyZero())
	{
		return 0.0f;
	}
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcAudioOcclusion), /*bTraceComplex*/ true);
	Query.bReturnFaceIndex = true;
	// Every camera-collision mesh BLOCKS, so a single trace stops at the first EnvCell portal face.
	// Walk past rejected faces the way the follow camera does, so a real wall farther on still counts.
	FVector Start = ListenerLocation;
	for (int32 Step = 0; Step < kMaxOcclusionTraceSteps; ++Step)
	{
		FHitResult Hit;
		++InOutTraces;
		if (!World.LineTraceSingleByChannel(Hit, Start, Target, ECC_Camera, Query))
		{
			return 0.0f;
		}
		if (AcUtil::IsOpaqueCameraBlocker(Hit))
		{
			return 1.0f;
		}
		Start = Hit.Location + Direction;
		if (FVector::DotProduct(Target - Start, Direction) <= 0.0f)
		{
			return 0.0f;
		}
	}
	return 0.0f;
}

void UAcAudioDomain::ApplyOcclusion(UAudioComponent& Comp, float Level, float Occlusion)
{
	const float Amount = FMath::Clamp(Occlusion, 0.0f, 1.0f);
	const float Gain = FMath::Lerp(1.0f, FMath::Clamp(CVarOcclusionGain.GetValueOnGameThread(), 0.0f, 1.0f), Amount);
	Comp.SetVolumeMultiplier(Level * Gain);
	const float OccludedHz = FMath::Clamp(CVarOcclusionLpfHz.GetValueOnGameThread(), 20.0f, kOpenLpfHz);
	Comp.SetLowPassFilterEnabled(Amount > 0.0f);
	Comp.SetLowPassFilterFrequency(FMath::Lerp(kOpenLpfHz, OccludedHz, Amount));
}

void UAcAudioDomain::UpdateVoiceOcclusion(UWorld& World, float DeltaSeconds)
{
	SCOPE_CYCLE_COUNTER(STAT_AcAudioOcclusion);
	CSV_SCOPED_TIMING_STAT(AcAudio, VoiceOcclusion);
	const float Time = FMath::Max(0.0f, CVarOcclusionTime.GetValueOnGameThread());
	int32 Voices = 0;
	int32 Traces = 0;
	int32 HrtfVoices = 0;
	for (TPair<FName, TArray<FAcActiveVoice>>& Bus : BusVoices)
	{
		for (FAcActiveVoice& Voice : Bus.Value)
		{
			UAudioComponent* const Comp = Voice.Comp.Get();
			if (!Voice.bOccludable || Comp == nullptr || !Comp->IsPlaying())
			{
				continue;
			}
			++Voices;
			HrtfVoices += Comp->AttenuationOverrides.SpatializationAlgorithm
				== ESoundSpatializationAlgorithm::SPATIALIZATION_HRTF ? 1 : 0;
			const float Target = TraceOcclusion(World, Comp->GetComponentLocation(), Traces);
			const float Next = StepOcclusion(Voice.Occlusion, Target, DeltaSeconds, Time);
			if (Next != Voice.Occlusion)
			{
				Voice.Occlusion = Next;
				ApplyOcclusion(*Comp, Voice.Level, Next);
			}
		}
	}
	INC_DWORD_STAT_BY(STAT_AcAudioOcclusionVoices, Voices);
	INC_DWORD_STAT_BY(STAT_AcAudioOcclusionTraces, Traces);
	INC_DWORD_STAT_BY(STAT_AcAudioHrtfVoices, HrtfVoices);
	CSV_CUSTOM_STAT(AcAudio, OcclusionVoices, Voices, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(AcAudio, OcclusionTraces, Traces, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(AcAudio, HrtfVoices, HrtfVoices, ECsvCustomStatOp::Set);
}
