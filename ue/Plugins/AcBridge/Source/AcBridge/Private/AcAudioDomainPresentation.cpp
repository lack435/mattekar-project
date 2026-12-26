// AcAudioDomainPresentation.cpp -- audio output routing for UAcAudioDomain, split out of
// AcAudioDomain.cpp to shrink that translation unit. These are the SAME UAcAudioDomain members,
// defined out-of-line in their own TU (no behavior change, no header change). Covers the authored
// bus graph (LoadBusGraph / GetBusClass / GetBusSubmix), the ADR 0025 P5A generation-tagged Original
// View presentation + root-bus crossfade (Prepare/Advance/Commit* / FinishPresentationPrepare /
// ApplyPresentationGains / UpdatePresentationMix / ForceRemasteredEndpoint), and the AudioListener
// override that points the listener at the Mattekar camera (UpdateListener / ClearListener).

#include "AcAudioDomain.h"

#include "AcBridgeSubsystem.h" // Subsystem->GetWorld / GetLastAcceptedFrameIndex / IsBridgeConnected
#include "AcFrameContext.h"    // FAcFrameContextV2 (UpdateListener / presentation tick inputs)
#include "AcCameraDomain.h"
#include "MattekarPlayerSettings.h"
#include "AcBridgeLog.h"
#include "Util/AcAudioDeviceBinding.h"

#include "Sound/SoundClass.h"
#include "Sound/SoundSubmix.h"
#include "Components/AudioComponent.h"
#include "AudioDevice.h"
#include "AudioThread.h" // FAudioCommandFence (fenced Original View preparation)
#include "AudioDeviceManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h" // AActor (listener PC / actor pose access)
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"

