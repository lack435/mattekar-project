#include "AcSetupMeshResolver.h"
#include "AcFormalGarden.h"
#include "AcShoWallScrolls.h"
#include "AcDarkDestinyScenery.h"

#include "AcAssetLibrary.h"
#include "AcAssetLibraryUtilities.h"
#include "AcAssetLibraryRenditionParticipants.h"
#include "AcRuntimeContentCacheDomain.h"
#include "Util/AcManifest.h"

#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarRepresentationPlanning.h"
#include "MattekarPlayerSettings.h"

#include "AcBridgeLog.h"

void UAcSetupMeshResolver::Initialize(UAcAssetLibrary& InOwner,
	UMattekarRenditionSubsystem* InRenditionSubsystem,
	UAcRuntimeContentCacheDomain* InRuntimeContentCache, bool bInRuntimeContentReady)
{
	Owner = &InOwner;
	// RenditionSubsystem / RuntimeContentCache / bRuntimeContentReady stay owned by the library and are
	// read live via Owner; these params document the dependency (the epoch seed below aside).
	(void)InRuntimeContentCache;
	(void)bInRuntimeContentReady;
	MirroredSetupMeshCache.Reset();
	MirroredSetupMeshChargeBytes.Reset();
	MirroredSetupMeshCandidateIdentities.Reset();
	MirroredSetupMeshCatalogEpochs.Reset();
	MirroredSetupMeshPending.Reset();
	RuntimeSetupMeshPins.Reset();
	ReportedMissingWorldArtKeys.Reset();
	ReportedUnsupportedWorldArtKeys.Reset();
	MirroredSetupMeshResidentKeys.Reset();
	TouchedMirroredSetupMeshResidentKeys.Reset();
	StreamedSetupMeshResidentKeys.Reset();
	TouchedStreamedSetupMeshResidentKeys.Reset();
#if WITH_DEV_AUTOMATION_TESTS
	SetupMeshProofResidentKeys.Reset();
#endif
	ActiveSetupMeshResidentKeys.Reset();
	FailedSetupMeshCache.ResetForEpoch(0);
	SetupMeshGeneration = 1;
	ObservedSetupMeshCatalogEpoch = InRenditionSubsystem
		? InRenditionSubsystem->GetStatusSnapshotRef().CatalogEpoch : 0;
}

void UAcSetupMeshResolver::Reset()
{
	for (const TPair<FString, uint64>& Pin : RuntimeSetupMeshPins)
	{
		if (Owner && Owner->RuntimeContentCache)
		{
			Owner->RuntimeContentCache->ReleaseBoundStaticMesh(
				static_cast<uint32>(Pin.Value >> 32), static_cast<uint32>(Pin.Value));
		}
	}
	RuntimeSetupMeshPins.Reset();
	ReportedMissingWorldArtKeys.Reset();
	ReportedUnsupportedWorldArtKeys.Reset();
	MirroredSetupMeshPending.Reset();
	MirroredSetupMeshCache.Reset();
	MirroredSetupMeshChargeBytes.Reset();
	MirroredSetupMeshCandidateIdentities.Reset();
	MirroredSetupMeshCatalogEpochs.Reset();
	MirroredSetupMeshResidentKeys.Reset();
	TouchedMirroredSetupMeshResidentKeys.Reset();
	StreamedSetupMeshResidentKeys.Reset();
	TouchedStreamedSetupMeshResidentKeys.Reset();
	ActiveSetupMeshResidentKeys.Reset();
	FailedSetupMeshCache.ResetForEpoch(0);
	ObservedSetupMeshCatalogEpoch = 0;
}

void UAcSetupMeshResolver::FlushForHibernation()
{
	for (const TPair<FString, uint64>& Pin : RuntimeSetupMeshPins)
	{
		if (Owner && Owner->RuntimeContentCache)
		{
			Owner->RuntimeContentCache->ReleaseBoundStaticMesh(
				static_cast<uint32>(Pin.Value >> 32), static_cast<uint32>(Pin.Value));
		}
	}
	RuntimeSetupMeshPins.Reset();
	MirroredSetupMeshPending.Reset();
	MirroredSetupMeshCache.Reset();
	MirroredSetupMeshChargeBytes.Reset();
	MirroredSetupMeshCandidateIdentities.Reset();
	MirroredSetupMeshCatalogEpochs.Reset();
	MirroredSetupMeshResidentKeys.Reset();
	TouchedMirroredSetupMeshResidentKeys.Reset();
	StreamedSetupMeshResidentKeys.Reset();
	TouchedStreamedSetupMeshResidentKeys.Reset();
	ActiveSetupMeshResidentKeys.Reset();
	++SetupMeshGeneration;
}

void UAcSetupMeshResolver::Tick(uint64 CatalogEpoch, uint64& ReleasedStaleLoads)
{
	if (StaticMeshRenditionParticipant.IsValid())
	{
		StaticMeshRenditionParticipant->PollRuntimePrepares();
	}
	if (CatalogEpoch != ObservedSetupMeshCatalogEpoch)
	{
		ObservedSetupMeshCatalogEpoch = CatalogEpoch;
		ResetFailedSetupMeshRepresentations(CatalogEpoch);
		++SetupMeshGeneration;
	}
	// Shares the caller's per-tick eviction budget with the contextual-mesh loop (mirrored entries
	// first, exactly as the pre-extraction single loop pair did); the caller logs the combined total.
	for (auto Iterator = MirroredSetupMeshPending.CreateIterator(); Iterator &&
		ReleasedStaleLoads < FMattekarRenditionLimits::EvictionEntriesPerTick; ++Iterator)
	{
		if (Iterator.Value().CatalogEpoch != CatalogEpoch)
		{
			Iterator.RemoveCurrent();
			++ReleasedStaleLoads;
		}
	}
}

