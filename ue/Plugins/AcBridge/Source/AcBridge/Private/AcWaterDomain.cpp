#include "AcWaterDomain.h"
#include "AcDomainProfile.h"

#include "AcAssetLibrary.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcLightingController.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWaterUnderwaterReviewed.h"
#include "AcWeatherDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcWorldStreamer.h"
#include "MattekarRenditionSubsystem.h"
#include "ProceduralMeshComponent.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

#include "Async/Async.h"
#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Containers/Queue.h"
#include "Components/SceneComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeLock.h"
#include "UObject/SoftObjectPath.h"

#include "AcWaterDomainInternal.h"

namespace
{
	// ADR 0031 P3B interaction-field policy constants.
	constexpr int32 MaxRainRingsPerFrameV1 = 8;
	constexpr float WaterWakeSurfaceBandCm = 400.0f; // vertical band around the base surface
	constexpr float MinWakeSweepCm = 20.0f;          // reject stationary movers
	constexpr float MaxWakeSweepCm = 4000.0f;        // reject teleports/huge jumps
	constexpr float WaterWakeCreatureRadiusCm = 20000.0f; // nonzero: 0 grants no creatures

	// ADR 0031 section 6 body-class wave recipe. Fixed band budget (a material graph cannot
	// iterate a dynamic count); a zero-amplitude band is inert. Values are bounded per class and
	// version-tagged; P4 art review tunes the exact look. Ocean, Lake and River are active (River
	// gained a flowing recipe in the #1009 night recert; its flow DIRECTION binding stays
	// deferred); Interior/Special/Unknown stay still.
}

UAcWaterDomain::UAcWaterDomain()
	: AsyncState(MakeShared<FAsyncState, ESPMode::ThreadSafe>()),
	  Cancellation(MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false))
{
}

UAcWaterDomain::~UAcWaterDomain() = default;

void UAcWaterDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	RuntimeWorld = Owner.GetWorld();
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
	SurfaceResponse = Owner.GetDomain<UAcSurfaceResponseDomain>();
	AssetLibrary = Owner.GetDomain<UAcAssetLibrary>();
	EnvironmentInteraction = Owner.GetDomain<UAcEnvironmentInteractionDomain>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	WaterQuality = UMattekarPlayerSettings::Get()->GetWaterQuality();
	LoadUnderwaterReviewedBodies();
	if (LegacyView)
	{
		TWeakObjectPtr<UAcWaterDomain> WeakThis(this);
		LegacyView->SetOriginalViewEnterSink([WeakThis]()
		{
			if (UAcWaterDomain* Domain = WeakThis.Get())
			{
				Domain->OnOriginalViewEnterBegin();
			}
		});
	}
	RenditionSubsystem = Owner.GetWorld() && Owner.GetWorld()->GetGameInstance()
		? Owner.GetWorld()->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>()
		: nullptr;
	if (Streamer)
	{
		TWeakObjectPtr<UAcWaterDomain> WeakThis(this);
		Streamer->SetWaterLifecycleSink(
			[WeakThis](const FAcWaterLandblockLifecycleEventV1& Event)
			{
				UAcWaterDomain* Domain = WeakThis.Get();
				return Domain ? Domain->HandleLandblockLifecycle(Event) : false;
			});
	}
	RegisterRenditionParticipant();
}

void UAcWaterDomain::Deinitialize()
{
	UnregisterRenditionParticipant();
	if (Streamer) { Streamer->ClearWaterLifecycleSink(); }
	CancelAndWait();
	ClearStagedLandblocks(true);
	Candidate.Reset();
	ResidentLandblocks.Reset();
	PendingLandblocks.Reset();
	BudgetDeferredLandblocks.Reset();
	OwnershipBindingDeferredLandblocks.Reset();
	FailedLandblocks.Reset();
	ReservedAsyncBytes = 0;
	EnvironmentSeamStats = {};
	if (EnvironmentInteraction && ContactDemandLease.IsValid())
	{
		EnvironmentInteraction->ReleaseDemand(ContactDemandLease);
	}
	ContactDemandLease = {};
	InteractionField.Reset();
	PlayerWadingWake.Reset();
	LastMpcWakeCollection.Reset();
	LastMpcWakeValues.Reset();
	WaterWakeGate = 0.0f;
	WaterRingGate = 0.0f;
	ForceUnderwaterOff();
	DestroyUnderwaterVolume();
	if (LegacyView) { LegacyView->ClearOriginalViewEnterSink(); }
	UnderwaterReviewedBodies.Reset();
	bOvSuppressed = false;
	LegacyView = nullptr;
	RenditionSubsystem = nullptr;
	EnvironmentInteraction = nullptr;
	AssetLibrary = nullptr;
	SurfaceResponse = nullptr;
	Streamer = nullptr;
	Subsystem = nullptr;
	RuntimeWorld = nullptr;
}

void UAcWaterDomain::SetWaterQuality(EAcWaterQuality InQuality)
{
	if (!StaticEnum<EAcWaterQuality>()->IsValidEnumValue(static_cast<int64>(InQuality)))
	{
		InQuality = EAcWaterQuality::High;
	}
	WaterQuality = InQuality;
	const float Scalar = static_cast<float>(WaterQuality);
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		AActor* Actor = Pair.Value.IsValid() ? Pair.Value->SurfaceActor.Get() : nullptr;
		if (!Actor)
		{
			continue;
		}
		TArray<UProceduralMeshComponent*> Components;
		Actor->GetComponents(Components);
		for (UProceduralMeshComponent* Component : Components)
		{
			if (UMaterialInstanceDynamic* Mid = Component
				? Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)) : nullptr)
			{
				Mid->SetScalarParameterValue(TEXT("WaterQuality"), Scalar);
			}
		}
	}
}

bool UAcWaterDomain::CommitResolvedCandidate(
	const FMattekarWaterPresentationResolution& Resolution,
	TConstArrayView<uint8> AcwrBytes,
	TConstArrayView<uint8> AcwbBytes,
	TConstArrayView<uint8> AcwtBytes,
	TConstArrayView<uint8> AcwmBytes,
	FString& OutError)
{
	OutError.Reset();
	if (!IsInGameThread())
	{
		OutError = TEXT("water candidate commit must run on the game thread");
		return false;
	}
	TSharedPtr<const FCandidate, ESPMode::ThreadSafe> Prepared;
	if (!PrepareResolvedCandidate(
			Resolution, AcwrBytes, AcwbBytes, AcwtBytes, AcwmBytes, Prepared, OutError))
	{
		return false;
	}
	return CommitPreparedCandidate(MoveTemp(Prepared), OutError);
}

