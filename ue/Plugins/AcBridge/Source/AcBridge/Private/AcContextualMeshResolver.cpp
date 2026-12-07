#include "AcContextualMeshResolver.h"

#include "AcAssetLibrary.h"
#include "AcAssetLibraryUtilities.h"
#include "AcAssetLibraryRenditionParticipants.h"
#include "AcRuntimeContentCacheDomain.h"

#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarRepresentationPlanning.h"

#include "AcBridgeLog.h"

void UAcContextualMeshResolver::Initialize(UAcAssetLibrary& InOwner)
{
	Owner = &InOwner;
	ContextualMeshCache.Reset();
	ContextualMeshCandidateIdentities.Reset();
	ContextualMeshCatalogEpochs.Reset();
	ContextualMeshHandles.Reset();
	ContextualMeshPending.Reset();
	FailedContextualMeshCandidateIdentities.Reset();
	ContextualMeshResidentKeys.Reset();
	TouchedContextualMeshResidentKeys.Reset();
	FailedContextualMeshCatalogEpoch = 0;
	ContextualMeshGeneration = 1;
	ObservedContextualMeshCatalogEpoch = Owner->RenditionSubsystem
		? Owner->RenditionSubsystem->GetStatusSnapshotRef().CatalogEpoch : 0;
}

void UAcContextualMeshResolver::Reset()
{
	ContextualMeshCache.Reset();
	ContextualMeshCandidateIdentities.Reset();
	ContextualMeshCatalogEpochs.Reset();
	ContextualMeshHandles.Reset();
	ContextualMeshPending.Reset();
	FailedContextualMeshCandidateIdentities.Reset();
	ContextualMeshResidentKeys.Reset();
	TouchedContextualMeshResidentKeys.Reset();
	FailedContextualMeshCatalogEpoch = 0;
	ObservedContextualMeshCatalogEpoch = 0;
	for (const TPair<uint64, uint32>& Pin : RuntimeEnvCellPins)
	{
		if (Owner && Owner->RuntimeEnvCellCache)
		{
			Owner->RuntimeEnvCellCache->ReleaseBoundStaticMesh(Pin.Value);
		}
	}
	RuntimeEnvCellPins.Reset();
	FailedEnvCellRuntimeShapes.Reset();
}

void UAcContextualMeshResolver::Tick(uint64 CatalogEpoch, uint64& ReleasedStaleLoads)
{
	// On the catalog-epoch change, bump the contextual generation and drop the contextual
	// failed-candidate set. A separate observed epoch (seeded identically to the setup-mesh resolver's
	// at Initialize) keeps this branch firing on exactly the ticks the pre-extraction single branch did.
	if (CatalogEpoch != ObservedContextualMeshCatalogEpoch)
	{
		ObservedContextualMeshCatalogEpoch = CatalogEpoch;
		FailedContextualMeshCatalogEpoch = CatalogEpoch;
		FailedContextualMeshCandidateIdentities.Reset();
		++ContextualMeshGeneration;
	}
	// Continues the caller's shared per-tick eviction budget (setup-mesh mirrored entries evicted
	// first); the caller logs the combined total.
	for (auto Iterator = ContextualMeshPending.CreateIterator(); Iterator &&
		ReleasedStaleLoads < FMattekarRenditionLimits::EvictionEntriesPerTick; ++Iterator)
	{
		if (Iterator.Value().CatalogEpoch != CatalogEpoch)
		{
			Iterator.RemoveCurrent();
			++ReleasedStaleLoads;
		}
	}
}