bool UAcSetupMeshResolver::ResolveCatalogSetupMesh(uint32 SetupId, TOptional<uint32> PlacementVariant,
	uint8 RequestedRendition, FMattekarRenditionAssetResolution& OutResolution, uint32& OutCatalogSetupId) const
{
	const FString SemanticKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupId, PlacementVariant);
	const TSet<FString>* FailedCandidates = FailedSetupMeshCache.FindCandidateIdentities(SemanticKey);
	const TSet<FString>* FailedRuntimeRoutes = FailedSetupMeshCache.FindRuntimeRouteIds(SemanticKey);
	const EMattekarRepresentationFallbackReason RuntimeFailureReason =
		FailedSetupMeshCache.FindRuntimeReason(SemanticKey);
	const FName ParticipantId = StaticMeshRenditionParticipant.IsValid()
		? StaticMeshRenditionParticipant->GetParticipantId() : NAME_None;
	auto ResolveCatalogSetup = [&](uint32 CatalogSetupId)
	{
		return Owner->RenditionSubsystem->ResolveAcPortalSetupMesh(
			CatalogSetupId, PlacementVariant,
			static_cast<EMattekarRenditionChoiceV1>(RequestedRendition),
			OutResolution, FailedCandidates, ParticipantId, FailedRuntimeRoutes,
			RuntimeFailureReason == EMattekarRepresentationFallbackReason::Selected
				? EMattekarRepresentationFallbackReason::TransactionUnavailable
				: RuntimeFailureReason);
	};
	// A Dark Destiny Setup that presents as a retail Remastered model takes only that model; anything less
	// (Classic, or the remaster unavailable or failed) keeps Dark Destiny's own art from its own Setup.
	OutCatalogSetupId = SetupId;
	const uint32 RetailSetupId =
		RequestedRendition == static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered)
			? AcDarkDestinyScenery::FindRetailSetupForWorld(SetupId) : 0;
	if (RetailSetupId != 0 && ResolveCatalogSetup(RetailSetupId) &&
		OutResolution.EffectiveRendition == EMattekarRenditionChoiceV1::Remastered)
	{
		OutCatalogSetupId = RetailSetupId;
		return true;
	}
	OutResolution = {};
	return ResolveCatalogSetup(SetupId);
}

bool UAcSetupMeshResolver::PlansRemasteredSetupMesh(uint32 SetupId)
{
	if (!Owner->RenditionSubsystem)
	{
		return false;
	}
	const uint64 CatalogEpoch =
		static_cast<uint64>(Owner->RenditionSubsystem->GetStatusSnapshotRef().CatalogEpoch);
	if (FailedSetupMeshCache.Epoch() != CatalogEpoch)
	{
		ResetFailedSetupMeshRepresentations(CatalogEpoch);
	}
	FMattekarRenditionAssetResolution Resolution;
	uint32 CatalogSetupId = SetupId;
	return ResolveCatalogSetupMesh(SetupId, {},
			static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered), Resolution, CatalogSetupId) &&
		Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Remastered;
}