bool UAcWaterDomain::PrepareResolvedCandidate(
	const FMattekarWaterPresentationResolution& Resolution,
	TConstArrayView<uint8> AcwrBytes,
	TConstArrayView<uint8> AcwbBytes,
	TConstArrayView<uint8> AcwtBytes,
	TConstArrayView<uint8> AcwmBytes,
	TSharedPtr<const FCandidate, ESPMode::ThreadSafe>& OutCandidate,
	FString& OutError)
{
	OutCandidate.Reset();
	OutError.Reset();
	if (Resolution.TargetKey.IsEmpty() || Resolution.ProviderCandidateId.IsEmpty() ||
		Resolution.PackId.IsEmpty() || Resolution.CatalogEpoch == 0 ||
		Resolution.Family != EMattekarRenditionFamily::Water ||
		Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Classic ||
		Resolution.Effective.Get(EMattekarRenditionFamily::Water) !=
			Resolution.EffectiveRendition ||
		Resolution.RouteDefinitionPath.IsEmpty() || Resolution.RouteMaterialPath.IsEmpty() ||
		Resolution.SurfaceResponseMaterialPath.IsEmpty())
	{
		OutError = TEXT("resolved water candidate metadata is incomplete or not dedicated");
		return false;
	}
	TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Artifacts =
		FAcWaterArtifactGroup::Parse(AcwrBytes, AcwbBytes, AcwtBytes, AcwmBytes, OutError);
	if (!Artifacts)
	{
		return false;
	}
	TSharedRef<FCandidate, ESPMode::ThreadSafe> Prepared = MakeShared<FCandidate, ESPMode::ThreadSafe>();
	Prepared->Artifacts = MoveTemp(Artifacts);
	TSharedRef<TArray<uint8>, ESPMode::ThreadSafe> RetainedAcwt =
		MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
	RetainedAcwt->Append(AcwtBytes.GetData(), AcwtBytes.Num());
	Prepared->AcwtBytes = RetainedAcwt;
	Prepared->TargetKey = Resolution.TargetKey;
	Prepared->ProviderCandidateIdentity = Resolution.ProviderCandidateId;
	Prepared->PackId = Resolution.PackId;
	Prepared->RouteDefinitionPath = Resolution.RouteDefinitionPath;
	Prepared->RouteMaterialPath = Resolution.RouteMaterialPath;
	Prepared->SurfaceResponseMaterialPath = Resolution.SurfaceResponseMaterialPath;
	Prepared->CatalogEpoch = Resolution.CatalogEpoch;
	Prepared->EffectiveRendition = static_cast<uint8>(Resolution.EffectiveRendition);
	Prepared->ProviderRole = static_cast<uint8>(Resolution.ProviderRole);
	for (const FAcWaterOwnershipRegionV1& Region :
		Prepared->Artifacts->GetIndexAndTiles().GetOwnershipRegions())
	{
		const FAcWaterMaskRegionV1* MaskRegion = Prepared->Artifacts->GetMask().FindRegion(Region.RegionId);
		if (MaskRegion == nullptr)
		{
			OutError = TEXT("resolved water candidate lost its validated ACWM ownership region");
			return false;
		}
		Prepared->TilesByLandblock.FindOrAdd(MaskRegion->BoundLandblock).AddUnique(Region.TileId);
	}
	for (TPair<uint32, TArray<FAcWaterDigest>>& Pair : Prepared->TilesByLandblock)
	{
		Pair.Value.Sort();
	}
	if (Prepared->TilesByLandblock.IsEmpty())
	{
		OutError = TEXT("resolved water candidate contains no ownership-region tile requests");
		return false;
	}
	OutCandidate = Prepared;
	return true;
}

bool UAcWaterDomain::CommitPreparedCandidate(
	TSharedPtr<const FCandidate, ESPMode::ThreadSafe> Prepared,
	FString& OutError)
{
	OutError.Reset();
	if (!IsInGameThread() || !Prepared)
	{
		OutError = TEXT("prepared water candidate commit requires game-thread validated state");
		return false;
	}
	if (Candidate &&
		Candidate->ProviderCandidateIdentity == Prepared->ProviderCandidateIdentity &&
		Candidate->CatalogEpoch == Prepared->CatalogEpoch &&
		Candidate->EffectiveRendition == Prepared->EffectiveRendition &&
		Candidate->ProviderRole == Prepared->ProviderRole &&
		Candidate->TargetKey == Prepared->TargetKey &&
		Candidate->PackId == Prepared->PackId &&
		Candidate->RouteDefinitionPath == Prepared->RouteDefinitionPath &&
		Candidate->RouteMaterialPath == Prepared->RouteMaterialPath &&
		Candidate->SurfaceResponseMaterialPath == Prepared->SurfaceResponseMaterialPath)
	{
		// ADR 0031 P4A (F3/F12/F14): an unchanged-candidate re-resolution is still a candidate
		// presentation commit -- it releases the OV fence (if OV has returned) and restores
		// eligibility for any already-committed region (recovers a clear-then-reflip to the same
		// candidate). This does not invalidate eligibility, so a rejected replacement is unaffected.
		OnCandidatePresentationCommitted();
		return true;
	}
	// ADR 0031 P4A (F12/f2): a rejected replacement retains the old, still-valid candidate, so its
	// surfaces must stay eligible. Do not invalidate before the preflight; and if
	// BeginNewStagingGeneration fails after releasing some regions, restore eligibility for whatever
	// stayed committed so the old candidate's pass is not stranded off.
	if (!CanReleaseStagedLandblocks())
	{
		OutError = TEXT("prior dedicated water state is not ready for inverse handoff");
		return false;
	}
	if (!BeginNewStagingGeneration())
	{
		for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
		{
			if (Pair.Value.IsValid() && Pair.Value->bDedicatedCommitted)
			{
				Pair.Value->bUnderwaterEligible = true;
			}
		}
		OutError = TEXT("prior dedicated water state rejected candidate replacement");
		return false;
	}
	if (SurfaceResponse && !SurfaceResponse->ConfigureClassicWaterRainRoutes(
			Prepared->Artifacts->GetMaskShared(), OutError))
	{
		return false;
	}
	Candidate = MoveTemp(Prepared);
	FailedLandblocks.Reset();
	OnCandidatePresentationCommitted();
	return true;
}