void UAcAudioDomain::LoadBusGraph()
{
	// The authored child buses (the Effects PARENT is owned by MattekarSettingsSubsystem). Each has
	// a USoundClass (parented under Mattekar Effects at author time -> volume follows the durable
	// Master Volume) and a USoundSubmix (routed to master). Loaded + held resident so the graph
	// is live + registered for PR-C routing. Absent on a fresh checkout until the generator runs.
	static const TCHAR* const kBuses[] = {
		TEXT("World"), TEXT("Ambience"), TEXT("Weather"), TEXT("Interface"), TEXT("Music"), TEXT("OriginalView")
	};
	BusClasses.Reset();
	BusSubmixes.Reset();
	EffectsSubmix = nullptr;
	WorldReverbSubmix = nullptr;
	bBinauralRouteValid = false;
	USoundClass* const EffectsClass = LoadObject<USoundClass>(
		nullptr, TEXT("/Game/Mattekar/Audio/SC_AcMattekarEffects.SC_AcMattekarEffects"));
	USoundSubmix* const EffectsRootSubmix = LoadObject<USoundSubmix>(
		nullptr, TEXT("/Game/Mattekar/Audio/SMX_AcMattekarEffects.SMX_AcMattekarEffects"));
	// Register the loaded classes AND submixes with the audio device (rv-19824-17, rv-19824-18): an
	// asset LoadObject'd in the same session as the generator skips PostLoad (which is what performs
	// device registration on a fresh load), so neither the class nor the submix would otherwise be
	// known to the mixer -- a same-session graph would have valid DefaultSubmix pointers but no mixer
	// instances. RegisterSoundClass/RegisterSoundSubmix are safe to call on an already-registered
	// asset. RegisterSoundSubmix walks up and registers the parent (SMX_AcMattekarEffects) first if
	// it is missing, so registering the six bus submixes pulls the Effects parent in automatically.
	for (const TCHAR* Bus : kBuses)
	{
		const FString ClassPath = FString::Printf(TEXT("/Game/Mattekar/Audio/SC_Ac%s.SC_Ac%s"), Bus, Bus);
		const FString SubmixPath = FString::Printf(TEXT("/Game/Mattekar/Audio/SMX_Ac%s.SMX_Ac%s"), Bus, Bus);
		if (USoundClass* Cls = LoadObject<USoundClass>(nullptr, *ClassPath))
		{
			BusClasses.Add(FName(Bus), Cls);
		}
		if (USoundSubmix* Smx = LoadObject<USoundSubmix>(nullptr, *SubmixPath))
		{
			BusSubmixes.Add(FName(Bus), Smx);
		}
	}

	bool bGraphCoherent = EffectsClass != nullptr && EffectsRootSubmix != nullptr &&
		BusClasses.Num() == UE_ARRAY_COUNT(kBuses) && BusSubmixes.Num() == UE_ARRAY_COUNT(kBuses);
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(kBuses) && bGraphCoherent; ++Index)
	{
		const FName Bus(kBuses[Index]);
		USoundClass* const Cls = GetBusClass(Bus);
		USoundSubmix* const Smx = GetBusSubmix(Bus);
		// Every class sits under the Master Volume (Mattekar Effects, #2811); only the first four
		// submixes route through the Effects submix -- Music and OriginalView stay their own roots.
		const bool bEffectsSubmixChild = Index < 4;
		bGraphCoherent = Cls != nullptr && Smx != nullptr &&
			Cls->Properties.DefaultSubmix == Smx &&
			Cls->ParentClass == EffectsClass &&
			Smx->ParentSubmix == (bEffectsSubmixChild ? EffectsRootSubmix : nullptr);
	}
	if (!bGraphCoherent)
	{
		UE_LOG(LogAcAudio, Error,
			TEXT("[audio] bus graph missing or incoherent under /Game/Mattekar/Audio -- audio ownership will remain off; run the audio-bus generator"));
		BusClasses.Reset();
		BusSubmixes.Reset();
		EffectsSubmix = nullptr;
		return;
	}
	EffectsSubmix = EffectsRootSubmix;

	// #1567: the optional Modern reverb send bus. A graph that predates it (or one where it is not a
	// child of Effects, so its wet output would bypass the Effects volume and the Original View
	// crossfade) simply leaves reverb off; nothing else depends on it.
	WorldReverbSubmix = LoadObject<USoundSubmix>(
		nullptr, TEXT("/Game/Mattekar/Audio/SMX_AcWorldReverb.SMX_AcWorldReverb"));
	if (WorldReverbSubmix != nullptr && WorldReverbSubmix->ParentSubmix != EffectsRootSubmix)
	{
		UE_LOG(LogAcAudio, Warning,
			TEXT("[audio] SMX_AcWorldReverb is not a child of SMX_AcMattekarEffects -- Modern reverb disabled; rerun the audio-bus generator"));
		WorldReverbSubmix = nullptr;
	}
	// #1570: Resonance (DefaultEngine.ini OutputSubmix) emits the headphones binaural mix here.
	const USoundSubmix* const WorldBinauralSubmix = LoadObject<USoundSubmix>(
		nullptr, TEXT("/Game/Mattekar/Audio/SMX_AcWorldBinaural.SMX_AcWorldBinaural"));
	bBinauralRouteValid = WorldBinauralSubmix != nullptr && WorldBinauralSubmix->ParentSubmix == EffectsRootSubmix;
	if (!bBinauralRouteValid)
	{
		UE_LOG(LogAcAudio, Warning,
			TEXT("[audio] SMX_AcWorldBinaural missing or not a child of SMX_AcMattekarEffects -- headphones (HRTF) mode disabled; rerun the audio-bus generator"));
	}

	// Register only after validating the complete graph. A partial graph must never route voices to
	// the master bus and bypass the authored Effects/per-bus controls.
	FAudioDeviceManager* AudioMgr = GEngine != nullptr ? GEngine->GetAudioDeviceManager() : nullptr;
	if (AudioMgr != nullptr)
	{
		AudioMgr->RegisterSoundClass(EffectsClass);
		AudioMgr->RegisterSoundSubmix(EffectsRootSubmix);
		for (const TCHAR* BusName : kBuses)
		{
			AudioMgr->RegisterSoundClass(GetBusClass(FName(BusName)));
			AudioMgr->RegisterSoundSubmix(GetBusSubmix(FName(BusName)));
		}
		if (WorldReverbSubmix != nullptr)
		{
			AudioMgr->RegisterSoundSubmix(WorldReverbSubmix);
		}
	}
	UE_LOG(LogAcAudio, Log, TEXT("[audio] bus graph loaded: %d class(es), %d submix(es)"),
		BusClasses.Num(), BusSubmixes.Num());
	// Coherence: each bus class's parent (every bus -> Mattekar Effects) and each submix's parent
	// (toward master). Proves the authored
	// hierarchy loaded intact.
	for (const TPair<FName, TObjectPtr<USoundClass>>& Pair : BusClasses)
	{
		const USoundClass* Cls = Pair.Value;
		const USoundSubmix* Smx = GetBusSubmix(Pair.Key);
		const USoundSubmix* DefSmx = (Cls != nullptr) ? Cls->Properties.DefaultSubmix : nullptr;
		UE_LOG(LogAcAudio, Log, TEXT("[audio]   bus %s: class-parent=%s default-submix=%s submix-parent=%s"),
			*Pair.Key.ToString(),
			(Cls != nullptr && Cls->ParentClass != nullptr) ? *Cls->ParentClass->GetName() : TEXT("<top-level>"),
			(DefSmx != nullptr) ? *DefSmx->GetName() : TEXT("<none>"),
			(Smx != nullptr && Smx->ParentSubmix != nullptr) ? *Smx->ParentSubmix->GetName() : TEXT("<master>"));
	}
}