bool UAcSetupMeshResolver::BuildSetupMeshPlan(
	uint32 SetupId,
	TOptional<uint32> PlacementVariant,
	uint8 RequestedRendition,
	int32 AttemptIndex,
	FSoftObjectPath& OutPath,
	FString& OutCandidateIdentity,
	uint64& OutCatalogEpoch,
	EAcSetupMeshPlanSource& OutSource,
	uint32* OutRuntimeSourceId,
	uint32* OutRuntimeVariant,
	FString* OutRuntimeRouteId,
	FMattekarRenditionAssetResolution* OutRepresentationResolution)
{
	OutPath.Reset();
	OutCandidateIdentity.Reset();
	OutCatalogEpoch = Owner->RenditionSubsystem
		? static_cast<uint64>(Owner->RenditionSubsystem->GetStatusSnapshotRef().CatalogEpoch) : 1;
	OutSource = EAcSetupMeshPlanSource::None;
	const bool bCooklessRuntime = AcUtil::UsesCooklessRuntimeContent();
	bool bRuntimeCorpusArtifactAvailable = false;
	bool bRuntimeResolverReturned = false;
	EMattekarRepresentationKind RuntimePlannedRepresentation =
		EMattekarRepresentationKind::CookedObject;
	EMattekarRepresentationFallbackReason RuntimePlanReason =
		EMattekarRepresentationFallbackReason::TerminalMissing;
	EMattekarRepresentationFallbackReason RuntimeFailureDetail =
		EMattekarRepresentationFallbackReason::TerminalMissing;
	if (OutRuntimeSourceId) { *OutRuntimeSourceId = 0; }
	if (OutRuntimeVariant) { *OutRuntimeVariant = 0; }
	if (OutRuntimeRouteId) { OutRuntimeRouteId->Reset(); }
	if (OutRepresentationResolution) { *OutRepresentationResolution = {}; }
	const FString SemanticKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupId, PlacementVariant);
	// The corpus holds a held item's wield poses, but not the further shapes Remastered gives a tree (#10550).
	const bool bCorpusLacksVariant = PlacementVariant.IsSet() && Owner->RuntimeContentCache &&
		Owner->bRuntimeContentReady &&
		!Owner->RuntimeContentCache->ContainsBoundStaticMesh(SetupId, PlacementVariant.GetValue());
	if (FailedSetupMeshCache.Epoch() != OutCatalogEpoch)
	{
		ResetFailedSetupMeshRepresentations(OutCatalogEpoch);
	}
	const bool bRetryCookedRepresentation =
		FailedSetupMeshCache.HasRuntimeRoute(SemanticKey);
	if ((AttemptIndex == 0 || bRetryCookedRepresentation) && Owner->RenditionSubsystem &&
		RequestedRendition <=
		static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered))
	{
		FMattekarRenditionAssetResolution Resolution;
		const TSet<FString>* FailedRuntimeRoutes =
			FailedSetupMeshCache.FindRuntimeRouteIds(SemanticKey);
		const EMattekarRepresentationFallbackReason RuntimeFailureReason =
			FailedSetupMeshCache.FindRuntimeReason(SemanticKey);
		const FName ParticipantId = StaticMeshRenditionParticipant.IsValid()
			? StaticMeshRenditionParticipant->GetParticipantId() : NAME_None;
		uint32 CatalogSetupId = SetupId;
		if (ResolveCatalogSetupMesh(SetupId, PlacementVariant, RequestedRendition, Resolution, CatalogSetupId))
		{
			if (OutRepresentationResolution) { *OutRepresentationResolution = Resolution; }
			OutPath = FSoftObjectPath(Resolution.ObjectPath);
			OutCatalogEpoch = Resolution.CatalogEpoch;
			if (Resolution.PlannedRepresentation ==
					EMattekarRepresentationKind::RuntimeArchive &&
				!Resolution.RepresentationRouteId.IsEmpty())
			{
				OutSource = EAcSetupMeshPlanSource::RuntimeArchive;
				OutCandidateIdentity = Resolution.ProviderCandidateId +
					TEXT("|runtime:") + Resolution.RepresentationRouteId;
				if (OutRuntimeSourceId) { *OutRuntimeSourceId = CatalogSetupId; }
				if (OutRuntimeVariant) { *OutRuntimeVariant = PlacementVariant.Get(0); }
				if (OutRuntimeRouteId) { *OutRuntimeRouteId = Resolution.RepresentationRouteId; }
				return Owner->RuntimeContentCache != nullptr && Owner->bRuntimeContentReady;
			}
			// Cookless has no DAT-derived cooked Classic package. An exact catalog row may still
			// describe the legacy imported object while the catalog migration is in progress; do
			// not let that row mask the self-contained runtime corpus route below.
			if (AcAssetLibraryPrivate::AllowsCookedWorldArtCatalogCandidate(
					bCooklessRuntime, Resolution.EffectiveRendition))
			{
				if (!AcShoWallScrolls::PaintingSurface(SetupId) ||
					(Owner->RuntimeContentCache && AcShoWallScrolls::FindPainting(SetupId, *Owner->RuntimeContentCache)))
				{
					OutCandidateIdentity = Resolution.ProviderCandidateId;
					OutSource = EAcSetupMeshPlanSource::CatalogCandidate;
					return OutPath.IsValid();
				}
				// Initial loads and rendition transitions both retain the native object
				// when its original painting cannot be supplied; never admit a blank mount.
				RecordFailedSetupMeshCatalogCandidate(SemanticKey, Resolution.ProviderCandidateId, OutCatalogEpoch);
			}
			OutPath.Reset();
		}

		// Zero-cook world-art A1: the Local catalog names only the representative Setup, but the
		// broadened bound-mesh corpus carries every renderable Setup. For a Setup the catalog does not
		// name (the broad world), resolve the runtime static mesh through the self-contained corpus
		// route -- no per-Setup catalog record, mirroring the skeletal/wave ADR 0033 routes. The shared
		// planner still applies the capability/renderer/typed-fallback policy; a Setup absent from the
		// corpus (or a runtime retreat) leaves this unresolved and the plan is refused below.
		FMattekarExactArchiveArtifactV1 CorpusArtifact;
		// The runtime corpus carries the canonical mesh and, for a wielded item, a per-placement wield
		// variant (issue #1515). ResolveMirroredMesh already normalized a placement the corpus does not
		// carry back to canonical, but a streamed tree's variant names a shape only its Remastered model
		// has. The self-contained corpus route serves the variants that exist (the imported cooked
		// variant is retired for every cookless session -- ADR 0033).
		const bool bAllowRuntimeCorpusRoute =
			!PlacementVariant.IsSet() || (bCooklessRuntime && !bCorpusLacksVariant);
		if (Owner->RuntimeContentCache && Owner->bRuntimeContentReady && bAllowRuntimeCorpusRoute &&
			AcAssetLibraryPrivate::BuildSetupMeshCorpusArtifact(CorpusArtifact))
		{
			bRuntimeCorpusArtifactAvailable = true;
			FMattekarRenditionAssetResolution RuntimeResolution;
			bRuntimeResolverReturned = Owner->RenditionSubsystem->ResolveRuntimeSetupMesh(
					SetupId, PlacementVariant, CorpusArtifact, ParticipantId, RuntimeResolution,
					FailedRuntimeRoutes,
					RuntimeFailureReason == EMattekarRepresentationFallbackReason::Selected
						? EMattekarRepresentationFallbackReason::TransactionUnavailable
						: RuntimeFailureReason);
			RuntimePlannedRepresentation = RuntimeResolution.PlannedRepresentation;
			RuntimePlanReason = RuntimeResolution.RepresentationReason;
			RuntimeFailureDetail = RuntimeResolution.RuntimeFailureReason;
			if (bRuntimeResolverReturned &&
				RuntimeResolution.PlannedRepresentation ==
					EMattekarRepresentationKind::RuntimeArchive &&
				!RuntimeResolution.RepresentationRouteId.IsEmpty())
			{
				if (OutRepresentationResolution) { *OutRepresentationResolution = RuntimeResolution; }
				OutSource = EAcSetupMeshPlanSource::RuntimeArchive;
				OutCandidateIdentity = RuntimeResolution.ProviderCandidateId +
					TEXT("|runtime:") + RuntimeResolution.RepresentationRouteId;
				if (OutRuntimeSourceId) { *OutRuntimeSourceId = SetupId; }
				if (OutRuntimeVariant) { *OutRuntimeVariant = PlacementVariant.Get(0); }
				if (OutRuntimeRouteId) { *OutRuntimeRouteId = RuntimeResolution.RepresentationRouteId; }
				return Owner->RuntimeContentCache != nullptr && Owner->bRuntimeContentReady;
			}
		}
	}
	// A shape that only Remastered has is no missing art below it: the streamer places the canonical
	// mesh there (GetStreamedSetupMeshVariantCount).
	if (bCorpusLacksVariant &&
		RequestedRendition < static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered))
	{
		return false;
	}
	// No authored catalog candidate and no runtime corpus route: the plan is refused. DAT-derived
	// Classic world art is runtime-only for every session kind, so there is no imported Classic
	// mesh to fall back to; the caller keeps its placeholder. A runtime source the planner reported
	// as unsupported is expected (RendererUnsupported and friends), so it is not warned about -- but
	// it is still the reason an object shows the placeholder cube (or nothing, for a Setup the corpus
	// marks empty by design), so name the key once at Log.
	if (AcAssetLibraryPrivate::HasRuntimeSourceUnsupportedReason(
			RuntimePlanReason, RuntimeFailureDetail))
	{
		if (!ReportedUnsupportedWorldArtKeys.Contains(SemanticKey))
		{
			ReportedUnsupportedWorldArtKeys.Add(SemanticKey);
			constexpr int32 UnsupportedDetailLimit = 16;
			if (ReportedUnsupportedWorldArtKeys.Num() <= UnsupportedDetailLimit)
			{
				UE_LOG(LogAcAssets, Log,
					TEXT("COOKLESS_CLASSIC_WORLD_ART_UNSUPPORTED key=%s reason=%u runtime_reason=%u (%s)"),
					*SemanticKey, static_cast<uint8>(RuntimePlanReason),
					static_cast<uint8>(RuntimeFailureDetail),
					IsSetupMeshEmptyByDesign(SetupId, PlacementVariant)
						? TEXT("empty by design") : TEXT("placeholder"));
			}
		}
		return false;
	}
	if (!ReportedMissingWorldArtKeys.Contains(SemanticKey))
	{
		ReportedMissingWorldArtKeys.Add(SemanticKey);
		constexpr int32 DetailLimit = 16;
		if (ReportedMissingWorldArtKeys.Num() <= DetailLimit)
		{
			UE_LOG(LogAcAssets, Warning,
				TEXT("COOKLESS_CLASSIC_WORLD_ART_MISSING key=%s runtime_ready=%d corpus=%d resolver=%d planned=%u reason=%u runtime_reason=%u requested=%u"),
				*SemanticKey, Owner->bRuntimeContentReady ? 1 : 0,
				bRuntimeCorpusArtifactAvailable ? 1 : 0, bRuntimeResolverReturned ? 1 : 0,
				static_cast<uint8>(RuntimePlannedRepresentation),
				static_cast<uint8>(RuntimePlanReason),
				static_cast<uint8>(RuntimeFailureDetail), RequestedRendition);
		}
	}
	return false;
}