bool UAcWaterDomain::ClearResolvedCandidate()
{
	check(IsInGameThread());
	// ADR 0031 P4A (F11): a clear durably intends route->Classic, so invalidate underwater
	// eligibility and clear the optical pass at the HEAD, before the fallible preflight. Even a
	// clear that then preflight-fails (retaining the candidate, with no retry) must keep the pass
	// off until a genuine fresh commit re-establishes a Dedicated surface.
	MarkAllRegionsUnderwaterIneligible();
	ForceUnderwaterOff();
	if (!CanReleaseStagedLandblocks() || !BeginNewStagingGeneration())
	{
		return false;
	}
	Candidate.Reset();
	// Successful route->Classic clear: no dedicated water remains, so release the Water-owned
	// post-process volume (f6). A failed clear above keeps the volume for the retained candidate.
	DestroyUnderwaterVolume();
	return true;
}

void UAcWaterDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
#if WITH_DEV_AUTOMATION_TESTS
	// ADR 0031 P5C package-proof timing: measure the domain's own per-frame tick cost. The body
	// below is linear (no early return), so a start/end pair is exact.
	const uint64 TickStartCycles = FPlatformTime::Cycles64();
#endif
	const bool bProfile = AcDomainProfile::IsEnabled();
	double MsCollect = 0.0, MsStaging = 0.0, MsSeams = 0.0, MsField = 0.0, MsBindings = 0.0,
		MsUnderwater = 0.0;
	TSet<uint32> Resident;
	if (Ctx.bInWorld)
	{
		// Dedicated water is render-side work (surface actors, terrain-MID ownership writes). A
		// headless run (-nullrhi, issue #1145) spawns bare terrain placeholders with no mesh or
		// MID, so staging could never bind ownership and would defer and retry every landblock
		// each pump. Skip the pump there; the streamer's lifecycle bookkeeping is unaffected.
		if (FApp::CanEverRender())
		{
			{
				AcDomainProfile::FScopedMs Scope(bProfile, MsCollect);
				CollectResidentLandblocks(Resident);
			}
			AcDomainProfile::FScopedMs Scope(bProfile, MsStaging);
			PumpStaging(Resident);
		}
	}
	// Stall and coherent out-of-world/character-select frames dispatch once before
	// immediate OnBridgeLost teardown. Do not pump either forward staging or inverse
	// handoff on that neutral frame; the new WorldGone generation cancels both.
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsSeams);
		if (SurfaceResponse && EnvironmentInteraction)
		{
			ConsumeEnvironmentSeams(
				SurfaceResponse->GetEnvironmentPresentationState(),
				EnvironmentInteraction->GetContactFrame());
		}
		else
		{
			InvalidateEnvironmentSeams();
		}
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsField);
		UpdateInteractionField(Dt);
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsBindings);
		UpdateDedicatedSurfaceResponseBindings();
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsUnderwater);
		UpdateUnderwaterPass(Ctx, Dt);
	}
	if (bProfile)
	{
		UE_LOG(LogAcWaterDomain, Log,
			TEXT("[water-prof] staged %d | collect %.3f | staging %.3f | seams %.3f | field %.3f | bindings %.3f (miss 0x%x) | underwater %.3f"),
			StagedLandblocks.Num(), MsCollect, MsStaging, MsSeams, MsField, MsBindings,
			LastBindMismatchMask, MsUnderwater);
	}
#if WITH_DEV_AUTOMATION_TESTS
	LastTickMilliseconds = static_cast<float>(FPlatformTime::ToMilliseconds64(
		FPlatformTime::Cycles64() - TickStartCycles));
#endif
}

void UAcWaterDomain::OnBridgeLost()
{
	// ADR 0031 P4A: clear the optical pass, invalidate all eligibility, and release the Water-owned
	// post-process volume before the world teardown (f6).
	MarkAllRegionsUnderwaterIneligible();
	ForceUnderwaterOff();
	DestroyUnderwaterVolume();
	BeginNewStagingGeneration(true);
	InvalidateEnvironmentSeams();
}

bool UAcWaterDomain::HandleLandblockLifecycle(
	const FAcWaterLandblockLifecycleEventV1& Event)
{
	check(IsInGameThread());
	if (Event.Kind == EAcWaterLandblockLifecycleV1::ClassicReady)
	{
		return true;
	}
	TSharedPtr<FStagedLandblock>* Found = StagedLandblocks.Find(Event.Landblock);
	if (!Found || !Found->IsValid())
	{
		return true;
	}
	FStagedLandblock& Staged = **Found;
	if (Staged.bHasOwnershipBinding && Event.StreamGeneration != 0 &&
		Staged.OwnershipBinding.StreamGeneration != Event.StreamGeneration)
	{
		return true;
	}
	const uint64 Bytes = static_cast<uint64>(Staged.PayloadBytes.Num());
	const bool bRestored = ReleaseStagedLandblock(
		Staged, Event.Kind == EAcWaterLandblockLifecycleV1::WorldGone);
	if (!bRestored)
	{
		return false;
	}
	StagedLandblocks.Remove(Event.Landblock);
	ResidentBytes = Bytes <= ResidentBytes ? ResidentBytes - Bytes : 0;
	PendingLandblocks.Remove(Event.Landblock);
	BudgetDeferredLandblocks.Remove(Event.Landblock);
	OwnershipBindingDeferredLandblocks.Remove(Event.Landblock);
	FailedLandblocks.Remove(Event.Landblock);
	return bRestored;
}