bool UAcContextualMeshResolver::BuildContextualMeshPlan(
	uint8 KindValue,
	uint32 Source,
	uint8 RequestedRendition,
	int32 AttemptIndex,
	FSoftObjectPath& OutPrimaryPath,
	TArray<FSoftObjectPath>& OutBundlePaths,
	TArray<FString>& OutBundleExpectedClasses,
	TArray<bool>& OutBundleRequired,
	FString& OutCandidateIdentity,
	uint64& OutCatalogEpoch,
	bool& bOutCatalogCandidate)
{
	OutPrimaryPath.Reset();
	OutBundlePaths.Reset();
	OutBundleExpectedClasses.Reset();
	OutBundleRequired.Reset();
	OutCandidateIdentity.Reset();
	OutCatalogEpoch = Owner->RenditionSubsystem
		? static_cast<uint64>(Owner->RenditionSubsystem->GetStatusSnapshotRef().CatalogEpoch) : 1;
	bOutCatalogCandidate = false;
	const EMattekarRenditionContextualMeshKind Kind =
		static_cast<EMattekarRenditionContextualMeshKind>(KindValue);
	const uint64 ResidentKey = AcAssetLibraryPrivate::ContextualMeshResidentKey(Kind, Source);
	if (FailedContextualMeshCatalogEpoch != OutCatalogEpoch)
	{
		FailedContextualMeshCatalogEpoch = OutCatalogEpoch;
		FailedContextualMeshCandidateIdentities.Reset();
	}
	if (AttemptIndex == 0 && Owner->RenditionSubsystem && RequestedRendition <=
		static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered))
	{
		FMattekarRenditionAssetResolution Resolution;
		const TSet<FString>* Failed = FailedContextualMeshCandidateIdentities.Find(ResidentKey);
		if (Owner->RenditionSubsystem->ResolveContextualMesh(
				Kind, Source, static_cast<EMattekarRenditionChoiceV1>(RequestedRendition),
				Resolution, Failed))
		{
			OutPrimaryPath = FSoftObjectPath(Resolution.ObjectPath);
			for (const FMattekarRenditionProviderObject& Object : Resolution.BundleObjects)
			{
				for (const FString& ObjectPath : Object.ObjectPaths)
				{
					const FSoftObjectPath Path(ObjectPath);
					if (!Path.IsValid()) { return false; }
					const int32 Existing = OutBundlePaths.IndexOfByKey(Path);
					if (Existing == INDEX_NONE)
					{
						OutBundlePaths.Add(Path);
						OutBundleExpectedClasses.Add(Object.ExpectedClass);
						OutBundleRequired.Add(Object.bRequired);
					}
					else
					{
						if (OutBundleExpectedClasses[Existing] != Object.ExpectedClass) { return false; }
						OutBundleRequired[Existing] =
							OutBundleRequired[Existing] || Object.bRequired;
					}
				}
			}
			if (!OutPrimaryPath.IsValid()) { return false; }
			const int32 PrimaryIndex = OutBundlePaths.IndexOfByKey(OutPrimaryPath);
			if (PrimaryIndex == INDEX_NONE)
			{
				OutBundlePaths.Insert(OutPrimaryPath, 0);
				OutBundleExpectedClasses.Insert(TEXT("/Script/Engine.StaticMesh"), 0);
				OutBundleRequired.Insert(true, 0);
			}
			else
			{
				OutBundleRequired[PrimaryIndex] = true;
			}
			OutCandidateIdentity = Resolution.ProviderCandidateId;
			OutCatalogEpoch = Resolution.CatalogEpoch;
			bOutCatalogCandidate = true;
			return true;
		}
	}

	// No catalog candidate: the plan is refused. There is no imported Classic landblock or EnvCell
	// mesh to fall back to (DAT-derived Classic world art is runtime-only for every session kind);
	// EnvCell shapes take the runtime shape cache in ResolveContextualStaticMesh before reaching here.
	return false;
}