void UAcSetupMeshResolver::ResetFailedSetupMeshRepresentations(uint64 CatalogEpoch)
{
	FailedSetupMeshCache.ResetForEpoch(CatalogEpoch);
}

uint64 UAcSetupMeshResolver::CountFailedSetupMeshRepresentations() const
{
	return FailedSetupMeshCache.Count();
}

bool UAcSetupMeshResolver::EvictFailedSetupMeshRepresentation(const FString& ProtectedKey)
{
	return FailedSetupMeshCache.EvictOne(ProtectedKey);
}

void UAcSetupMeshResolver::RecordFailedSetupMeshCatalogCandidate(
	const FString& SemanticKey,
	const FString& CandidateIdentity,
	uint64 CatalogEpoch)
{
	FailedSetupMeshCache.RecordCatalogCandidate(SemanticKey, CandidateIdentity, CatalogEpoch);
}

void UAcSetupMeshResolver::RecordFailedSetupMeshRuntimeRoute(
	const FString& SemanticKey,
	const FString& RouteId,
	EMattekarRepresentationFallbackReason Reason,
	uint64 CatalogEpoch)
{
	FailedSetupMeshCache.RecordRuntimeRoute(SemanticKey, RouteId, Reason, CatalogEpoch);
}

void UAcSetupMeshResolver::ReleaseRuntimeSetupMeshPin(const FString& SemanticKey)
{
	uint64 Pinned = 0;
	if (RuntimeSetupMeshPins.RemoveAndCopyValue(SemanticKey, Pinned) &&
		Owner->RuntimeContentCache)
	{
		Owner->RuntimeContentCache->ReleaseBoundStaticMesh(
			static_cast<uint32>(Pinned >> 32), static_cast<uint32>(Pinned));
	}
}