void UAcWaterDomain::ConsumeEnvironmentSeams(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentContactFrame& Contacts)
{
	const bool bNewObservation =
		EnvironmentSeamStats.EnvironmentStateGeneration !=
			Environment.EnvironmentStateGeneration ||
		EnvironmentSeamStats.ContactGeneration != Contacts.ContactGeneration;
	EnvironmentSeamStats.EnvironmentStateGeneration =
		Environment.EnvironmentStateGeneration;
	EnvironmentSeamStats.ContactGeneration = Contacts.ContactGeneration;
	EnvironmentSeamStats.SourceFrameIndex = Contacts.SourceFrameIndex;
	EnvironmentSeamStats.ObservedMoverCount = 0;
	EnvironmentSeamStats.bCoherent = false;

	auto Reject = [&](EAcWaterEnvironmentSeamStateV1 State, uint64& Counter)
	{
		EnvironmentSeamStats.State = State;
		if (bNewObservation)
		{
			++Counter;
		}
	};
	if (!Environment.bValid || !Environment.bWeatherValid)
	{
		Reject(EAcWaterEnvironmentSeamStateV1::InvalidEnvironment,
			EnvironmentSeamStats.InvalidEnvironmentFrameCount);
		return;
	}
	if (!Contacts.bValid)
	{
		Reject(EAcWaterEnvironmentSeamStateV1::InvalidContacts,
			EnvironmentSeamStats.InvalidContactFrameCount);
		return;
	}
	if (Contacts.bDiscontinuity)
	{
		Reject(EAcWaterEnvironmentSeamStateV1::Discontinuity,
			EnvironmentSeamStats.DiscontinuityFrameCount);
		return;
	}
	if (Contacts.bIncomplete)
	{
		Reject(EAcWaterEnvironmentSeamStateV1::Incomplete,
			EnvironmentSeamStats.IncompleteFrameCount);
		return;
	}
	const bool bSameSource =
		Contacts.SourceEpoch.BridgeEpoch == Environment.BridgeEpoch &&
		Contacts.SourceEpoch.WorldEpoch == Environment.WorldEpoch &&
		Contacts.SourceEpoch.LastAcceptedTeleportSequence == Environment.TeleportSequence &&
		Contacts.SourceFrameIndex == Environment.SourceFrameSerial;
	if (!bSameSource)
	{
		Reject(EAcWaterEnvironmentSeamStateV1::SourceMismatch,
			EnvironmentSeamStats.SourceMismatchFrameCount);
		return;
	}

	EnvironmentSeamStats.State = EAcWaterEnvironmentSeamStateV1::Coherent;
	EnvironmentSeamStats.bCoherent = true;
	EnvironmentSeamStats.ObservedMoverCount = static_cast<uint32>(Contacts.Movers.Num());
	if (bNewObservation)
	{
		++EnvironmentSeamStats.CoherentFrameCount;
	}
}

void UAcWaterDomain::InvalidateEnvironmentSeams()
{
	EnvironmentSeamStats.EnvironmentStateGeneration = 0;
	EnvironmentSeamStats.ContactGeneration = 0;
	EnvironmentSeamStats.SourceFrameIndex = 0;
	EnvironmentSeamStats.ObservedMoverCount = 0;
	EnvironmentSeamStats.State = EAcWaterEnvironmentSeamStateV1::Unavailable;
	EnvironmentSeamStats.bCoherent = false;
}