void UAcContextualMeshResolver::RecordFailedContextualMeshCandidate(
	uint64 ResidentKey,
	const FString& CandidateIdentity,
	uint64 CatalogEpoch)
{
	if (FailedContextualMeshCatalogEpoch != CatalogEpoch)
	{
		FailedContextualMeshCatalogEpoch = CatalogEpoch;
		FailedContextualMeshCandidateIdentities.Reset();
	}
	FMattekarRenditionCacheUsage Usage;
	Usage.NegativeEntries = AcAssetLibraryPrivate::CountFailedCandidateIdentities(
		FailedContextualMeshCandidateIdentities);
	FMattekarRenditionCacheUsage Addition;
	const TSet<FString>* Existing = FailedContextualMeshCandidateIdentities.Find(ResidentKey);
	Addition.NegativeEntries = Existing && Existing->Contains(CandidateIdentity) ? 0 : 1;
	if (FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition) ==
		EMattekarRenditionCachePressure::NegativeEntryLimit)
	{
		AcAssetLibraryPrivate::EvictFailedCandidateIdentity(FailedContextualMeshCandidateIdentities, ResidentKey);
		UE_LOG(LogAcAssets, Display,
			TEXT("Contextual meshes: evicted one negative rendition entry under cache pressure"));
	}
	FailedContextualMeshCandidateIdentities.FindOrAdd(ResidentKey).Add(CandidateIdentity);
}