UStaticMesh* UAcSetupMeshResolver::ResolveMirroredSetupMesh(
	uint32 SetupId,
	TOptional<uint32> PlacementVariant,
	bool* bOutPending,
	FString* OutCandidateIdentity,
	FMattekarRenditionAssetResolution* OutRepresentationResolution)
{
	if (bOutPending) { *bOutPending = false; }
	if (OutCandidateIdentity) { OutCandidateIdentity->Reset(); }
	const FString SemanticKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupId, PlacementVariant);
	FSoftObjectPath PlannedPath;
	FString PlannedIdentity;
	uint64 PlannedEpoch = 0;
	EAcSetupMeshPlanSource PlannedSource = EAcSetupMeshPlanSource::None;
	uint32 PlannedRuntimeSourceId = 0;
	uint32 PlannedRuntimeVariant = 0;
	FString PlannedRuntimeRouteId;
	if (!BuildSetupMeshPlan(
			SetupId, PlacementVariant, Owner->GetEffectiveWorldArtRendition(), 0,
			PlannedPath, PlannedIdentity, PlannedEpoch, PlannedSource,
			&PlannedRuntimeSourceId, &PlannedRuntimeVariant, &PlannedRuntimeRouteId,
			OutRepresentationResolution))
	{
		return nullptr;
	}

	UStaticMesh* ExistingMesh = nullptr;
	const TObjectPtr<UStaticMesh>* Existing = MirroredSetupMeshCache.Find(SemanticKey);
	const bool bHadExistingEntry = Existing != nullptr;
	if (Existing)
	{
		ExistingMesh = *Existing;
		const FString ExistingIdentity =
			MirroredSetupMeshCandidateIdentities.FindRef(SemanticKey);
		const uint64 ExistingEpoch =
			MirroredSetupMeshCatalogEpochs.FindRef(SemanticKey);
		if (AcAssetLibraryPrivate::IsCurrentSetupMeshPlan(
				ExistingIdentity, ExistingEpoch, PlannedIdentity, PlannedEpoch))
		{
			if (OutCandidateIdentity) { *OutCandidateIdentity = ExistingIdentity; }
			return ExistingMesh;
		}
		if (OutCandidateIdentity) { *OutCandidateIdentity = ExistingIdentity; }
	}

	if (FAcRenditionStaticMeshPendingLoad* Pending =
			MirroredSetupMeshPending.Find(SemanticKey))
	{
		if (!AcAssetLibraryPrivate::IsCurrentSetupMeshPlan(
				Pending->CandidateIdentity, Pending->CatalogEpoch,
				PlannedIdentity, PlannedEpoch))
		{
			MirroredSetupMeshPending.Remove(SemanticKey);
		}
		else if (Pending->Source == EAcSetupMeshPlanSource::RuntimeArchive ||
			!Pending->Handle.IsValid() || Pending->Handle->HasLoadCompleted())
		{
			const bool bTransitionActive =
				Owner->RenditionSubsystem && Owner->RenditionSubsystem->IsTransitionActive();
			if (bTransitionActive)
			{
				if (bOutPending) { *bOutPending = true; }
				return ExistingMesh;
			}
			UStaticMesh* RuntimeLoaded = nullptr;
			EAcRuntimeContentRequestFailure RuntimeFailure =
				EAcRuntimeContentRequestFailure::None;
			FString RuntimeError;
			if (Pending->Source == EAcSetupMeshPlanSource::RuntimeArchive)
			{
				RuntimeLoaded = Owner->RuntimeContentCache
					? Owner->RuntimeContentCache->FindBoundStaticMesh(
						Pending->RuntimeSourceId, Pending->RuntimeVariant) : nullptr;
				if (!RuntimeLoaded && (!Owner->RuntimeContentCache ||
					Owner->RuntimeContentCache->AwaitBoundStaticMesh(
						Pending->RuntimeSourceId, Pending->RuntimeVariant, RuntimeFailure, RuntimeError)))
				{
					if (bOutPending) { *bOutPending = true; }
					return ExistingMesh;
				}
			}
			FAcRenditionStaticMeshPendingLoad Completed = MoveTemp(*Pending);
			MirroredSetupMeshPending.Remove(SemanticKey);
			if (Completed.Source == EAcSetupMeshPlanSource::RuntimeArchive && !RuntimeLoaded)
			{
				const EMattekarRepresentationFallbackReason FailureReason =
					AcAssetLibraryPrivate::RuntimeContentFallbackReason(RuntimeFailure,
						EMattekarRepresentationFallbackReason::RuntimeConstructionFailure);
				RecordFailedSetupMeshRuntimeRoute(
					SemanticKey, Completed.RuntimeRouteId,
					FailureReason,
					Completed.CatalogEpoch);
				if (FailureReason != EMattekarRepresentationFallbackReason::RuntimeSourceUnsupported)
				{
					UE_LOG(LogAcAssets, Warning,
						TEXT("ADR0033 runtime Setup %s fell back to cooked: %s"),
						*SemanticKey, *RuntimeError);
				}
				return ResolveMirroredSetupMesh(
					SetupId, PlacementVariant, bOutPending, OutCandidateIdentity,
					OutRepresentationResolution);
			}
			UStaticMesh* Loaded = Completed.Source == EAcSetupMeshPlanSource::RuntimeArchive
				? RuntimeLoaded
				: (Completed.Handle.IsValid()
					? Cast<UStaticMesh>(Completed.Handle->GetLoadedAsset()) : nullptr);
			if (!Loaded && AcAssetLibraryPrivate::ShouldRetrySetupMesh(
					false, 0, Completed.Source))
			{
				if (Completed.Source == EAcSetupMeshPlanSource::CatalogCandidate)
				{
					RecordFailedSetupMeshCatalogCandidate(
						SemanticKey, Completed.CandidateIdentity, Completed.CatalogEpoch);
				}
				return ResolveMirroredSetupMesh(
					SetupId, PlacementVariant, bOutPending, OutCandidateIdentity,
					OutRepresentationResolution);
			}
			const FMattekarRenditionCacheUsage Usage = GetSetupMeshCacheUsageExcluding(SemanticKey);
			FMattekarRenditionCacheUsage Addition;
			Addition.Entries = 1;
			Addition.StrongReferenceBytes =
				FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Loaded);
			const EMattekarRenditionCachePressure Pressure =
				FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition);
			if (Pressure != EMattekarRenditionCachePressure::None)
			{
				UE_LOG(LogAcAssets, Warning,
					TEXT("Setup meshes: rejected %s under rendition cache pressure %u"),
					*SemanticKey, static_cast<uint8>(Pressure));
				if (Completed.Source == EAcSetupMeshPlanSource::CatalogCandidate)
				{
					RecordFailedSetupMeshCatalogCandidate(
						SemanticKey, Completed.CandidateIdentity, Completed.CatalogEpoch);
					return ResolveMirroredSetupMesh(
						SetupId, PlacementVariant, bOutPending, OutCandidateIdentity,
						OutRepresentationResolution);
				}
				return ExistingMesh;
			}
			if (Completed.Source == EAcSetupMeshPlanSource::RuntimeArchive)
			{
				UStaticMesh* AcquiredMesh = Owner->RuntimeContentCache
					? Owner->RuntimeContentCache->AcquireBoundStaticMesh(
						Completed.RuntimeSourceId, Completed.RuntimeVariant) : nullptr;
				if (!Owner->RuntimeContentCache || AcquiredMesh != Loaded)
				{
					if (AcquiredMesh && Owner->RuntimeContentCache)
					{
						Owner->RuntimeContentCache->ReleaseBoundStaticMesh(
							Completed.RuntimeSourceId, Completed.RuntimeVariant);
					}
					RecordFailedSetupMeshRuntimeRoute(
						SemanticKey, Completed.RuntimeRouteId,
						EMattekarRepresentationFallbackReason::RuntimeBudgetPressure,
						Completed.CatalogEpoch);
					return ResolveMirroredSetupMesh(
						SetupId, PlacementVariant, bOutPending, OutCandidateIdentity,
						OutRepresentationResolution);
				}
			}
			ReleaseRuntimeSetupMeshPin(SemanticKey);
			if (Completed.Source == EAcSetupMeshPlanSource::RuntimeArchive)
			{
				RuntimeSetupMeshPins.Add(SemanticKey,
					(static_cast<uint64>(Completed.RuntimeSourceId) << 32) | Completed.RuntimeVariant);
			}
			MirroredSetupMeshCache.Add(SemanticKey, Loaded);
			MirroredSetupMeshChargeBytes.Add(SemanticKey, Addition.StrongReferenceBytes);
			MirroredSetupMeshCandidateIdentities.Add(
				SemanticKey, Completed.CandidateIdentity);
			MirroredSetupMeshCatalogEpochs.Add(SemanticKey, Completed.CatalogEpoch);
			if (bHadExistingEntry)
			{
				++SetupMeshGeneration;
			}
			if (OutCandidateIdentity)
			{
				*OutCandidateIdentity = Completed.CandidateIdentity;
			}
			return Loaded;
		}
		else
		{
			if (bOutPending) { *bOutPending = true; }
			return ExistingMesh;
		}
	}

	FAcRenditionStaticMeshPendingLoad Pending;
	Pending.CandidateIdentity = PlannedIdentity;
	Pending.CatalogEpoch = PlannedEpoch;
	Pending.Source = PlannedSource;
	Pending.RuntimeSourceId = PlannedRuntimeSourceId;
	Pending.RuntimeVariant = PlannedRuntimeVariant;
	Pending.RuntimeRouteId = PlannedRuntimeRouteId;
	FMattekarRenditionCacheUsage SetupUsage;
	SetupUsage.PendingLoads = MirroredSetupMeshPending.Num();
	FMattekarRenditionCacheUsage SetupAddition;
	SetupAddition.PendingLoads = 1;
	if (FMattekarRenditionCachePolicy::CheckAdmission(SetupUsage, SetupAddition) !=
		EMattekarRenditionCachePressure::None)
	{
		UE_LOG(LogAcAssets, Warning,
			TEXT("Setup mesh rendition pending-load budget reached; %s deferred"), *SemanticKey);
		return ExistingMesh;
	}
	if (Pending.Source == EAcSetupMeshPlanSource::RuntimeArchive)
	{
		if (!Owner->RuntimeContentCache ||
			!Owner->RuntimeContentCache->RequestBoundStaticMesh(
				Pending.RuntimeSourceId, Pending.RuntimeVariant))
		{
			EAcRuntimeContentRequestFailure Failure =
				EAcRuntimeContentRequestFailure::Construction;
			FString Error;
			if (Owner->RuntimeContentCache)
			{
				Owner->RuntimeContentCache->GetRequestFailure(
					Pending.RuntimeSourceId, Pending.RuntimeVariant, Failure, Error);
			}
			RecordFailedSetupMeshRuntimeRoute(
				SemanticKey, Pending.RuntimeRouteId,
				AcAssetLibraryPrivate::RuntimeContentFallbackReason(Failure,
					EMattekarRepresentationFallbackReason::RuntimeArchiveUnavailable),
				Pending.CatalogEpoch);
			return ResolveMirroredSetupMesh(
				SetupId, PlacementVariant, bOutPending, OutCandidateIdentity,
				OutRepresentationResolution);
		}
		MirroredSetupMeshPending.Add(SemanticKey, MoveTemp(Pending));
		if (bOutPending) { *bOutPending = true; }
		return ExistingMesh;
	}
	// Only a catalog candidate reaches the cooked async load (the runtime route returned above and a
	// refused plan never gets here), so a request the streamer will not even start is a failed
	// candidate: record it and re-plan against the next one.
	Pending.Handle = StreamableManager.RequestAsyncLoad(PlannedPath);
	if (!Pending.Handle.IsValid())
	{
		RecordFailedSetupMeshCatalogCandidate(
			SemanticKey, Pending.CandidateIdentity, Pending.CatalogEpoch);
		return ResolveMirroredSetupMesh(
			SetupId, PlacementVariant, bOutPending, OutCandidateIdentity,
			OutRepresentationResolution);
	}
	MirroredSetupMeshPending.Add(SemanticKey, MoveTemp(Pending));
	if (bOutPending) { *bOutPending = true; }
	return ExistingMesh;
}