USoundClass* UAcAudioDomain::GetBusClass(FName Bus) const
{
	const TObjectPtr<USoundClass>* Found = BusClasses.Find(Bus);
	return Found != nullptr ? *Found : nullptr;
}

USoundSubmix* UAcAudioDomain::GetBusSubmix(FName Bus) const
{
	const TObjectPtr<USoundSubmix>* Found = BusSubmixes.Find(Bus);
	return Found != nullptr ? *Found : nullptr;
}

bool UAcAudioDomain::PrepareOriginalViewPresentation(uint32 ModeGeneration)
{
	FinishPresentationPrepare(false);
	UWorld* const World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (!bOwnershipLatched || !IsReplayReadyForOriginalView() || !HasBusGraph() || EffectsSubmix == nullptr ||
		World == nullptr || PresentationPrepareFence != nullptr ||
		!PresentationPolicy.Prepare(EAcAudioPresentation::OriginalView, ModeGeneration))
	{
		return false;
	}
	// Re-submit the current endpoints without changing routing. The fence makes the existing
	// Remastered=1 / OriginalView=0 targets part of the entry readiness transaction; the actual
	// destination switch and crossfade begin only at CommitOriginalViewPresentation().
	if (!ApplyPresentationGains(true))
	{
		PresentationPolicy.CancelPrepared(ModeGeneration);
		return false;
	}
	PresentationPrepareFence = new FAudioCommandFence();
	PresentationPrepareFence->BeginFence();
	PresentationPrepareFenceGeneration = ModeGeneration;
	OriginalViewPresentationGeneration = ModeGeneration;
	bDirectEmissionDesired = false;
	return true;
}

bool UAcAudioDomain::AdvanceOriginalViewPresentation(uint32 ModeGeneration)
{
	FinishPresentationPrepare(false);
	if (!PresentationPolicy.IsPrepared(ModeGeneration) ||
		PresentationPrepareFenceGeneration != ModeGeneration ||
		PresentationPrepareFence != nullptr)
	{
		return false;
	}
	// The hidden retail window cannot emit while Mattekar owns the foreground. Keep the
	// certified REPLAY handoff armed and route the captured client mix through the existing
	// Faithful OriginalView bus instead of transitioning to P5F EMITTING.
	if (!bAudioReady || Ownership != EOwnership::Active || bDirectEmissionDesired)
	{
		return false;
	}
	return IsOriginalViewPresentationPrepared(ModeGeneration);
}

bool UAcAudioDomain::IsOriginalViewPresentationPrepared(uint32 ModeGeneration) const
{
	return bAudioReady && Ownership == EOwnership::Active && !bDirectEmissionDesired &&
		OriginalViewPresentationGeneration == ModeGeneration && PresentationPolicy.IsPrepared(ModeGeneration) &&
		PresentationPrepareFenceGeneration == ModeGeneration &&
		(PresentationPrepareFence == nullptr || PresentationPrepareFence->IsFenceComplete());
}

bool UAcAudioDomain::CommitOriginalViewPresentation(uint32 ModeGeneration)
{
	FinishPresentationPrepare(false);
	if (!bAudioReady || Ownership != EOwnership::Active || bDirectEmissionDesired ||
		RenderEpoch == 0u || SoundEpoch != RenderEpoch ||
		PresentationPrepareFence != nullptr ||
		PresentationPrepareFenceGeneration != ModeGeneration ||
		!PresentationPolicy.CommitPrepared(ModeGeneration))
	{
		return false;
	}
	PresentationPrepareFenceGeneration = 0u;
	PresentationCutoverFrame = Subsystem != nullptr ? Subsystem->GetLastAcceptedFrameIndex() : 0u;
	PresentationCutoverEpoch = RenderEpoch;
	UE_LOG(LogAcAudio, Log,
		TEXT("[audio] presentation commit generation=%u target=original remastered_gain=%.4f original_gain=%.4f"),
		ModeGeneration, PresentationPolicy.GetRemasteredGain(), PresentationPolicy.GetOriginalViewGain());
	return true;
}

