#include "AcEffectsDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcEnvironmentPresentationState.h"
#include "AcEnvironmentSpatialService.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWorldTeardownHelpers.h"
#include "AcBridgeLog.h"

#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"

namespace
{
	constexpr int32 EnvironmentalContactPoolSize = 32;
	constexpr float MaxContactSweepCm = 600.0f;
	constexpr float PlayerEmissionDistanceCm = 110.0f;
	constexpr float PlayerEmissionIntervalSeconds = 0.32f;
	constexpr float CreatureEmissionDistanceCm = 240.0f;
	constexpr float CreatureEmissionIntervalSeconds = 0.8f;
	constexpr float ContactSpawnWindowSeconds = 0.20f;
	// SurfaceWind is the profile-relative semantic vector shared by Weather, SurfaceResponse,
	// foliage, and water. A scale of 320 cm/s makes the live ~0.31 storm vector produce a
	// readable ~1 m/s exposed drift while keeping the response presentation-only and bounded.
	constexpr float EnvironmentalParticleWindScaleCmPerSecond = 320.0f;
	constexpr float MaxEnvironmentalParticleWindMagnitude = 1.5f;
	constexpr float MaxEnvironmentalParticleWindStepSeconds = 0.1f;
	constexpr float MaxEnvironmentalParticleWindOffsetCm = 150.0f;
	constexpr float ReducedMotionWindScale = 0.25f;
	constexpr uint64 ContactTrackRetentionGenerations = 300;
	constexpr uint8 BodyTrackLane = 2;
	const FName EnvironmentalContactOwner(TEXT("Effects.EnvironmentalContacts"));