void UAcWaterDomain::UpdateInteractionField(float Dt)
{
	if (!SurfaceResponse || !EnvironmentInteraction)
	{
		if (EnvironmentInteraction && ContactDemandLease.IsValid())
		{
			EnvironmentInteraction->ReleaseDemand(ContactDemandLease);
			ContactDemandLease = {};
		}
		WaterWakeGate = 0.0f;
		WaterRingGate = 0.0f;
		PlayerWadingWake.Reset();
	LastMpcWakeCollection.Reset();
	LastMpcWakeValues.Reset();
		return;
	}
	const FAcEnvironmentPresentationState& Environment =
		SurfaceResponse->GetEnvironmentPresentationState();
	const FAcEnvironmentContactFrame& Contacts = EnvironmentInteraction->GetContactFrame();
	const bool bReduced = UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion();
	const AcWaterDomainInternal::FAcWaterResponseInputsV1 Inputs = AcWaterDomainInternal::ComputeDedicatedResponseInputs(Environment, bReduced);
	const uint8 Quality = static_cast<uint8>(WaterQuality);
	const bool bDedicated = Candidate.IsValid();
	// ADR 0031 sections 4/5/9 quality/motion policy: player wakes at Medium+, creature wakes at
	// High+, rings need Weather+Surface On and Medium+, reduced motion suppresses all wakes.
	const bool bPlayerWakes = bDedicated && !bReduced &&
		Quality >= static_cast<uint8>(EAcWaterQuality::Medium);
	const bool bCreatureWakes = bDedicated && !bReduced &&
		Quality >= static_cast<uint8>(EAcWaterQuality::High);
	const bool bRings = bDedicated && Inputs.bRainResponse &&
		Quality >= static_cast<uint8>(EAcWaterQuality::Medium);
	WaterWakeGate = (bPlayerWakes || bCreatureWakes) ? 1.0f : 0.0f;
	WaterRingGate = bRings ? 1.0f : 0.0f;

	if (bPlayerWakes || bCreatureWakes)
	{
		FEnvironmentContactDemandV1 Demand;
		Demand.bPlayerBodySweep = bPlayerWakes;
		// Issue #1581: the drawn skeleton anchors the wading wake (the object position leads it).
		Demand.bPrecisePlayerFeetKnees = bPlayerWakes;
		Demand.bCreatureBodySweeps = bCreatureWakes;
		Demand.CreatureRadiusCm = WaterWakeCreatureRadiusCm;
		Demand.CreatureCount = FAcWaterInteractionFieldV1::MaxWakeCreaturePerFrame;
		FEnvironmentContactDemandLeaseV1 Refreshed;
		if (!ContactDemandLease.IsValid())
		{
			ContactDemandLease = EnvironmentInteraction->AcquireDemand(TEXT("water"), Demand);
		}
		else if (EnvironmentInteraction->RefreshDemand(ContactDemandLease, Demand, Refreshed))
		{
			ContactDemandLease = Refreshed;
		}
		else
		{
			ContactDemandLease = EnvironmentInteraction->AcquireDemand(TEXT("water"), Demand);
		}
	}
	else if (ContactDemandLease.IsValid())
	{
		EnvironmentInteraction->ReleaseDemand(ContactDemandLease);
		ContactDemandLease = {};
	}

	// Issue #1581: the player's wake is the wading wake (bow churn, path rings, churned foam)
	// shaded from PlayerWadingWake, not a field stamp; it follows the player-wake policy above.
	UpdatePlayerWadingWake(Environment, Contacts, Dt, bPlayerWakes && bDedicated);

	FAcWaterFieldGateV1 Gate;
	Gate.WorldEpoch = Environment.WorldEpoch;
	Gate.SourceEpoch = Contacts.SourceEpoch;
	Gate.bCoherent = EnvironmentSeamStats.bCoherent;
	Gate.bReducedMotion = bReduced;

	TArray<FAcWaterWakeInputV1> Wakes;
	TArray<FAcWaterRainInputV1> Rains;
	if (bDedicated && Candidate && Gate.bCoherent)
	{
		auto FindCommittedRegion =
			[this](const FAcWaterDigest& RegionId) -> const FStagedLandblock*
		{
			for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
			{
				const FStagedLandblock* Region = Pair.Value.Get();
				if (Region && Region->bDedicatedCommitted &&
					Region->OwnershipBinding.RegionId == RegionId)
				{
					return Region;
				}
			}
			return nullptr;
		};
		if (bPlayerWakes || bCreatureWakes)
		{
			const FAcWaterMaskArtifact& Mask = Candidate->Artifacts->GetMask();
			for (const FAcEnvironmentMoverContactV1& Mover : Contacts.Movers)
			{
				const bool bPlayer =
					Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody;
				// The player's wake is PlayerWadingWake (above); stamps carry creatures only.
				if (bPlayer || !bCreatureWakes) { continue; }
				if (!Mover.bHasSweep ||
					Mover.Confidence == EAcEnvironmentContactConfidenceV1::Invalid)
				{
					continue;
				}
				// Require positive displacement (bSourceMoving can be set with Start==End).
				const float Sweep = static_cast<float>(
					FVector::Dist(Mover.StartAbsoluteCm, Mover.EndAbsoluteCm));
				if (Sweep < MinWakeSweepCm || Sweep > MaxWakeSweepCm) { continue; }
				FAcWaterDigest RegionId;
				if (!Mask.ResolveOwnershipRegion(Mover.EndAbsoluteCm, RegionId)) { continue; }
				const FStagedLandblock* Region = FindCommittedRegion(RegionId);
				if (!Region) { continue; }
				// Base-surface proximity: absolute-UE Z equals AC Z (AcWorldToUe Z is a pure
				// offset), so compare the contact Z directly against the region base Z.
				if (FMath::Abs(static_cast<float>(Mover.EndAbsoluteCm.Z) - Region->RegionBaseZcm) >
					WaterWakeSurfaceBandCm)
				{
					continue;
				}
				FAcWaterWakeInputV1 Wake;
				Wake.BodyId = Region->OwnershipBinding.BodyId;
				Wake.SourceObjectId = Mover.SourceObjectId;
				Wake.ObjectEpoch = Mover.ObjectEpoch;
				Wake.StartAbsoluteCm = Mover.StartAbsoluteCm;
				Wake.EndAbsoluteCm = Mover.EndAbsoluteCm;
				Wake.RadiusCm = Mover.RadiusCm;
				Wake.bPlayer = bPlayer;
				Wakes.Add(Wake);
			}
		}
		if (bRings)
		{
			// Deterministic frame-global budget allocation: drain committed regions in ascending
			// landblock order, not TMap iteration order.
			TArray<uint32> OrderedLandblocks;
			OrderedLandblocks.Reserve(StagedLandblocks.Num());
			for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
			{
				OrderedLandblocks.Add(Pair.Key);
			}
			OrderedLandblocks.Sort();
			int32 Budget = MaxRainRingsPerFrameV1;
			for (uint32 Landblock : OrderedLandblocks)
			{
				if (Budget <= 0)
				{
					++RainRingOmittedCount;
					break;
				}
				const TSharedPtr<FStagedLandblock>* Found = StagedLandblocks.Find(Landblock);
				FStagedLandblock* Staged = Found ? Found->Get() : nullptr;
				if (!Staged || !Staged->bDedicatedCommitted ||
					!Staged->RainRouteHandle.IsValid())
				{
					continue;
				}
				TArray<FAcRainImpactEventV1> NewImpacts;
				if (!SurfaceResponse->DrainWaterRainImpacts(Staged->RainRouteHandle,
					Staged->RegionBaseZcm, WaterWakeSurfaceBandCm, Budget, NewImpacts))
				{
					continue;
				}
				for (const FAcRainImpactEventV1& Impact : NewImpacts)
				{
					FAcWaterRainInputV1 Rain;
					Rain.BodyId = Staged->OwnershipBinding.BodyId;
					Rain.CenterAbsoluteCm = Impact.AbsolutePositionCm;
					Rain.ImpactEpoch = Impact.ImpactEpoch;
					Rain.ImpactId = Impact.ImpactId;
					Rains.Add(Rain);
				}
			}
		}
	}
	InteractionField.Update(Gate, Wakes, Rains, Dt);
}

FAcWaterEnvironmentSeamStatsV1 UAcWaterDomain::GetEnvironmentSeamStats() const
{
	FAcWaterEnvironmentSeamStatsV1 Result = EnvironmentSeamStats;
	if (!Result.bCoherent)
	{
		return Result;
	}
	auto RejectCurrent = [&](EAcWaterEnvironmentSeamStateV1 State)
	{
		Result.State = State;
		Result.ObservedMoverCount = 0;
		Result.bCoherent = false;
	};
	if (!SurfaceResponse || !EnvironmentInteraction)
	{
		RejectCurrent(EAcWaterEnvironmentSeamStateV1::Unavailable);
		return Result;
	}
	const FAcEnvironmentPresentationState& Environment =
		SurfaceResponse->GetEnvironmentPresentationState();
	if (!Environment.bValid || !Environment.bWeatherValid ||
		Environment.EnvironmentStateGeneration != Result.EnvironmentStateGeneration)
	{
		RejectCurrent(EAcWaterEnvironmentSeamStateV1::InvalidEnvironment);
		return Result;
	}
	const FAcEnvironmentContactFrame& Contacts = EnvironmentInteraction->GetContactFrame();
	if (!Contacts.bValid || Contacts.ContactGeneration != Result.ContactGeneration)
	{
		RejectCurrent(EAcWaterEnvironmentSeamStateV1::InvalidContacts);
		return Result;
	}
	const bool bSameSource =
		Contacts.SourceEpoch.BridgeEpoch == Environment.BridgeEpoch &&
		Contacts.SourceEpoch.WorldEpoch == Environment.WorldEpoch &&
		Contacts.SourceEpoch.LastAcceptedTeleportSequence == Environment.TeleportSequence &&
		Contacts.SourceFrameIndex == Environment.SourceFrameSerial &&
		Contacts.SourceFrameIndex == Result.SourceFrameIndex;
	if (!bSameSource)
	{
		RejectCurrent(EAcWaterEnvironmentSeamStateV1::SourceMismatch);
	}
	return Result;
}

