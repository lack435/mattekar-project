// AcAudioDomainAmbient.cpp -- P4 region-profile ambience for UAcAudioDomain, split out of
// AcAudioDomain.cpp to shrink that translation unit. These are the SAME UAcAudioDomain members,
// defined out-of-line in their own TU (no behavior change, no header change). Covers the ambient
// wave prewarm, the per-tick ambience driver (UpdateAmbientAudio) against the loaded geometry, its
// world-free placement policy (ComputeAmbientPlacementOffsets) + geometry-aware placement trace
// (FindAmbientLocation), and StopAmbientAudio.

#include "AcAudioDomain.h"

#include "AcFrameContext.h"           // FAcFrameContextV2 (per-tick ambience inputs)
#include "AcAmbientScheduler.h"       // FAcAmbientScheduler / FAcAmbientPlayDecision
#include "AcAudioEnvironmentPolicy.h" // FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape
#include "AcObjectMirror.h"
#include "AcWorldStreamer.h"
#include "AcBridgeLog.h"

#include "Sound/SoundWave.h"
#include "Sound/SoundClass.h"
#include "Components/AudioComponent.h" // UAudioComponent (ambient voice handles)
#include "Engine/World.h"
#include "Engine/HitResult.h"        // FHitResult (placement trace)
#include "CollisionQueryParams.h"    // FCollisionQueryParams (placement trace)
#include "GameFramework/Actor.h"

void UAcAudioDomain::PrewarmAmbientWaves()
{
	bAmbientPrewarmRequested = true;
	bAmbientPrewarmFailed = GetBusClass(FName(TEXT("Ambience"))) == nullptr;
	TArray<uint32> Dids = AmbientScheduler.GetSoundDids().Array();
	Dids.Sort();
	for (const uint32 Did : Dids)
	{
		ResolveSound(Did);
		if (MissingDids.Contains(static_cast<int32>(Did)))
		{
			bAmbientPrewarmFailed = true;
		}
	}
	if (bAmbientPrewarmFailed)
	{
		UE_LOG(LogAcAudio, Error,
			TEXT("[audio] P4 ambience disabled: one or more frozen Wave DIDs are absent from the registry"));
	}
}

void UAcAudioDomain::StopAmbientAudio()
{
	const FName AmbienceBus(TEXT("Ambience"));
	if (TArray<FAcActiveVoice>* Voices = BusVoices.Find(AmbienceBus))
	{
		for (FAcActiveVoice& Voice : *Voices)
		{
			if (UAudioComponent* Comp = Voice.Comp.Get())
			{
				Comp->Stop();
				Comp->DestroyComponent();
			}
		}
		BusVoices.Remove(AmbienceBus);
	}
	if (bAmbientRuntimeActive)
	{
		AmbientScheduler.Reset();
		bAmbientRuntimeActive = false;
	}
}

void UAcAudioDomain::ComputeAmbientPlacementOffsets(
	const FAcAmbientPlayDecision& Decision, bool bInterior,
	FVector& OutCandidate, FVector& OutTraceStart, FVector& OutTraceEnd)
{
	const float Angle = Decision.PlacementAngleUnit * 2.0f * PI;
	const FVector Direction(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f);
	if (bInterior)
	{
		const float Radius = FMath::Lerp(300.0f, 1200.0f, Decision.PlacementRadiusUnit);
		OutTraceStart = FVector(0.0f, 0.0f, 100.0f);
		OutTraceEnd = OutTraceStart + Direction * Radius;
		OutCandidate = OutTraceEnd;
		return;
	}
	const float Radius = FMath::Lerp(1000.0f, 5000.0f, Decision.PlacementRadiusUnit);
	OutCandidate = Direction * Radius;
	OutTraceStart = OutCandidate + FVector(0.0f, 0.0f, 5000.0f);
	OutTraceEnd = OutCandidate - FVector(0.0f, 0.0f, 10000.0f);
}