	const TCHAR* EnvironmentalContactSystemPaths[] =
	{
		TEXT("/Game/Mattekar/Weather/NS_AcContactDust.NS_AcContactDust"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactAsh.NS_AcContactAsh"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactLeaves.NS_AcContactLeaves"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactWet.NS_AcContactWet"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactSnow.NS_AcContactSnow"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactMud.NS_AcContactMud"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactWater.NS_AcContactWater"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactGrass.NS_AcContactGrass"),
	};
	static_assert(UE_ARRAY_COUNT(EnvironmentalContactSystemPaths) ==
		static_cast<int32>(EAcEnvironmentalContactParticleClassV1::Grass),
		"one contact system per particle class");
	// Issue #1581: the wading bow spray (rate-spawned, not a burst), loaded with the bursts so a
	// missing asset disables the whole P3C set at once.
	constexpr const TCHAR* WadingSpraySystemPath =
		TEXT("/Game/Mattekar/Weather/NS_AcWadingSpray.NS_AcWadingSpray");

}

FEnvironmentContactDemandV1 UAcEffectsDomain::MakeEnvironmentalContactDemand(
	EAcWeatherEffectsQualityV1 Quality, bool bReducedMotion)
{
	FEnvironmentContactDemandV1 Demand;
	Demand.bPrecisePlayerFeetKnees = true;
	Demand.bPlayerBodySweep = true;
	Demand.bCreatureBodySweeps = !bReducedMotion &&
		Quality >= EAcWeatherEffectsQualityV1::High;
	Demand.CreatureRadiusCm = Demand.bCreatureBodySweeps ? 2800.0f : 0.0f;
	Demand.CreatureCount = Demand.bCreatureBodySweeps
		? (Quality == EAcWeatherEffectsQualityV1::Ultra ? 24u : 12u)
		: 0u;
	return Demand;
}

bool UAcEffectsDomain::IsAcceptedEnvironmentalFootContact(
	const FAcEnvironmentFootContactV1& Foot, float& OutSweepCm)
{
	OutSweepCm = static_cast<float>(FVector::Dist(
		Foot.SweepStartAbsoluteCm, Foot.FootAbsoluteCm));
	const bool bAcceptedConfidence =
		Foot.Confidence == EAcEnvironmentContactConfidenceV1::LegacySourceBone ||
		Foot.Confidence == EAcEnvironmentContactConfidenceV1::LegacyNominalFoot;
	return Foot.bHasSweep && bAcceptedConfidence && OutSweepCm <= MaxContactSweepCm;
}

bool UAcEffectsDomain::IsAcceptedEnvironmentalMoverContact(
	const FAcEnvironmentMoverContactV1& Mover, float& OutSweepCm)
{
	OutSweepCm = static_cast<float>(FVector::Dist(
		Mover.StartAbsoluteCm, Mover.EndAbsoluteCm));
	return Mover.bHasSweep &&
		(Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody || Mover.bSourceMoving) &&
		Mover.Confidence != EAcEnvironmentContactConfidenceV1::Invalid &&
		OutSweepCm <= MaxContactSweepCm;
}

bool UAcEffectsDomain::MeetsEnvironmentalContactCadence(
	float AccumulatedDistanceCm, float SecondsSinceEmission, bool bCreature)
{
	return AccumulatedDistanceCm >=
		(bCreature ? CreatureEmissionDistanceCm : PlayerEmissionDistanceCm) &&
		SecondsSinceEmission >=
		(bCreature ? CreatureEmissionIntervalSeconds : PlayerEmissionIntervalSeconds);
}

FVector UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocity(
	const FAcEnvironmentPresentationState& Environment,
	float LocalExposure, bool bReducedMotion)
{
	if (!Environment.bValid || !Environment.bWeatherValid || Environment.bIndoors ||
		Environment.SurfaceWind.ContainsNaN() || !FMath::IsFinite(LocalExposure) ||
		!FMath::IsFinite(Environment.ExteriorExposure) ||
		!FMath::IsFinite(Environment.ShelterAmount))
	{
		return FVector::ZeroVector;
	}

	float QualityScale = 0.0f;
	switch (Environment.Quality.WeatherEffects)
	{
	case EAcWeatherEffectsQualityV1::Low: QualityScale = 0.45f; break;
	case EAcWeatherEffectsQualityV1::High: QualityScale = 0.75f; break;
	case EAcWeatherEffectsQualityV1::Ultra: QualityScale = 1.0f; break;
	default: break;
	}
	if (QualityScale <= 0.0f)
	{
		return FVector::ZeroVector;
	}

	// ExteriorExposure is currently the inverse of ShelterAmount, but take the conservative
	// minimum rather than assuming that producer relationship forever. Either semantic can make
	// the location sheltered; neither can amplify the authored wind vector.
	// The spatial contact sample and player-local environment state can each know about
	// shelter the other does not. Take the conservative product: missing spatial coverage
	// remains bounded by the global indoor/shelter gate, while distant covered contacts retain
	// their own spawn-local attenuation.
	const float GlobalExposure = FMath::Min(
		FMath::Clamp(Environment.ExteriorExposure, 0.0f, 1.0f),
		1.0f - FMath::Clamp(Environment.ShelterAmount, 0.0f, 1.0f));
	const float Exposure = FMath::Clamp(LocalExposure, 0.0f, 1.0f) * GlobalExposure;
	if (Exposure <= KINDA_SMALL_NUMBER)
	{
		return FVector::ZeroVector;
	}

	const FVector2D BoundedWind = Environment.SurfaceWind.GetClampedToMaxSize(
		MaxEnvironmentalParticleWindMagnitude);
	const float MotionScale = bReducedMotion ? ReducedMotionWindScale : 1.0f;
	return FVector(BoundedWind.X, BoundedWind.Y, 0.0) *
		(EnvironmentalParticleWindScaleCmPerSecond * Exposure * QualityScale * MotionScale);
}

#if WITH_DEV_AUTOMATION_TESTS
FVector UAcEffectsDomain::ResolveEnvironmentalParticleWindVelocityForTesting(
	const FAcEnvironmentPresentationState& Environment, bool bReducedMotion)
{
	return ResolveEnvironmentalParticleWindVelocity(Environment, 1.0f, bReducedMotion);
}
#endif

bool UAcEffectsDomain::AdvanceEnvironmentalContactCadence(
	uint64 TrackKey, uint64 ObjectEpoch, uint64 ContactGeneration,
	float SweepCm, float NowSeconds, bool bCreature)
{
	FEnvironmentalContactEmissionTrack& Track =
		EnvironmentalContactEmissionTracks.FindOrAdd(TrackKey);
	if (Track.ObjectEpoch != ObjectEpoch)
	{
		// Preserve the emission clock across an object-epoch refresh, exactly as
		// AdvanceEnvironmentalPlayerContactCadence does. This mover path shares the player
		// body track with the precise-foot path; wiping LastEmissionWorldSeconds to -1 here
		// left the shared clock "never emitted", so the next precise-foot frame reopened its
		// cadence gate and fired -- the residual footstep spawn flood. LastEmissionWorldSeconds
		// must only ever advance on a real emission, so only the object-relative sweep resets.
		Track.ObjectEpoch = ObjectEpoch;
		Track.AccumulatedDistanceCm = 0.0f;
	}
	Track.LastSeenContactGeneration = ContactGeneration;
	Track.AccumulatedDistanceCm += FMath::Max(SweepCm, 0.0f);
	const float RequiredInterval = bCreature
		? CreatureEmissionIntervalSeconds : PlayerEmissionIntervalSeconds;
	const float SecondsSinceEmission = Track.LastEmissionWorldSeconds < 0.0f
		? RequiredInterval
		: FMath::Max(NowSeconds - Track.LastEmissionWorldSeconds, 0.0f);
	if (!MeetsEnvironmentalContactCadence(
		Track.AccumulatedDistanceCm, SecondsSinceEmission, bCreature))
	{
		++EnvironmentalContactParticleStats.CadenceSuppressedCount;
		return false;
	}
	// Gate passed, but do NOT commit the cadence here: the caller advances the clock and clears
	// the accumulated distance only after a splash actually spawns, so a spatial/classification/
	// pool-capacity rejection cannot consume the interval and suppress the next valid contact.
	return true;
}

void UAcEffectsDomain::PruneEnvironmentalContactCadence(uint64 ContactGeneration)
{
	for (auto It = EnvironmentalContactEmissionTracks.CreateIterator(); It; ++It)
	{
		const uint64 LastSeen = It.Value().LastSeenContactGeneration;
		if (ContactGeneration > LastSeen &&
			ContactGeneration - LastSeen > ContactTrackRetentionGenerations)
		{
			It.RemoveCurrent();
		}
	}
}

int32 UAcEffectsDomain::MaxEnvironmentalContactEmissions(
	EAcWeatherEffectsQualityV1 Quality, bool bReducedMotion)
{
	int32 MaxEmissions = 0;
	switch (Quality)
	{
	case EAcWeatherEffectsQualityV1::Low: MaxEmissions = 2; break;
	case EAcWeatherEffectsQualityV1::High: MaxEmissions = 8; break;
	case EAcWeatherEffectsQualityV1::Ultra: MaxEmissions = 16; break;
	default: break;
	}
	return bReducedMotion ? FMath::Min(MaxEmissions, 1) : MaxEmissions;
}

bool UAcEffectsDomain::BeginEnvironmentalContactGeneration(
	const FAcEnvironmentContactFrame& Contacts)
{
	const bool bSameSource = EnvironmentalContactSourceEpoch.IsValid() &&
		EnvironmentalContactSourceEpoch == Contacts.SourceEpoch;
	if (bSameSource &&
		EnvironmentalContactParticleStats.LastContactGeneration == Contacts.ContactGeneration)
	{
		++EnvironmentalContactParticleStats.DuplicateGenerationCount;
		return false;
	}
	// A genuine presentation source-session change -- bridge reconnect, world change, or an
	// accepted teleport (FPresentationSourceEpochV1 compares BridgeEpoch/WorldEpoch/
	// TeleportSequence, NOT the per-frame index) -- must start the new session clean: clear the
	// stale per-foot cadence and hard-clear any in-flight droplets left at old-world positions.
	// This is NOT the transient contact-discontinuity flap that fires every few frames from
	// normal foot/mover churn: that is skipped before Update runs and never reaches here, and it
	// no longer wipes EnvironmentalContactSourceEpoch (the old hard-stop did), so bSameSource is a
	// reliable session signal again. Guard on both epochs being valid so a first-frame invalid ->
	// valid transition does not needlessly clear.
	if (!bSameSource && Contacts.SourceEpoch.IsValid() &&
		EnvironmentalContactSourceEpoch.IsValid())
	{
		EnvironmentalContactEmissionTracks.Reset();
		PlayerFootfalls = FPlayerFootfallState();
		for (UNiagaraComponent* Component : EnvironmentalContactPool)
		{
			if (Component) { Component->DeactivateImmediate(); }
		}
	}
	EnvironmentalContactSourceEpoch = Contacts.SourceEpoch;
	EnvironmentalContactParticleStats.LastContactGeneration = Contacts.ContactGeneration;
	EnvironmentalContactParticleStats.LastSourceFrameIndex = Contacts.SourceFrameIndex;
	return true;
}

void UAcEffectsDomain::UpdateEnvironmentalContactDemand(
	const FAcEnvironmentPresentationState* Environment, bool bReducedMotion)
{
	const bool bActive = !bEnvironmentalContactAssetsUnavailable &&
		EnvironmentInteraction != nullptr && Environment != nullptr &&
		EnvironmentSeamStats.bCoherent && Environment->bValid &&
		Environment->Quality.SurfaceDetail == EAcSurfaceDetailV1::On &&
		Environment->Quality.WeatherEffects != EAcWeatherEffectsQualityV1::Off;
	if (!bActive)
	{
		if (EnvironmentInteraction && EnvironmentalContactDemandLease.IsValid())
		{
			EnvironmentInteraction->ReleaseDemand(EnvironmentalContactDemandLease);
		}
		EnvironmentalContactDemandLease = {};
		EnvironmentalContactParticleStats.bDemandActive = false;
		return;
	}

	const FEnvironmentContactDemandV1 Demand = MakeEnvironmentalContactDemand(
		Environment->Quality.WeatherEffects, bReducedMotion);
	FEnvironmentContactDemandLeaseV1 Refreshed;
	if (EnvironmentalContactDemandLease.IsValid() &&
		EnvironmentInteraction->RefreshDemand(
			EnvironmentalContactDemandLease, Demand, Refreshed))
	{
		EnvironmentalContactDemandLease = Refreshed;
	}
	else
	{
		EnvironmentalContactDemandLease = EnvironmentInteraction->AcquireDemand(
			EnvironmentalContactOwner, Demand);
	}
	EnvironmentalContactParticleStats.bDemandActive =
		EnvironmentalContactDemandLease.IsValid() && EnsureEnvironmentalContactParticlePool();
	if (!EnvironmentalContactParticleStats.bDemandActive &&
		EnvironmentalContactDemandLease.IsValid())
	{
		EnvironmentInteraction->ReleaseDemand(EnvironmentalContactDemandLease);
		EnvironmentalContactDemandLease = {};
	}
}

void UAcEffectsDomain::UpdateEnvironmentalContactParticles(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentContactFrame& Contacts,
	bool bReducedMotion)
{
	const int32 MaxEmissions = MaxEnvironmentalContactEmissions(
		Environment.Quality.WeatherEffects, bReducedMotion);
	if (!EnvironmentalContactParticleStats.bDemandActive || MaxEmissions <= 0)
	{
		return;
	}
	if (!BeginEnvironmentalContactGeneration(Contacts)) { return; }
	PruneEnvironmentalContactCadence(Contacts.ContactGeneration);
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const float NowSeconds = World ? World->GetTimeSeconds() : 0.0f;

	int32 Emissions = 0;
	auto TryEmit = [&](uint64 TrackKey, uint64 ObjectEpoch, const FVector& AbsoluteCm,
		const FVector& VelocityCmPerSecond, float SweepCm, bool bCreature)
	{
		if (Emissions >= MaxEmissions) { return false; }
		if (!AdvanceEnvironmentalContactCadence(TrackKey, ObjectEpoch,
			Contacts.ContactGeneration, SweepCm, NowSeconds, bCreature))
		{
			return false;
		}
		if (!EmitEnvironmentalContactAt(Environment, TrackKey, Contacts.ContactGeneration,
			AbsoluteCm, VelocityCmPerSecond, SweepCm))
		{
			return false;
		}
		++Emissions;
		// Commit the cadence only now that a splash actually spawned (see
		// AdvanceEnvironmentalContactCadence): clear the object-relative sweep and advance the
		// emission clock so a failed emission does not consume the interval.
		FEnvironmentalContactEmissionTrack& CommitTrack =
			EnvironmentalContactEmissionTracks.FindChecked(TrackKey);
		CommitTrack.AccumulatedDistanceCm = 0.0f;
		CommitTrack.LastEmissionWorldSeconds = NowSeconds;
		return true;
	};

	const bool bHavePrecisePlayer = UpdatePlayerFootfalls(
		Environment, Contacts, NowSeconds, Emissions, MaxEmissions);

	for (const FAcEnvironmentMoverContactV1& Mover : Contacts.Movers)
	{
		if (Emissions >= MaxEmissions) { break; }
		const bool bPlayer = Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody;
		float SweepCm = 0.0f;
		if (!IsAcceptedEnvironmentalMoverContact(Mover, SweepCm))
		{
			continue;
		}
		const uint64 TrackKey = (static_cast<uint64>(Mover.SourceObjectId) << 8) |
			BodyTrackLane;
		if (bPlayer && bHavePrecisePlayer)
		{
			continue;
		}
		if (!bReducedMotion || bPlayer)
		{
			TryEmit(TrackKey, Mover.ObjectEpoch, Mover.EndAbsoluteCm,
				Mover.VelocityCmPerSecond, SweepCm, !bPlayer);
		}
	}
}

void UAcEffectsDomain::UpdateEnvironmentalContactParticleWind(
	const FAcEnvironmentPresentationState& Environment, float Dt, bool bReducedMotion)
{
	EnvironmentalContactParticleStats.LastWindDrivenComponentCount = 0;
	EnvironmentalContactParticleStats.LastResolvedWindVelocityCmPerSecond =
		ResolveEnvironmentalParticleWindVelocity(Environment, 1.0f, bReducedMotion);
	if (EnvironmentalContactPool.IsEmpty())
	{
		return;
	}
	if (EnvironmentalContactParticleStats.LastResolvedWindVelocityCmPerSecond.IsNearlyZero())
	{
		++EnvironmentalContactParticleStats.WindNeutralInputFrameCount;
		return;
	}

	if (!FMath::IsFinite(Dt))
	{
		return;
	}
	const float StepSeconds = FMath::Clamp(Dt, 0.0f, MaxEnvironmentalParticleWindStepSeconds);
	if (StepSeconds <= 0.0f)
	{
		return;
	}
	for (int32 Index = 0; Index < EnvironmentalContactPool.Num(); ++Index)
	{
		UNiagaraComponent* Component = EnvironmentalContactPool[Index];
		if (!Component || !Component->IsActive())
		{
			continue;
		}
		if (!EnvironmentalContactPoolWindExposure.IsValidIndex(Index) ||
			!EnvironmentalContactPoolWindOffsetCm.IsValidIndex(Index))
		{
			continue;
		}
		const float Exposure = EnvironmentalContactPoolWindExposure[Index];
		const FVector ProposedOffset = EnvironmentalContactPoolWindOffsetCm[Index] +
			EnvironmentalContactParticleStats.LastResolvedWindVelocityCmPerSecond *
			(StepSeconds * Exposure);
		const FVector BoundedOffset = ProposedOffset.GetClampedToMaxSize(
			MaxEnvironmentalParticleWindOffsetCm);
		const FVector DriftDelta = BoundedOffset - EnvironmentalContactPoolWindOffsetCm[Index];
		if (DriftDelta.IsNearlyZero())
		{
			continue;
		}
		Component->AddWorldOffset(DriftDelta, false, nullptr, ETeleportType::TeleportPhysics);
		EnvironmentalContactPoolWindOffsetCm[Index] = BoundedOffset;
		++EnvironmentalContactParticleStats.LastWindDrivenComponentCount;
	}
	EnvironmentalContactParticleStats.WindDrivenComponentUpdateCount +=
		EnvironmentalContactParticleStats.LastWindDrivenComponentCount;
}

bool UAcEffectsDomain::EnsureEnvironmentalContactParticlePool()
{
	if (EnvironmentalContactPool.Num() == EnvironmentalContactPoolSize &&
		EnvironmentalContactPoolActor != nullptr)
	{
		EnvironmentalContactParticleStats.bAssetsReady = true;
		return true;
	}
	if (bEnvironmentalContactAssetsUnavailable) { return false; }
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World) { return false; }