UStaticMesh* UAcContextualMeshResolver::ResolveContextualStaticMesh(
	uint8 KindValue,
	uint32 Source,
	bool* bOutPending)
{
	if (bOutPending) { *bOutPending = false; }
	const EMattekarRenditionContextualMeshKind Kind =
		static_cast<EMattekarRenditionContextualMeshKind>(KindValue);
	const uint64 ResidentKey = AcAssetLibraryPrivate::ContextualMeshResidentKey(Kind, Source);
	TouchedContextualMeshResidentKeys.Add(ResidentKey);
	// ADR 0033 P3 envcells: prefer the runtime shape cache for EnvCell shapes. Like the ADR 0003
	// landblock contextual path this is a direct runtime resolve, not a representation-policy route:
	// the shape mesh is built from the ACSM corpus keyed by shapeKey, with a per-shape cooked
	// fallback on typed construction/budget failure (sticky for the session).
	if (Kind == EMattekarRenditionContextualMeshKind::EnvCellShape && Owner->bEnvCellRuntimeReady &&
		Owner->RuntimeEnvCellCache != nullptr && !FailedEnvCellRuntimeShapes.Contains(Source))
	{
		if (const uint32* PinnedShape = RuntimeEnvCellPins.Find(ResidentKey))
		{
			if (UStaticMesh* Resident = Owner->RuntimeEnvCellCache->FindBoundStaticMesh(*PinnedShape))
			{
				return Resident;
			}
			// The pinned entry was evicted or the archive reconfigured; drop the stale pin record.
			RuntimeEnvCellPins.Remove(ResidentKey);
		}
		if (UStaticMesh* Runtime = Owner->RuntimeEnvCellCache->FindBoundStaticMesh(Source))
		{
			UStaticMesh* Acquired = Owner->RuntimeEnvCellCache->AcquireBoundStaticMesh(Source);
			if (Acquired == Runtime)
			{
				RuntimeEnvCellPins.Add(ResidentKey, Source);
				return Runtime;
			}
			if (Acquired != nullptr) { Owner->RuntimeEnvCellCache->ReleaseBoundStaticMesh(Source); }
			FailedEnvCellRuntimeShapes.Add(Source);
		}
		else
		{
			EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
			FString RuntimeError;
			if (Owner->RuntimeEnvCellCache->GetRequestFailure(Source, 0, Failure, RuntimeError))
			{
				FailedEnvCellRuntimeShapes.Add(Source);
				if (Failure == EAcRuntimeContentRequestFailure::Unsupported)
				{
					UE_LOG(LogAcAssets, Display,
						TEXT("ADR0033 envcell shape 0x%08X is explicitly unsupported: %s"),
						Source, *RuntimeError);
				}
				else
				{
					UE_LOG(LogAcAssets, Warning,
						TEXT("ADR0033 envcell shape 0x%08X fell back to cooked: %s"),
						Source, *RuntimeError);
				}
			}
			else if (Owner->RuntimeEnvCellCache->RequestBoundStaticMesh(Source))
			{
				if (bOutPending) { *bOutPending = true; }
				return nullptr;  // worker build in flight; retried on the next residency tick
			}
			else
			{
				Owner->RuntimeEnvCellCache->GetRequestFailure(Source, 0, Failure, RuntimeError);
				FailedEnvCellRuntimeShapes.Add(Source);
			}
		}
		// Fell through on a typed failure or pin race: present the cooked shape below.
	}
	FSoftObjectPath PrimaryPath;
	TArray<FSoftObjectPath> BundlePaths;
	TArray<FString> BundleExpectedClasses;
	TArray<bool> BundleRequired;
	FString PlannedIdentity;
	uint64 PlannedEpoch = 0;
	bool bCatalogCandidate = false;
	if (!BuildContextualMeshPlan(
			KindValue, Source, Owner->GetEffectiveWorldArtRendition(), 0,
			PrimaryPath, BundlePaths, BundleExpectedClasses, BundleRequired, PlannedIdentity,
			PlannedEpoch, bCatalogCandidate))
	{
		return nullptr;
	}

	UStaticMesh* ExistingMesh = ContextualMeshCache.FindRef(ResidentKey);
	const bool bHadExisting = ContextualMeshCache.Contains(ResidentKey);
	const FString ExistingIdentity = ContextualMeshCandidateIdentities.FindRef(ResidentKey);
	const uint64 ExistingEpoch = ContextualMeshCatalogEpochs.FindRef(ResidentKey);
	if (bHadExisting && FMattekarRenditionCachePolicy::IsReusable(
			ExistingIdentity, ExistingEpoch, PlannedIdentity, PlannedEpoch))
	{
		return ExistingMesh;
	}
	if (FAcRenditionStaticMeshPendingLoad* Pending = ContextualMeshPending.Find(ResidentKey))
	{
		if (Pending->CandidateIdentity != PlannedIdentity || Pending->CatalogEpoch != PlannedEpoch)
		{
			ContextualMeshPending.Remove(ResidentKey);
		}
		else if (!Pending->Handle.IsValid() || Pending->Handle->HasLoadCompleted())
		{
			if (Owner->RenditionSubsystem && Owner->RenditionSubsystem->IsTransitionActive())
			{
				if (bOutPending) { *bOutPending = true; }
				return ExistingMesh;
			}
			FAcRenditionStaticMeshPendingLoad Completed = MoveTemp(*Pending);
			ContextualMeshPending.Remove(ResidentKey);
			UStaticMesh* Loaded = Cast<UStaticMesh>(Completed.PrimaryPath.ResolveObject());
			const bool bRequiredMissing = Loaded == nullptr || !AcAssetLibraryPrivate::IsContextualBundleComplete(
				Completed.BundlePaths, Completed.BundleExpectedClasses, Completed.BundleRequired);
			if (bRequiredMissing && Completed.bCatalogCandidate)
			{
				RecordFailedContextualMeshCandidate(
					ResidentKey, Completed.CandidateIdentity, Completed.CatalogEpoch);
				return ResolveContextualStaticMesh(KindValue, Source, bOutPending);
			}
			FMattekarRenditionCacheUsage Usage;
			Usage.Entries = ContextualMeshCache.Num() -
				(ContextualMeshCache.Contains(ResidentKey) ? 1 : 0);
			for (const TPair<uint64, TObjectPtr<UStaticMesh>>& Entry : ContextualMeshCache)
			{
				if (Entry.Key != ResidentKey)
				{
					Usage.StrongReferenceBytes +=
						FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Entry.Value);
				}
			}
			FMattekarRenditionCacheUsage Addition;
			Addition.Entries = 1;
			Addition.StrongReferenceBytes =
				FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Loaded);
			const EMattekarRenditionCachePressure Pressure =
				FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition);
			if (Pressure != EMattekarRenditionCachePressure::None)
			{
				UE_LOG(LogAcAssets, Warning,
					TEXT("Contextual meshes: rejected key %llu under rendition cache pressure %u"),
					ResidentKey, static_cast<uint8>(Pressure));
				if (Completed.bCatalogCandidate)
				{
					RecordFailedContextualMeshCandidate(
						ResidentKey, Completed.CandidateIdentity, Completed.CatalogEpoch);
					return ResolveContextualStaticMesh(KindValue, Source, bOutPending);
				}
				return ExistingMesh;
			}
			ContextualMeshCache.Add(ResidentKey, Loaded);
			ContextualMeshCandidateIdentities.Add(ResidentKey, Completed.CandidateIdentity);
			ContextualMeshCatalogEpochs.Add(ResidentKey, Completed.CatalogEpoch);
			ContextualMeshHandles.Add(ResidentKey, Completed.Handle);
			if (bHadExisting && (ExistingMesh != Loaded || ExistingIdentity != Completed.CandidateIdentity ||
				ExistingEpoch != Completed.CatalogEpoch))
			{
				++ContextualMeshGeneration;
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
	Pending.PrimaryPath = PrimaryPath;
	Pending.BundlePaths = MoveTemp(BundlePaths);
	Pending.BundleExpectedClasses = MoveTemp(BundleExpectedClasses);
	Pending.BundleRequired = MoveTemp(BundleRequired);
	Pending.bCatalogCandidate = bCatalogCandidate;
	FMattekarRenditionCacheUsage ContextUsage;
	ContextUsage.PendingLoads = ContextualMeshPending.Num();
	FMattekarRenditionCacheUsage ContextAddition;
	ContextAddition.PendingLoads = 1;
	if (FMattekarRenditionCachePolicy::CheckAdmission(ContextUsage, ContextAddition) !=
		EMattekarRenditionCachePressure::None)
	{
		UE_LOG(LogAcAssets, Warning,
			TEXT("Contextual mesh rendition pending-load budget reached; key %llu deferred"),
			ResidentKey);
		return ExistingMesh;
	}
	// Every plan that gets here is a catalog candidate (there is no imported Classic fallback), so a
	// bundle request the streamer will not even start is a failed candidate: record it and re-plan.
	Pending.Handle = StreamableManager.RequestAsyncLoad(Pending.BundlePaths);
	if (!Pending.Handle.IsValid())
	{
		RecordFailedContextualMeshCandidate(ResidentKey, PlannedIdentity, PlannedEpoch);
		return ResolveContextualStaticMesh(KindValue, Source, bOutPending);
	}
	ContextualMeshPending.Add(ResidentKey, MoveTemp(Pending));
	if (bOutPending) { *bOutPending = true; }
	return ExistingMesh;
}