bool UAcAudioDomain::FindAmbientLocation(
	const FAcFrameContextV2& Ctx, const FAcAmbientPlayDecision& Decision, FVector& OutLocation)
{
	if (Ctx.World == nullptr || !Ctx.PresentationFrame().bHavePlayerPose)
	{
		return false;
	}
	const FVector Anchor = Ctx.PresentationFrame().PlayerUeLocation;
	FVector CandidateOffset;
	FVector TraceStartOffset;
	FVector TraceEndOffset;
	ComputeAmbientPlacementOffsets(
		Decision, Ctx.WorldPresentation().bInEnvCell, CandidateOffset, TraceStartOffset, TraceEndOffset);
	const FVector Direction = CandidateOffset.GetSafeNormal2D();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcAmbientPlacement), false);
	if (ObjectMirror != nullptr)
	{
		if (AActor* PlayerActor = ObjectMirror->FindMirroredActor(Ctx.PlayerGuid))
		{
			Query.AddIgnoredActor(PlayerActor);
		}
	}
	FHitResult Hit;
	if (Ctx.WorldPresentation().bInEnvCell)
	{
		// Interior beds hug the loaded room shell. A radial trace chooses a real wall when one exists;
		// open halls and not-yet-streamed cells use the deterministic candidate inside a compact radius.
		const FVector Start = Anchor + TraceStartOffset;
		const FVector End = Anchor + TraceEndOffset;
		if (Ctx.World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Query) ||
			Ctx.World->LineTraceSingleByChannel(Hit, Start, End, ECC_GameTraceChannel1, Query))
		{
			OutLocation = Hit.ImpactPoint - Direction * 75.0f;
			++AmbientPlacementHits;
			return true;
		}
		OutLocation = Anchor + CandidateOffset;
		++AmbientPlacementFallbacks;
		return true;
	}

	// Exterior ambience lands on the actual streamed terrain/scenery surface around the player.
	// The player-relative radius deliberately spans beyond the attenuation inner sphere, producing
	// a surrounding bed instead of a camera-locked 2D loop.
	const FVector Candidate = Anchor + CandidateOffset;
	const FVector Start = Anchor + TraceStartOffset;
	const FVector End = Anchor + TraceEndOffset;
	if (Ctx.World->LineTraceSingleByChannel(Hit, Start, End, ECC_GameTraceChannel1, Query) ||
		Ctx.World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Query))
	{
		OutLocation = Hit.ImpactPoint + Hit.ImpactNormal * 30.0f;
		++AmbientPlacementHits;
		return true;
	}
	OutLocation = Candidate;
	++AmbientPlacementFallbacks;
	return true;
}

void UAcAudioDomain::UpdateAmbientAudio(const FAcFrameContextV2& Ctx, double NowSeconds)
{
	const bool bEligible = GetPresentationTarget() == EAcAudioPresentation::Remastered &&
		FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape(Ctx.WorldPresentation().bSuppressOverworld) &&
		AmbientScheduler.IsLoaded() && bAmbientPrewarmRequested &&
		!bAmbientPrewarmFailed && bOwnershipLatched &&
		(Ownership == EOwnership::Active || Ownership == EOwnership::DirectPending) &&
		Ctx.bInWorld && Ctx.World != nullptr && WorldStreamer != nullptr &&
		Ctx.PresentationFrame().bHavePlayerLandblock && Ctx.PresentationFrame().bHavePlayerPose;
	if (!bEligible)
	{
		StopAmbientAudio();
		return;
	}

	// Do not begin the authored clocks until every frozen ambience wave is resident. This prevents
	// the first due decision after an ownership arm from being silently lost to an async load.
	for (const uint32 Did : AmbientScheduler.GetSoundDids())
	{
		const int32 Key = static_cast<int32>(Did);
		if (MissingDids.Contains(Key))
		{
			bAmbientPrewarmFailed = true;
			StopAmbientAudio();
			return;
		}
		if (PendingLoads.Contains(Key))
		{
			return;
		}
	}

	uint16 TerrainWord = 0;
	if (!WorldStreamer->SampleTerrainWord(Ctx.PresentationFrame().PlayerLandblock, Ctx.PresentationFrame().PlayerAcLocalOrigin, TerrainWord))
	{
		++AmbientTerrainUnavailable;
		StopAmbientAudio();
		return;
	}
	const int32 StbIndex = AmbientScheduler.ResolveStbIndex(TerrainWord);
	if (StbIndex == INDEX_NONE)
	{
		++AmbientProfileUnavailable;
		StopAmbientAudio();
		return;
	}

	if (!bAmbientRuntimeActive || AmbientScheduler.GetCurrentStbIndex() != StbIndex)
	{
		StopAmbientAudio();
		AmbientScheduler.Reset(0x414d4249u ^ Ctx.BridgeEpoch ^ Ctx.PresentationFrame().PlayerLandblock);
		bAmbientRuntimeActive = true;
	}

	TArray<FAcAmbientPlayDecision> Decisions;
	if (!AmbientScheduler.TickStb(StbIndex, NowSeconds, Decisions))
	{
		++AmbientProfileUnavailable;
		StopAmbientAudio();
		return;
	}
	USoundClass* const Bus = GetBusClass(FName(TEXT("Ambience")));
	if (Bus == nullptr)
	{
		bAmbientPrewarmFailed = true;
		StopAmbientAudio();
		return;
	}
	for (const FAcAmbientPlayDecision& Decision : Decisions)
	{
		++AmbientDecisions;
		USoundWave* const Wave = ResolveSound(Decision.SoundDid);
		if (Wave == nullptr)
		{
			++AmbientResolveDeferred;
			continue;
		}
		FVector Location;
		if (!FindAmbientLocation(Ctx, Decision, Location))
		{
			++AmbientPlacementFallbacks;
			Location = Ctx.PresentationFrame().PlayerUeLocation;
		}
		const ESpawnResult Result = SpawnBusVoice(
			Ctx.World, Wave, Bus, FName(TEXT("Ambience")), EBusVoiceMix::Attenuated, Location,
			Decision.Priority, Decision.Volume * FindRemasteredLoudnessTrim(Decision.SoundDid));
		if (Result == ESpawnResult::Played)
		{
			++AmbientRendered;
		}
		else if (Result == ESpawnResult::PolicyCulled)
		{
			++PolicyDropped;
		}
		else
		{
			++DeviceDropped;
		}
	}
}