FAcWaterStagingStatsV1 UAcWaterDomain::GetStagingStats() const
{
	check(IsInGameThread());
	FAcWaterStagingStatsV1 Stats;
	Stats.CandidateGeneration = CandidateGeneration;
	Stats.CatalogEpoch = Candidate ? Candidate->CatalogEpoch : 0;
	Stats.ResidentBytes = ResidentBytes;
	Stats.ReservedAsyncBytes = ReservedAsyncBytes;
	Stats.RetainedAcwtBytes = Candidate && Candidate->AcwtBytes
		? static_cast<uint64>(Candidate->AcwtBytes->Num())
		: 0;
	Stats.MaximumPayloadBytes = MaximumPayloadBytes;
	Stats.StaleCompletionCount = StaleCompletionCount;
	Stats.ResidentLandblockCount = ResidentLandblocks.Num();
	Stats.PendingLandblockCount = PendingLandblocks.Num();
	Stats.StagedLandblockCount = StagedLandblocks.Num();
	Stats.FailedLandblockCount = FailedLandblocks.Num();
	Stats.BudgetDeferredLandblockCount = BudgetDeferredLandblocks.Num();
	Stats.OwnershipBindingDeferredLandblockCount = OwnershipBindingDeferredLandblocks.Num();
	Stats.StaleOwnershipBindingCount = StaleOwnershipBindingCount;
	Stats.PreparedOwnershipResourceCount = Streamer
		? Streamer->GetWaterOwnershipResourceCount() : 0;
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		Stats.PreparedOwnershipBindingCount +=
			Pair.Value.IsValid() && Pair.Value->bHasOwnershipBinding ? 1 : 0;
		Stats.DedicatedOwnershipRegionCount +=
			Pair.Value.IsValid() && Pair.Value->bDedicatedCommitted ? 1 : 0;
		Stats.DedicatedComponentCount += Pair.Value.IsValid() ? Pair.Value->ComponentCount : 0;
		Stats.TerrainDerivedLandblockCount +=
			Pair.Value.IsValid() && Pair.Value->bTerrainDerived ? 1 : 0;
	}
	Stats.ProviderCandidateIdentity = Candidate ? Candidate->ProviderCandidateIdentity : FString();
	TArray<FAcWaterBodyStatusV1> Bodies;
	GetWaterBodyStatus(Bodies);
	Stats.DistinctBodyCount = Bodies.Num();
	for (const FAcWaterBodyStatusV1& Body : Bodies)
	{
		Stats.MixedBodyCount += Body.Effective == EAcWaterBodyCoverageV1::Mixed ? 1 : 0;
	}
	return Stats;
}

#if WITH_DEV_AUTOMATION_TESTS
TArray<uint32> UAcWaterDomain::GetCandidateLandblocksForTesting() const
{
	check(IsInGameThread());
	TArray<uint32> Result;
	if (Candidate)
	{
		Candidate->TilesByLandblock.GetKeys(Result);
		Result.Sort();
	}
	return Result;
}

FString UAcWaterDomain::GetLandblockStagingDiagnosticForTesting(uint32 Landblock) const
{
	check(IsInGameThread());
	TArray<FString> Parts;
	Parts.Add(FString::Printf(TEXT("candidate=%s"), Candidate ? TEXT("present") : TEXT("null")));
	if (Candidate)
	{
		Parts.Add(FString::Printf(TEXT("in_candidate_tiles=%d"),
			Candidate->TilesByLandblock.Contains(Landblock) ? 1 : 0));
	}
	Parts.Add(FString::Printf(TEXT("resident=%d"),
		ResidentLandblocks.Contains(Landblock) ? 1 : 0));
	Parts.Add(FString::Printf(TEXT("terrain_derived_water=%d"),
		Streamer && Streamer->HasTerrainDerivedWater(Landblock) ? 1 : 0));
	if (const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock))
	{
		Parts.Add(FString::Printf(TEXT("staged=1 committed=%d has_ownership_binding=%d terrain_derived=%d"),
			Staged->IsValid() && (*Staged)->bDedicatedCommitted ? 1 : 0,
			Staged->IsValid() && (*Staged)->bHasOwnershipBinding ? 1 : 0,
			Staged->IsValid() && (*Staged)->bTerrainDerived ? 1 : 0));
	}
	else
	{
		Parts.Add(TEXT("staged=0"));
	}
	Parts.Add(FString::Printf(TEXT("pending=%d budget_deferred=%d ownership_deferred=%d"),
		PendingLandblocks.Contains(Landblock) ? 1 : 0,
		BudgetDeferredLandblocks.Contains(Landblock) ? 1 : 0,
		OwnershipBindingDeferredLandblocks.Contains(Landblock) ? 1 : 0));
	if (const FString* Failure = FailedLandblocks.Find(Landblock))
	{
		Parts.Add(FString::Printf(TEXT("failed='%s'"), **Failure));
	}
	return FString::Join(Parts, TEXT(" "));
}
#endif // WITH_DEV_AUTOMATION_TESTS