	if (EnvironmentalContactSystems.Num() != UE_ARRAY_COUNT(EnvironmentalContactSystemPaths) ||
		EnvironmentalContactSystems.Contains(nullptr))
	{
		TArray<TObjectPtr<UNiagaraSystem>> LoadedSystems;
		LoadedSystems.Reserve(UE_ARRAY_COUNT(EnvironmentalContactSystemPaths));
		for (const TCHAR* Path : EnvironmentalContactSystemPaths)
		{
			LoadedSystems.Add(LoadObject<UNiagaraSystem>(nullptr, Path));
		}
		WadingSpraySystem = LoadObject<UNiagaraSystem>(nullptr, WadingSpraySystemPath);
		if (LoadedSystems.Contains(nullptr) || WadingSpraySystem == nullptr)
		{
			bEnvironmentalContactAssetsUnavailable = true;
			++EnvironmentalContactParticleStats.AssetLoadFailureCount;
			EnvironmentalContactParticleStats.bAssetsReady = false;
			UE_LOG(LogAcObjectMirror, Warning,
				TEXT("Effects environmental contact systems are unavailable; disabling P3C for this world"));
			return false;
		}
		EnvironmentalContactSystems = MoveTemp(LoadedSystems);
	}

	if (EnvironmentalContactPoolActor)
	{
		EnvironmentalContactPoolActor->Destroy();
		EnvironmentalContactPoolActor = nullptr;
	}
	// The spray component lives on the pool actor; a rebuilt actor gets a fresh one on demand.
	WadingSprayComponent = nullptr;
	EnvironmentalContactPool.Reset();
	EnvironmentalContactPoolTimers.Reset();
	EnvironmentalContactPoolWindExposure.Reset();
	EnvironmentalContactPoolWindOffsetCm.Reset();
	EnvironmentalContactPoolCursor = 0;

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	EnvironmentalContactPoolActor = World->SpawnActor<AActor>(
		AActor::StaticClass(), FTransform::Identity, Params);
	if (!EnvironmentalContactPoolActor) { return false; }
	EnvironmentalContactPoolActor->Tags.Add(TEXT("AcEnvironmentalContactParticles"));
	USceneComponent* Root = NewObject<USceneComponent>(
		EnvironmentalContactPoolActor, TEXT("AcEnvironmentalContactParticleRoot"));
	Root->SetMobility(EComponentMobility::Movable);
	Root->RegisterComponent();
	EnvironmentalContactPoolActor->SetRootComponent(Root);