TOptional<uint32> UAcSetupMeshResolver::EffectivePlacementVariant(
	uint32 SetupId, TOptional<uint32> PlacementVariant) const
{
	// A wielded/held object's live placement_id selects a per-placement wield-posed mesh variant baked
	// into the runtime corpus (issue #1515). A placement the corpus does not carry (a non-wield setup,
	// or a wield pose identical to canonical) normalizes back to the canonical Variant-0 mesh, so the
	// request never misses on an absent variant and the mirror does not flash a placeholder.
	if (PlacementVariant.IsSet() && Owner && Owner->RuntimeContentCache &&
		Owner->RuntimeContentCache->ContainsBoundStaticMesh(SetupId, PlacementVariant.GetValue()))
	{
		return PlacementVariant;
	}
	return TOptional<uint32>();
}

bool UAcSetupMeshResolver::IsSetupMeshEmptyByDesign(
	uint32 SetupId, TOptional<uint32> PlacementVariant) const
{
	return Owner && Owner->RuntimeContentCache &&
		Owner->RuntimeContentCache->IsStaticMeshEmptyByDesign(
			SetupId, EffectivePlacementVariant(SetupId, PlacementVariant).Get(0));
}

UStaticMesh* UAcSetupMeshResolver::ResolveMirroredMesh(
	uint32 SetupId,
	TOptional<uint32> PlacementVariant,
	bool* bOutPending,
	FString* OutCandidateIdentity)
{
	if (bOutPending) { *bOutPending = false; }
	const TOptional<uint32> EffectiveVariant = EffectivePlacementVariant(SetupId, PlacementVariant);
	TouchedMirroredSetupMeshResidentKeys.Add(
		AcAssetLibraryPrivate::SetupMeshResidentKey(SetupId, EffectiveVariant));
	return ResolveMirroredSetupMesh(
		SetupId, EffectiveVariant, bOutPending, OutCandidateIdentity);
}

UStaticMesh* UAcSetupMeshResolver::ResolveStreamedMesh(
	uint32 SetupId,
	bool* bOutPending,
	FString* OutCandidateIdentity,
	FMattekarRenditionAssetResolution* OutRepresentationResolution)
{
	return ResolveStreamedMesh(
		SetupId, {}, bOutPending, OutCandidateIdentity, OutRepresentationResolution);
}

UStaticMesh* UAcSetupMeshResolver::ResolveStreamedMesh(
	uint32 SetupId,
	TOptional<uint32> PlacementVariant,
	bool* bOutPending,
	FString* OutCandidateIdentity,
	FMattekarRenditionAssetResolution* OutRepresentationResolution)
{
	TouchedStreamedSetupMeshResidentKeys.Add(
		AcAssetLibraryPrivate::SetupMeshResidentKey(SetupId, PlacementVariant));
	return ResolveMirroredSetupMesh(
		SetupId, PlacementVariant, bOutPending, OutCandidateIdentity, OutRepresentationResolution);
}