void UAcWaterDomain::GetWaterBodyStatus(TArray<FAcWaterBodyStatusV1>& OutStatuses) const
{
	check(IsInGameThread());
	OutStatuses.Reset();
	// Dedicated-candidate scoped: Classic mode advertises no dedicated body to report.
	if (!Candidate)
	{
		return;
	}
	TSet<FAcWaterDigest> CommittedRegions;
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		const FStagedLandblock* Staged = Pair.Value.Get();
		if (Staged && Staged->bDedicatedCommitted && Staged->bHasOwnershipBinding)
		{
			CommittedRegions.Add(Staged->OwnershipBinding.RegionId);
		}
	}
	const EAcWaterBodyCoverageV1 DedicatedRoute =
		static_cast<EMattekarRenditionChoiceV1>(Candidate->EffectiveRendition) ==
			EMattekarRenditionChoiceV1::Remastered
			? EAcWaterBodyCoverageV1::DedicatedRemastered
			: EAcWaterBodyCoverageV1::DedicatedRestored;
	// Denominator: every ownership region of the candidate grouped by body, in first-seen order.
	TMap<FAcWaterDigest, int32> BodyIndexById;
	for (const FAcWaterOwnershipRegionV1& Region :
		Candidate->Artifacts->GetIndexAndTiles().GetOwnershipRegions())
	{
		int32 Index;
		if (const int32* Existing = BodyIndexById.Find(Region.BodyId))
		{
			Index = *Existing;
		}
		else
		{
			Index = OutStatuses.Num();
			BodyIndexById.Add(Region.BodyId, Index);
			OutStatuses.AddDefaulted_GetRef().BodyId = Region.BodyId;
		}
		FAcWaterBodyStatusV1& Status = OutStatuses[Index];
		++Status.TotalRegions;
		if (CommittedRegions.Contains(Region.RegionId))
		{
			++Status.DedicatedRegions;
		}
		else
		{
			++Status.ClassicRegions;
		}
	}
	// Issue #1164: the terrain-derived body (the open sea and standing water). Its denominator is
	// the resident landblocks that qualify for a derived region; a body the ACWB never lists, so
	// it is appended here rather than read from the index.
	if (Streamer)
	{
		FAcWaterBodyStatusV1 Derived;
		Derived.BodyId = UAcWorldStreamer::TerrainDerivedWaterBodyId();
		for (uint32 Landblock : ResidentLandblocks)
		{
			if (Candidate->TilesByLandblock.Contains(Landblock) ||
				!Streamer->HasTerrainDerivedWater(Landblock))
			{
				continue;
			}
			++Derived.TotalRegions;
			if (CommittedRegions.Contains(UAcWorldStreamer::TerrainDerivedWaterRegionId(Landblock)))
			{
				++Derived.DedicatedRegions;
			}
			else
			{
				++Derived.ClassicRegions;
			}
		}
		if (Derived.TotalRegions > 0)
		{
			OutStatuses.Add(Derived);
		}
	}
	for (FAcWaterBodyStatusV1& Status : OutStatuses)
	{
		if (Status.DedicatedRegions == 0)
		{
			Status.Effective = EAcWaterBodyCoverageV1::TerrainClassic;
		}
		else if (Status.ClassicRegions == 0)
		{
			Status.Effective = DedicatedRoute;
		}
		else
		{
			Status.Effective = EAcWaterBodyCoverageV1::Mixed;
		}
	}
}

bool UAcWaterDomain::HasStagedLandblock(uint32 Landblock) const
{
	check(IsInGameThread());
	return StagedLandblocks.Contains(Landblock);
}

bool UAcWaterDomain::HasDedicatedLandblock(uint32 Landblock) const
{
	check(IsInGameThread());
	const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
	return Staged && Staged->IsValid() && (*Staged)->bDedicatedCommitted &&
		(*Staged)->SurfaceActor.IsValid();
}

uint64 UAcWaterDomain::GetStagedLandblockBytes(uint32 Landblock) const
{
	check(IsInGameThread());
	const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
	return Staged && Staged->IsValid()
		? static_cast<uint64>((*Staged)->PayloadBytes.Num())
		: 0;
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcWaterDomain::InitializeVisibleHandoffForTesting(
	UWorld* InWorld, UAcWorldStreamer* InStreamer,
	UAcSurfaceResponseDomain* InSurfaceResponse)
{
	RuntimeWorld = InWorld;
	Streamer = InStreamer;
	SurfaceResponse = InSurfaceResponse;
	if (Streamer)
	{
		TWeakObjectPtr<UAcWaterDomain> WeakThis(this);
		Streamer->SetWaterLifecycleSink(
			[WeakThis](const FAcWaterLandblockLifecycleEventV1& Event)
			{
				UAcWaterDomain* Domain = WeakThis.Get();
				return Domain ? Domain->HandleLandblockLifecycle(Event) : false;
			});
	}
}

bool UAcWaterDomain::DedicatedComponentsArePresentationOnlyForTesting(uint32 Landblock) const
{
	const TSharedPtr<FStagedLandblock>* Found = StagedLandblocks.Find(Landblock);
	AActor* Actor = Found && Found->IsValid() ? (*Found)->SurfaceActor.Get() : nullptr;
	if (!Actor || !(*Found)->bDedicatedCommitted || Actor->GetActorEnableCollision())
	{
		return false;
	}
	TArray<UProceduralMeshComponent*> Components;
	Actor->GetComponents(Components);
	if (Components.IsEmpty()) { return false; }
	for (const UProceduralMeshComponent* Component : Components)
	{
		if (!Component || Component->GetCollisionEnabled() != ECollisionEnabled::NoCollision ||
			Component->GetGenerateOverlapEvents() || Component->CanEverAffectNavigation())
		{
			return false;
		}
	}
	return true;
}

bool UAcWaterDomain::DedicatedComponentsUseWaterQualityForTesting(
	uint32 Landblock, EAcWaterQuality Expected) const
{
	const TSharedPtr<FStagedLandblock>* Found = StagedLandblocks.Find(Landblock);
	AActor* Actor = Found && Found->IsValid() ? (*Found)->SurfaceActor.Get() : nullptr;
	if (!Actor || !(*Found)->bDedicatedCommitted)
	{
		return false;
	}
	TArray<UProceduralMeshComponent*> Components;
	Actor->GetComponents(Components);
	if (Components.IsEmpty())
	{
		return false;
	}
	for (const UProceduralMeshComponent* Component : Components)
	{
		const UMaterialInstanceDynamic* Mid = Component
			? Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)) : nullptr;
		float Value = -1.0f;
		if (!Mid || !Mid->GetScalarParameterValue(TEXT("WaterQuality"), Value) ||
			!FMath::IsNearlyEqual(Value, static_cast<float>(Expected)))
		{
			return false;
		}
	}
	return true;
}

void UAcWaterDomain::SetResidentLandblocksForTesting(const TSet<uint32>& InLandblocks)
{
	bUseTestResidentLandblocks = true;
	TestResidentLandblocks = InLandblocks;
}

void UAcWaterDomain::SetMaximumPayloadBytesForTesting(uint64 InMaximumPayloadBytes)
{
	MaximumPayloadBytes = InMaximumPayloadBytes;
}

void UAcWaterDomain::PumpStagingForTesting()
{
	TSet<uint32> Resident;
	CollectResidentLandblocks(Resident);
	PumpStaging(Resident);
}

void UAcWaterDomain::ClearResolvedCandidateForTesting()
{
	ClearResolvedCandidate();
}


bool UAcWaterDomain::WouldAcceptCompletionForTesting(
	uint64 Generation, const FString& CandidateIdentity, uint32 Landblock) const
{
	return WouldAcceptCompletion(Generation, CandidateIdentity, Landblock);
}

void UAcWaterDomain::ConsumeEnvironmentSeamsForTesting(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentContactFrame& Contacts)
{
	ConsumeEnvironmentSeams(Environment, Contacts);
}