	EnvironmentalContactPool.Reserve(EnvironmentalContactPoolSize);
	for (int32 Index = 0; Index < EnvironmentalContactPoolSize; ++Index)
	{
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>(
			EnvironmentalContactPoolActor,
			*FString::Printf(TEXT("AcEnvironmentalContactParticle_%02d"), Index));
		Component->SetupAttachment(Root);
		Component->SetAutoActivate(false);
		Component->SetAutoDestroy(false);
		Component->RegisterComponent();
		EnvironmentalContactPool.Add(Component);
	}
	EnvironmentalContactPoolTimers.SetNum(EnvironmentalContactPool.Num());
	EnvironmentalContactPoolWindExposure.SetNumZeroed(EnvironmentalContactPool.Num());
	EnvironmentalContactPoolWindOffsetCm.SetNumZeroed(EnvironmentalContactPool.Num());
	EnvironmentalContactParticleStats.PoolSize = EnvironmentalContactPool.Num();
	EnvironmentalContactParticleStats.bAssetsReady = true;
	return true;
}

bool UAcEffectsDomain::SpawnEnvironmentalContactParticle(const FAcFootstepEffectV1& Effect,
	const FVector& AbsoluteWorldCm, float YawDegrees, float WindExposure,
	const FVector& ParticleWindCmPerSecond2, const FVector& GroundNormal)
{
	const int32 SystemIndex = static_cast<int32>(Effect.Class) - 1;
	if (SystemIndex < 0 || !EnsureEnvironmentalContactParticlePool() ||
		!EnvironmentalContactSystems.IsValidIndex(SystemIndex) ||
		EnvironmentalContactSystems[SystemIndex] == nullptr)
	{
		return false;
	}
	UNiagaraComponent* Slot = nullptr;
	int32 SlotIndex = INDEX_NONE;
	for (int32 Offset = 0; Offset < EnvironmentalContactPool.Num(); ++Offset)
	{
		const int32 Index = (EnvironmentalContactPoolCursor + Offset) %
			EnvironmentalContactPool.Num();
		UNiagaraComponent* Candidate = EnvironmentalContactPool[Index];
		if (Candidate && !Candidate->IsActive())
		{
			Slot = Candidate;
			SlotIndex = Index;
			EnvironmentalContactPoolCursor = (Index + 1) % EnvironmentalContactPool.Num();
			break;
		}
	}
	if (!Slot)
	{
		++EnvironmentalContactParticleStats.PoolCapacityDropCount;
		return false;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World) { return false; }
	Slot->SetAsset(EnvironmentalContactSystems[SystemIndex]);
	// The authored bursts kick toward local -X, so face the component along the travel.
	Slot->SetWorldLocationAndRotation(AbsoluteWorldCm - FVector(World->OriginLocation),
		FRotator(0.0f, YawDegrees, 0.0f));
	Slot->SetVariableLinearColor(TEXT("User.ContactTint"), Effect.Tint);
	Slot->SetVariableVec3(TEXT("User.ContactWind"), ParticleWindCmPerSecond2);
	// Stateless emitters simulate in component space, so the ground normal goes in unyawed.
	const FVector Normal = GroundNormal.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	Slot->SetVariableVec3(TEXT("User.ContactNormal"),
		FRotator(0.0f, YawDegrees, 0.0f).UnrotateVector(Normal));
	EnvironmentalContactPoolWindExposure[SlotIndex] = FMath::IsFinite(WindExposure)
		? FMath::Clamp(WindExposure, 0.0f, 1.0f) : 0.0f;
	EnvironmentalContactPoolWindOffsetCm[SlotIndex] = FVector::ZeroVector;
	Slot->Activate(true);
	// Cancel this slot's previous deactivate timer before scheduling a new one, so a stale
	// callback from an earlier burst (or one left pending across a stop/restart) cannot fire
	// against this freshly reactivated slot and cut the new burst short.
	FTimerManager& TimerManager = World->GetTimerManager();
	FTimerHandle& SlotTimer = EnvironmentalContactPoolTimers[SlotIndex];
	TimerManager.ClearTimer(SlotTimer);
	TimerManager.SetTimer(SlotTimer,
		FTimerDelegate::CreateWeakLambda(Slot, [Slot]() { Slot->Deactivate(); }),
		ContactSpawnWindowSeconds, false);
	return true;
}