uint32 UAcSetupMeshResolver::GetStreamedSetupMeshVariantCount(uint32 SetupId) const
{
	if ((AcFormalGarden::HasVariants(SetupId) || SetupId == AcFormalGarden::Tulip) &&
		!AcFormalGarden::IsTrialEnabled())
	{
		return 1u;
	}
	if (!Owner || !Owner->RenditionSubsystem || SetupId == 0)
	{
		return 1u;
	}
	const uint8 Requested = Owner->GetEffectiveWorldArtRendition();
	if (Requested != static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered))
	{
		return 1u;
	}
	const EMattekarRenditionChoiceV1 Choice = EMattekarRenditionChoiceV1::Remastered;
	const uint32 RetailSetupId = AcDarkDestinyScenery::FindRetailSetupForWorld(SetupId);
	if (RetailSetupId != 0)
	{
		const uint32 RetailCount =
			Owner->RenditionSubsystem->GetAcPortalSetupMeshVariantCount(RetailSetupId, Choice);
		if (RetailCount > 1u)
		{
			return RetailCount;
		}
	}
	return Owner->RenditionSubsystem->GetAcPortalSetupMeshVariantCount(SetupId, Choice);
}

void UAcSetupMeshResolver::BeginMirroredSetupMeshResidencyFrame()
{
	TouchedMirroredSetupMeshResidentKeys.Reset();
}

void UAcSetupMeshResolver::TouchMirroredSetupMeshResidency(
	uint32 SetupId, TOptional<uint32> PlacementVariant)
{
	// Keep the SAME key ResolveMirroredMesh caches under resident (issue #1515): a wielded item's mesh
	// lives under its effective wield-variant key, and a stable object does not re-resolve every tick, so
	// touching only the canonical key here would let residency pruning evict the variant while in use.
	TouchedMirroredSetupMeshResidentKeys.Add(AcAssetLibraryPrivate::SetupMeshResidentKey(
		SetupId, EffectivePlacementVariant(SetupId, PlacementVariant)));
}

namespace
{
	bool AreResidentKeySetsEqual(const TSet<uint64>& A, const TSet<uint64>& B)
	{
		if (A.Num() != B.Num()) { return false; }
		for (const uint64 Key : B)
		{
			if (!A.Contains(Key)) { return false; }
		}
		return true;
	}
}

void UAcSetupMeshResolver::EndMirroredSetupMeshResidencyFrame()
{
	// A stationary frame touches exactly last frame's keys; the copy and the reconcile's
	// combined-set rebuild are then pure per-frame waste.
	if (AreResidentKeySetsEqual(MirroredSetupMeshResidentKeys, TouchedMirroredSetupMeshResidentKeys))
	{
		return;
	}
	MirroredSetupMeshResidentKeys = TouchedMirroredSetupMeshResidentKeys;
	ReconcileSetupMeshResidency();
}

void UAcSetupMeshResolver::BeginStreamedSetupMeshResidencyFrame()
{
	TouchedStreamedSetupMeshResidentKeys.Reset();
}

void UAcSetupMeshResolver::TouchStreamedSetupMeshResidency(uint32 SetupId)
{
	TouchedStreamedSetupMeshResidentKeys.Add(AcAssetLibraryPrivate::SetupMeshResidentKey(SetupId, {}));
	const uint32 VariantCount = GetStreamedSetupMeshVariantCount(SetupId);
	for (uint32 Variant = 1u; Variant < VariantCount; ++Variant)
	{
		TouchedStreamedSetupMeshResidentKeys.Add(
			AcAssetLibraryPrivate::SetupMeshResidentKey(SetupId, TOptional<uint32>(Variant)));
	}
}