UStaticMesh* UAcContextualMeshResolver::ResolveLandblockMesh(uint32 LandblockWord, bool* bOutPending)
{
	return ResolveContextualStaticMesh(
		static_cast<uint8>(EMattekarRenditionContextualMeshKind::Landblock),
		LandblockWord, bOutPending);
}

UStaticMesh* UAcContextualMeshResolver::ResolveEnvCellMesh(uint32 ShapeKey, bool* bOutPending)
{
	return ResolveContextualStaticMesh(
		static_cast<uint8>(EMattekarRenditionContextualMeshKind::EnvCellShape),
		ShapeKey, bOutPending);
}

bool UAcContextualMeshResolver::CanResolveLandblockMesh(uint32 LandblockWord) const
{
	FMattekarRenditionAssetResolution Resolution;
	return Owner->RenditionSubsystem && Owner->RenditionSubsystem->ResolveContextualMesh(
		EMattekarRenditionContextualMeshKind::Landblock, LandblockWord,
		static_cast<EMattekarRenditionChoiceV1>(Owner->GetEffectiveWorldArtRendition()), Resolution);
}

void UAcContextualMeshResolver::BeginContextualMeshResidencyFrame()
{
	TouchedContextualMeshResidentKeys.Reset();
}

void UAcContextualMeshResolver::TouchLandblockMeshResidency(uint32 LandblockWord)
{
	TouchedContextualMeshResidentKeys.Add(AcAssetLibraryPrivate::ContextualMeshResidentKey(
		EMattekarRenditionContextualMeshKind::Landblock, LandblockWord));
}