void UAcEffectsDomain::StopEnvironmentalContactParticles(bool bDestroyPool)
{
	if (EnvironmentInteraction && EnvironmentalContactDemandLease.IsValid())
	{
		EnvironmentInteraction->ReleaseDemand(EnvironmentalContactDemandLease);
	}
	EnvironmentalContactDemandLease = {};
	EnvironmentalContactParticleStats.bDemandActive = false;
	for (UNiagaraComponent* Component : EnvironmentalContactPool)
	{
		if (Component) { Component->DeactivateImmediate(); }
	}
	// Cancel any pending per-slot deactivate timers so they cannot fire against a slot that a
	// later burst reactivates after this stop.
	if (UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		FTimerManager& TimerManager = World->GetTimerManager();
		for (FTimerHandle& Handle : EnvironmentalContactPoolTimers)
		{
			TimerManager.ClearTimer(Handle);
		}
	}
	StopWadingSpray();
	EnvironmentalContactSourceEpoch = {};
	EnvironmentalContactEmissionTracks.Reset();
	PlayerFootfalls = FPlayerFootfallState();
	EnvironmentalContactParticleStats.LastContactGeneration = 0;
	EnvironmentalContactParticleStats.LastSourceFrameIndex = 0;
	EnvironmentalContactParticleStats.LastWindDrivenComponentCount = 0;
	EnvironmentalContactParticleStats.LastResolvedWindVelocityCmPerSecond = FVector::ZeroVector;
	EnvironmentalContactPoolWindExposure.Init(0.0f, EnvironmentalContactPool.Num());
	EnvironmentalContactPoolWindOffsetCm.Init(FVector::ZeroVector, EnvironmentalContactPool.Num());
	if (bDestroyPool)
	{
		if (EnvironmentalContactPoolActor)
		{
			AcWorldTeardown::DestroyActorUnlessTearingDown(EnvironmentalContactPoolActor);
		}
		EnvironmentalContactPoolActor = nullptr;
		EnvironmentalContactPool.Reset();
		EnvironmentalContactPoolTimers.Reset();
		EnvironmentalContactPoolWindExposure.Reset();
		EnvironmentalContactPoolWindOffsetCm.Reset();
		EnvironmentalContactSystems.Reset();
		WadingSprayComponent = nullptr;
		WadingSpraySystem = nullptr;
		EnvironmentalContactPoolCursor = 0;
		EnvironmentalContactParticleStats.PoolSize = 0;
		EnvironmentalContactParticleStats.bAssetsReady = false;
		bEnvironmentalContactAssetsUnavailable = false;
	}
}