bool UAcAudioDomain::CommitRemasteredPresentation(uint32 ModeGeneration)
{
	FinishPresentationPrepare(false);
	const bool bLeavingDirect = Ownership == EOwnership::DirectPending ||
		Ownership == EOwnership::Direct || bDirectEmissionDesired;
	bDirectEmissionDesired = false;
	const bool bCommitted = PresentationPolicy.Commit(EAcAudioPresentation::Remastered, ModeGeneration);
	if (bCommitted)
	{
		// RequestExit is callable again in the same game-thread slice. Revoke the direct owner's
		// readiness synchronously so a second RequestEnter cannot consume it as certified REPLAY
		// before DriveOwnership issues and certifies the inverse transaction on the next tick.
		if (bLeavingDirect)
		{
			bAudioReady = false;
		}
		PresentationPrepareFenceGeneration = 0u;
		if (Subsystem != nullptr && Subsystem->IsBridgeConnected() &&
			RenderEpoch != 0u && SoundEpoch == RenderEpoch)
		{
			PresentationCutoverFrame = Subsystem->GetLastAcceptedFrameIndex();
			PresentationCutoverEpoch = RenderEpoch;
		}
		else
		{
			PresentationCutoverFrame = 0u;
			PresentationCutoverEpoch = 0u;
		}
		UE_LOG(LogAcAudio, Log,
			TEXT("[audio] presentation commit generation=%u target=remastered remastered_gain=%.4f original_gain=%.4f"),
			ModeGeneration, PresentationPolicy.GetRemasteredGain(), PresentationPolicy.GetOriginalViewGain());
	}
	return bCommitted;
}

void UAcAudioDomain::FinishPresentationPrepare(bool bWait)
{
	if (PresentationPrepareFence == nullptr)
	{
		return;
	}
	if (bWait)
	{
		PresentationPrepareFence->Wait(true);
	}
	else if (!PresentationPrepareFence->IsFenceComplete())
	{
		return;
	}
	delete PresentationPrepareFence;
	PresentationPrepareFence = nullptr;
}

void UAcAudioDomain::CommitEmulatedPresentation(EAcAudioPresentation Target, uint32 ModeGeneration)
{
	if (!PresentationPolicy.Commit(Target, ModeGeneration))
	{
		return;
	}
	// Both routes play on this audio device. An already playing voice belongs to
	// its old mix, so discard it at the cut and route only new dispatches to the new mix.
	// The interface's one-shots belong to neither view: the portal's opening is still sounding when a
	// remembered Original View takes over at login, and plays to its end.
	StopWeatherAudio();
	StopExteriorAudio();
	StopAllOwnedVoices(true);
	if (Target == EAcAudioPresentation::OriginalView)
	{
		SendInterfaceVoicesToOriginalView();
	}
	PresentationPolicy.ForceEndpoint(Target);
	PresentationCutoverEpoch = SoundEpoch == RenderEpoch ? RenderEpoch : 0u;
	PresentationCutoverFrame = Subsystem && PresentationCutoverEpoch != 0u
		? Subsystem->GetLastAcceptedFrameIndex() : 0u;
	ApplyPresentationGains(true);
}

void UAcAudioDomain::SendInterfaceVoicesToOriginalView()
{
	USoundSubmix* const OriginalViewSubmix = GetBusSubmix(FName(TEXT("OriginalView")));
	TArray<FAcActiveVoice>* const Voices = BusVoices.Find(FName(TEXT("Interface")));
	if (!OriginalViewSubmix || !Voices)
	{
		return;
	}
	// Their own bus is under the Effects submix, which this view silences.
	for (FAcActiveVoice& Voice : *Voices)
	{
		if (UAudioComponent* const Component = Voice.Comp.Get())
		{
			Component->SetSubmixSend(OriginalViewSubmix, 1.0f);
		}
	}
}

bool UAcAudioDomain::ApplyPresentationGains(bool bForce)
{
	UWorld* const World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	USoundSubmix* const MusicSubmix = GetBusSubmix(FName(TEXT("Music")));
	USoundSubmix* const OriginalViewSubmix = GetBusSubmix(FName(TEXT("OriginalView")));
	if (World == nullptr || EffectsSubmix == nullptr || MusicSubmix == nullptr || OriginalViewSubmix == nullptr)
	{
		return false;
	}
	// Submix output volumes live on the world's audio device, and the forced apply in Initialize can
	// land on the main device before the world gets its own (#1956): re-force on a device change.
	const Audio::FDeviceId Device = AcUtil::AcGetWorldAudioDeviceId(World);
	if (Device != LastAppliedGainDeviceId)
	{
		bForce = true;
		LastAppliedGainDeviceId = Device;
	}
	const float RemasteredGain = PresentationPolicy.GetRemasteredGain();
	const float OriginalViewGain = PresentationPolicy.GetOriginalViewGain();
	if (bForce || !FMath::IsNearlyEqual(RemasteredGain, LastAppliedRemasteredGain))
	{
		EffectsSubmix->SetSubmixOutputVolume(World, RemasteredGain);
		MusicSubmix->SetSubmixOutputVolume(World, RemasteredGain);
		LastAppliedRemasteredGain = RemasteredGain;
	}
	if (bForce || !FMath::IsNearlyEqual(OriginalViewGain, LastAppliedOriginalViewGain))
	{
		OriginalViewSubmix->SetSubmixOutputVolume(World, OriginalViewGain);
		LastAppliedOriginalViewGain = OriginalViewGain;
	}
	return true;
}