void UAcContextualMeshResolver::TouchEnvCellMeshResidency(uint32 ShapeKey)
{
	TouchedContextualMeshResidentKeys.Add(AcAssetLibraryPrivate::ContextualMeshResidentKey(
		EMattekarRenditionContextualMeshKind::EnvCellShape, ShapeKey));
}

void UAcContextualMeshResolver::EndContextualMeshResidencyFrame()
{
	// Unchanged keys (the stationary case): keep the resident set, skip the copy and the prune pass.
	bool bChanged = ContextualMeshResidentKeys.Num() != TouchedContextualMeshResidentKeys.Num();
	for (auto It = TouchedContextualMeshResidentKeys.CreateConstIterator(); !bChanged && It; ++It)
	{
		bChanged = !ContextualMeshResidentKeys.Contains(*It);
	}
	if (!bChanged) { return; }
	ContextualMeshResidentKeys = TouchedContextualMeshResidentKeys;
	ReconcileContextualMeshResidency();
}

void UAcContextualMeshResolver::ClearContextualMeshResidency()
{
	ContextualMeshResidentKeys.Reset();
	TouchedContextualMeshResidentKeys.Reset();
	ReconcileContextualMeshResidency();
}

void UAcContextualMeshResolver::ReconcileContextualMeshResidency()
{
	auto PruneInactive = [this](auto& Map)
	{
		for (auto Iterator = Map.CreateIterator(); Iterator; ++Iterator)
		{
			if (!ContextualMeshResidentKeys.Contains(Iterator.Key()))
			{
				Iterator.RemoveCurrent();
			}
		}
	};
	PruneInactive(ContextualMeshCache);
	PruneInactive(ContextualMeshCandidateIdentities);
	PruneInactive(ContextualMeshCatalogEpochs);
	PruneInactive(ContextualMeshHandles);
	PruneInactive(ContextualMeshPending);
	PruneInactive(FailedContextualMeshCandidateIdentities);
	// Release the runtime shape pin for any envcell key that left residency before dropping it.
	for (auto Iterator = RuntimeEnvCellPins.CreateIterator(); Iterator; ++Iterator)
	{
		if (!ContextualMeshResidentKeys.Contains(Iterator.Key()))
		{
			if (Owner->RuntimeEnvCellCache != nullptr)
			{
				Owner->RuntimeEnvCellCache->ReleaseBoundStaticMesh(Iterator.Value());
			}
			Iterator.RemoveCurrent();
		}
	}
}

void UAcContextualMeshResolver::RegisterContextualMeshRenditionParticipant()
{
	if (!Owner->RenditionSubsystem || ContextualMeshRenditionParticipant.IsValid()) { return; }
	TSharedRef<FAcContextualMeshRenditionParticipant> Participant =
		MakeShared<FAcContextualMeshRenditionParticipant>(*Owner);
	FString Error;
	if (!Owner->RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcAssets, Error,
			TEXT("Asset library: contextual mesh rendition participant registration failed: %s"),
			*Error);
		return;
	}
	ContextualMeshRenditionParticipant = Participant;
}

void UAcContextualMeshResolver::UnregisterContextualMeshRenditionParticipant()
{
	if (!Owner->RenditionSubsystem || !ContextualMeshRenditionParticipant.IsValid()) { return; }
	FString Error;
	if (!Owner->RenditionSubsystem->UnregisterParticipant(
			ContextualMeshRenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcAssets, Warning,
			TEXT("Asset library: contextual mesh rendition participant unregister failed: %s"),
			*Error);
	}
	ContextualMeshRenditionParticipant.Reset();
}