FWaterSurfaceResponseHandleV1 UAcWaterDomain::GetSurfaceResponseHandleForTesting(
	uint32 Landblock) const
{
	const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
	return Staged && Staged->IsValid() ? (*Staged)->SurfaceResponseHandle
		: FWaterSurfaceResponseHandleV1{};
}

bool UAcWaterDomain::IsTerrainDerivedLandblockForTesting(uint32 Landblock) const
{
	const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
	return Staged && Staged->IsValid() && (*Staged)->bTerrainDerived;
}

bool UAcWaterDomain::GetDedicatedComponentScalarForTesting(
	uint32 Landblock, FName Parameter, float& OutValue) const
{
	OutValue = 0.0f;
	const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
	AActor* Actor = Staged && Staged->IsValid() ? (*Staged)->SurfaceActor.Get() : nullptr;
	if (!Actor)
	{
		return false;
	}
	TArray<UProceduralMeshComponent*> Components;
	Actor->GetComponents(Components);
	for (const UProceduralMeshComponent* Component : Components)
	{
		const UMaterialInstanceDynamic* Mid = Component
			? Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)) : nullptr;
		if (Mid && Mid->GetScalarParameterValue(Parameter, OutValue))
		{
			return true;
		}
	}
	return false;
}

bool UAcWaterDomain::GetDedicatedComponentVectorForTesting(
	uint32 Landblock, FName Parameter, FLinearColor& OutValue) const
{
	OutValue = FLinearColor::Transparent;
	const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
	AActor* Actor = Staged && Staged->IsValid() ? (*Staged)->SurfaceActor.Get() : nullptr;
	if (!Actor)
	{
		return false;
	}
	TArray<UProceduralMeshComponent*> Components;
	Actor->GetComponents(Components);
	for (const UProceduralMeshComponent* Component : Components)
	{
		const UMaterialInstanceDynamic* Mid = Component
			? Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)) : nullptr;
		if (Mid && Mid->GetVectorParameterValue(Parameter, OutValue))
		{
			return true;
		}
	}
	return false;
}

bool UAcWaterDomain::ComputeDedicatedRainResponseForTesting(
	const FAcEnvironmentPresentationState& Environment, bool bReduceMotion,
	float& OutRainIntensity, FVector2D& OutWind)
{
	const AcWaterDomainInternal::FAcWaterResponseInputsV1 Inputs =
		AcWaterDomainInternal::ComputeDedicatedResponseInputs(Environment, bReduceMotion);
	OutRainIntensity = Inputs.RainIntensity;
	OutWind = Inputs.Wind;
	return Inputs.bRainResponse;
}

bool UAcWaterDomain::GetUnderwaterMaterialScalarForTesting(FName Parameter, float& OutValue) const
{
	OutValue = 0.0f;
	return UnderwaterMid != nullptr && UnderwaterMid->GetScalarParameterValue(Parameter, OutValue);
}

bool UAcWaterDomain::IsUnderwaterVolumeLiveForTesting() const
{
	return UnderwaterVolume != nullptr;
}

bool UAcWaterDomain::IsRegionUnderwaterEligibleForTesting(uint32 Landblock) const
{
	const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
	return Staged && Staged->IsValid() && (*Staged)->bUnderwaterEligible;
}

void UAcWaterDomain::SetUnderwaterReviewedBodiesForTesting(const TArray<FAcWaterDigest>& Bodies)
{
	UnderwaterReviewedBodies.Reset();
	for (const FAcWaterDigest& Body : Bodies)
	{
		UnderwaterReviewedBodies.Add(Body);
	}
}

void UAcWaterDomain::SetCameraSampleForTesting(bool bEnable, const FVector& AbsoluteCm)
{
	bUseTestCameraSample = bEnable;
	TestCameraSampleCm = AbsoluteCm;
}

void UAcWaterDomain::NotifyOriginalViewEnteredForTesting()
{
	OnOriginalViewEnterBegin();
}

float UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(uint8 BodyClass)
{
	return AcWaterDomainInternal::SelectWaterWaveRecipe(BodyClass).CrestTroughCm;
}

float UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(uint8 BodyClass)
{
	return AcWaterDomainInternal::SelectWaterWaveRecipe(BodyClass).FoamStrength01;
}

bool UAcWaterDomain::IsDedicatedSurfaceActorHiddenForTesting(uint32 Landblock) const
{
	const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
	const AActor* Actor = Staged && Staged->IsValid() ? (*Staged)->SurfaceActor.Get() : nullptr;
	return Actor ? Actor->IsHidden() : true;
}

void UAcWaterDomain::UpdateUnderwaterPassForTesting(float Dt)
{
	FAcFrameContextV2 Ctx;
	Ctx.bInWorld = true;
	UpdateUnderwaterPass(Ctx, Dt);
}

bool UAcWaterDomain::GetUnderwaterProbeForTesting(
	uint32 Landblock, FVector& OutCenterAbsCm, float& OutBaseLowZ, float& OutBaseHighZ,
	uint8& OutBodyClass, FAcWaterDigest& OutBodyId) const
{
	OutCenterAbsCm = FVector::ZeroVector;
	OutBaseLowZ = 0.0f;
	OutBaseHighZ = 0.0f;
	OutBodyClass = 0;
	OutBodyId = {};
	const TSharedPtr<FStagedLandblock>* Found = StagedLandblocks.Find(Landblock);
	if (!Found || !Found->IsValid() || !(*Found)->bDedicatedCommitted || !Candidate)
	{
		return false;
	}
	const FStagedLandblock& Staged = **Found;
	const FAcWaterDigest& RegionId = Staged.OwnershipBinding.RegionId;
	const FAcWaterMaskRegionV1* MaskRegion = Candidate->Artifacts->GetMask().FindRegion(RegionId);
	if (!MaskRegion)
	{
		return false;
	}
	const double CenterAcX = 0.5 * (MaskRegion->MinimumXcm + MaskRegion->MaximumXcm);
	const double CenterAcY = 0.5 * (MaskRegion->MinimumYcm + MaskRegion->MaximumYcm);
	OutCenterAbsCm = FVector(CenterAcX, -CenterAcY, 0.0);
	OutBaseLowZ = Staged.RegionBaseZMinCm;
	OutBaseHighZ = Staged.RegionBaseZMaxCm;
	OutBodyId = Staged.OwnershipBinding.BodyId;
	if (const FAcWaterOwnershipRegionV1* Region =
			Candidate->Artifacts->GetIndexAndTiles().FindOwnershipRegion(RegionId))
	{
		OutBodyClass = Region->BodyClass;
	}
	return true;
}
#endif