void UAcSetupMeshResolver::EndStreamedSetupMeshResidencyFrame(bool bRetainPrevious)
{
	if (bRetainPrevious)
	{
		// The streamer skipped its keep-alive pass because its window repeated: the previous keys
		// stand, plus anything a spawn-time resolve touched this frame (never fewer keys).
		bool bGrew = false;
		for (const uint64 Key : TouchedStreamedSetupMeshResidentKeys)
		{
			bool bAlreadyPresent = false;
			StreamedSetupMeshResidentKeys.Add(Key, &bAlreadyPresent);
			bGrew |= !bAlreadyPresent;
		}
		if (bGrew) { ReconcileSetupMeshResidency(); }
		return;
	}
	if (AreResidentKeySetsEqual(StreamedSetupMeshResidentKeys, TouchedStreamedSetupMeshResidentKeys))
	{
		return;
	}
	StreamedSetupMeshResidentKeys = TouchedStreamedSetupMeshResidentKeys;
	ReconcileSetupMeshResidency();
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcSetupMeshResolver::SetSetupMeshProofResidency(
	uint32 SetupId, bool bResident, TOptional<uint32> PlacementVariant)
{
	const uint64 ResidentKey = AcAssetLibraryPrivate::SetupMeshResidentKey(SetupId, PlacementVariant);
	if (bResident)
	{
		SetupMeshProofResidentKeys.Add(ResidentKey);
	}
	else
	{
		SetupMeshProofResidentKeys.Remove(ResidentKey);
	}
	ReconcileSetupMeshResidency();
}
#endif

FMattekarRenditionCacheUsage UAcSetupMeshResolver::GetSetupMeshCacheUsageExcluding(
	const FString& SemanticKey) const
{
	FMattekarRenditionCacheUsage Usage;
	Usage.Entries = MirroredSetupMeshCache.Num() -
		(MirroredSetupMeshCache.Contains(SemanticKey) ? 1 : 0);
	for (const TPair<FString, uint64>& Entry : MirroredSetupMeshChargeBytes)
	{
		if (Entry.Key != SemanticKey)
		{
			Usage.StrongReferenceBytes += Entry.Value;
		}
	}
	return Usage;
}

void UAcSetupMeshResolver::ReconcileSetupMeshResidency()
{
	TSet<uint64> Combined = MirroredSetupMeshResidentKeys;
	Combined.Append(StreamedSetupMeshResidentKeys);
#if WITH_DEV_AUTOMATION_TESTS
	Combined.Append(SetupMeshProofResidentKeys);
#endif
	bool bResidencyChanged = ActiveSetupMeshResidentKeys.Num() != Combined.Num();
	if (!bResidencyChanged)
	{
		for (uint64 ResidentKey : Combined)
		{
			if (!ActiveSetupMeshResidentKeys.Contains(ResidentKey))
			{
				bResidencyChanged = true;
				break;
			}
		}
	}
	if (!bResidencyChanged)
	{
		return;
	}
	ActiveSetupMeshResidentKeys = MoveTemp(Combined);
	auto IsInactive = [this](const FString& SemanticKey)
	{
		uint32 SetupDid = 0;
		TOptional<uint32> PlacementVariant;
		return !AcAssetLibraryPrivate::ParseSetupMeshSemanticKey(SemanticKey, SetupDid, PlacementVariant) ||
			!ActiveSetupMeshResidentKeys.Contains(
				AcAssetLibraryPrivate::SetupMeshResidentKey(SetupDid, PlacementVariant));
	};
	auto PruneMap = [&IsInactive](auto& Map)
	{
		for (auto Iterator = Map.CreateIterator(); Iterator; ++Iterator)
		{
			if (IsInactive(Iterator.Key()))
			{
				Iterator.RemoveCurrent();
			}
		}
	};
	TArray<FString> InactiveRuntimePins;
	for (const TPair<FString, uint64>& Pin : RuntimeSetupMeshPins)
	{
		if (IsInactive(Pin.Key)) { InactiveRuntimePins.Add(Pin.Key); }
	}
	for (const FString& SemanticKey : InactiveRuntimePins)
	{
		ReleaseRuntimeSetupMeshPin(SemanticKey);
	}
	PruneMap(MirroredSetupMeshCache);
	PruneMap(MirroredSetupMeshChargeBytes);
	PruneMap(MirroredSetupMeshCandidateIdentities);
	PruneMap(MirroredSetupMeshCatalogEpochs);
	PruneMap(MirroredSetupMeshPending);
	FailedSetupMeshCache.PruneWhere(IsInactive);
}

void UAcSetupMeshResolver::ClearMirroredSetupMeshResidency()
{
	MirroredSetupMeshResidentKeys.Reset();
	TouchedMirroredSetupMeshResidentKeys.Reset();
	ReconcileSetupMeshResidency();
}

void UAcSetupMeshResolver::ClearStreamedSetupMeshResidency()
{
	StreamedSetupMeshResidentKeys.Reset();
	TouchedStreamedSetupMeshResidentKeys.Reset();
	ReconcileSetupMeshResidency();
}

void UAcSetupMeshResolver::RegisterStaticMeshRenditionParticipant()
{
	if (!Owner->RenditionSubsystem || StaticMeshRenditionParticipant.IsValid())
	{
		return;
	}
	TSharedRef<FAcStaticMeshRenditionParticipant> Participant =
		MakeShared<FAcStaticMeshRenditionParticipant>(*Owner);
	FString Error;
	if (!Owner->RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcAssets, Error,
			TEXT("Asset library: Setup mesh rendition participant registration failed: %s"),
			*Error);
		return;
	}
	StaticMeshRenditionParticipant = Participant;
	// ADR 0027 P3-A: World Art (terrain ground) is a global elevated presentation. Signal demand so
	// the coordinator elevates the World Art family's effective rendition from its available mask
	// (mirrors Water's SetWaterPresentationDemand). World Art has no Off tier, so it is always
	// demanded; the available mask (a Restored World Art provider admitted) plus the request decide
	// Restored-vs-Classic. Without this the World Art family never leaves Classic.
	Owner->RenditionSubsystem->SetWorldArtPresentationDemand(true);
	// Request the saved rendition vector now so a saved non-Classic World Art actually commits (and
	// terrain swaps to the Restored array on that commit). The coordinator queues a replacement if a
	// startup transition from another domain is already active. Mirrors AcWaterDomain's startup
	// RequestTransition.
	const FMattekarRenditionSelection Selection =
		UMattekarPlayerSettings::Get()->GetRenditionSelection();
	FMattekarRenditionRequestVector Request;
	Request.Set(EMattekarRenditionFamily::WorldArt,
		static_cast<EMattekarRenditionChoiceV1>(Selection.WorldArt));
	Request.Set(EMattekarRenditionFamily::Characters,
		static_cast<EMattekarRenditionChoiceV1>(Selection.Characters));
	Request.Set(EMattekarRenditionFamily::Animation,
		static_cast<EMattekarRenditionChoiceV1>(Selection.Animation));
	Request.Set(EMattekarRenditionFamily::Effects,
		static_cast<EMattekarRenditionChoiceV1>(Selection.Effects));
	Request.Set(EMattekarRenditionFamily::InterfaceArt,
		static_cast<EMattekarRenditionChoiceV1>(Selection.InterfaceArt));
	Request.Set(EMattekarRenditionFamily::AudioSources,
		static_cast<EMattekarRenditionChoiceV1>(Selection.AudioSources));
	Request.Set(EMattekarRenditionFamily::Environment,
		static_cast<EMattekarRenditionChoiceV1>(Selection.Environment));
	Request.Set(EMattekarRenditionFamily::Water,
		static_cast<EMattekarRenditionChoiceV1>(Selection.Water));
	FString TransitionError;
	if (!Owner->RenditionSubsystem->RequestTransition(
			Request, EMattekarRenditionCause::Catalog, TransitionError))
	{
		UE_LOG(LogAcAssets, Warning,
			TEXT("Asset library: World Art startup rendition transition was not accepted: %s"),
			*TransitionError);
	}
}

void UAcSetupMeshResolver::UnregisterStaticMeshRenditionParticipant()
{
	if (!Owner->RenditionSubsystem || !StaticMeshRenditionParticipant.IsValid())
	{
		return;
	}
	FString Error;
	if (!Owner->RenditionSubsystem->UnregisterParticipant(
			StaticMeshRenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcAssets, Warning,
			TEXT("Asset library: Setup mesh rendition participant unregister failed: %s"),
			*Error);
	}
	StaticMeshRenditionParticipant.Reset();
}