void UAcAudioDomain::UpdatePresentationMix(float DeltaSeconds)
{
	FinishPresentationPrepare(false);
	PresentationPolicy.Advance(DeltaSeconds);
	ApplyPresentationGains();
	ApplyUnfocusedVolume();
}

void UAcAudioDomain::ApplyUnfocusedVolume()
{
	if (PlaySoundPreferences.Poll(Subsystem))
	{
		bPlaySoundOnlyWhenActive = !PlaySoundPreferences.Read(TEXT("Sound.PlaySoundOnlyWhenActive"))
			.TrimStartAndEnd().Equals(TEXT("False"), ESearchCase::IgnoreCase);
	}
	const bool bOverride = !bPlaySoundOnlyWhenActive
		&& PresentationPolicy.GetTarget() == EAcAudioPresentation::OriginalView;
	if (bOverride == bUnfocusedVolumeOverridden)
	{
		return;
	}
	if (bOverride)
	{
		SavedUnfocusedVolume = FApp::GetUnfocusedVolumeMultiplier();
		FApp::SetUnfocusedVolumeMultiplier(1.0f);
		bUnfocusedVolumeOverridden = true;
	}
	else
	{
		RestoreUnfocusedVolume();
	}
}

void UAcAudioDomain::RestoreUnfocusedVolume()
{
	if (bUnfocusedVolumeOverridden)
	{
		FApp::SetUnfocusedVolumeMultiplier(SavedUnfocusedVolume);
		bUnfocusedVolumeOverridden = false;
	}
}

void UAcAudioDomain::ForceRemasteredEndpoint()
{
	PresentationPolicy.ForceEndpoint(EAcAudioPresentation::Remastered);
	// Teardown and bridge loss end here, and the tick that would drop the background-sound override may not run.
	RestoreUnfocusedVolume();
	PresentationPrepareFenceGeneration = 0u;
	PresentationCutoverFrame = 0u;
	PresentationCutoverEpoch = 0u;
	if (!ApplyPresentationGains(true))
	{
		LastAppliedRemasteredGain = -1.0f;
		LastAppliedOriginalViewGain = -1.0f;
		UE_LOG(LogAcAudio, Warning,
			TEXT("[audio] failed to apply the Remastered fail-safe endpoint; gains remain dirty for any later audio tick"));
	}
}

void UAcAudioDomain::UpdateListener(const FAcFrameContextV2& Ctx)
{
	// Listener ownership (ADR 0025 sec 4): the AudioListener follows Mattekar's camera, NOT the
	// client's viewer. Attach it to the camera actor's root so it tracks the final camera pose the
	// UAcCameraDomain committed this frame (which registers before us, so it is fresh). If we leave
	// world or the camera is gone, RELEASE the override -- an override left pointing at a destroyed
	// component makes the listener fall back to the world origin (rv-19824-17).
	AActor* const Cam = (Ctx.bInWorld && Camera != nullptr) ? Camera->GetCameraActor() : nullptr;
	APlayerController* const PC = (Ctx.World != nullptr) ? UGameplayStatics::GetPlayerController(Ctx.World, 0) : nullptr;
	USceneComponent* const Root = (Cam != nullptr) ? Cam->GetRootComponent() : nullptr;
	if (Root == nullptr || PC == nullptr)
	{
		ClearListener();
		return;
	}
	PC->SetAudioListenerOverride(Root, FVector::ZeroVector, FRotator::ZeroRotator);
	ListenerPC = PC;
	bListenerOverrideActive = true;
}

void UAcAudioDomain::ClearListener()
{
	if (!bListenerOverrideActive)
	{
		return;
	}
	if (APlayerController* PC = ListenerPC.Get())
	{
		PC->ClearAudioListenerOverride();
	}
	ListenerPC = nullptr;
	bListenerOverrideActive = false;
}
