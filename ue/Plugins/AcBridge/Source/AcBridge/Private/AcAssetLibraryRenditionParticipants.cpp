#include "AcAssetLibraryRenditionParticipants.h"

#include "AcAssetLibrary.h"
#include "AcSetupMeshResolver.h"
#include "AcContextualMeshResolver.h"
#include "AcAssetLibraryTypes.h"
#include "AcAssetLibraryUtilities.h"
#include "AcBridgeSubsystem.h"
#include "AcRuntimeContentCacheDomain.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "Engine/StaticMesh.h"
#include "AcBridgeLog.h"

FAcStaticMeshRenditionParticipant::FAcStaticMeshRenditionParticipant(UAcAssetLibrary& InOwner)
	: Owner(&InOwner), ParticipantId(*FString::Printf(
		TEXT("Ac.AssetLibrary.MirroredSetupMeshes.%u"), InOwner.GetUniqueID()))
{
}

uint8 FAcStaticMeshRenditionParticipant::GetFamilyMask() const
{
	return static_cast<uint8>(
		1u << static_cast<uint8>(EMattekarRenditionFamily::WorldArt));
}

EMattekarRenditionServiceCapability FAcStaticMeshRenditionParticipant::GetServiceCapabilities() const
{
	const UAcAssetLibrary* Domain = Owner.Get();
	return Domain && Domain->bRuntimeContentReady
		? EMattekarRenditionServiceCapability::RuntimeContentCacheV1
		: EMattekarRenditionServiceCapability::None;
}

void FAcStaticMeshRenditionParticipant::GetResidentKeys(TArray<uint64>& OutKeys) const
{
	OutKeys.Reset();
	if (const UAcAssetLibrary* Domain = Owner.Get())
	{
		OutKeys.Reserve(Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Num());
		for (uint64 ResidentKey : Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys)
		{
			OutKeys.Add(ResidentKey);
		}
		OutKeys.Sort();
		if (OutKeys.Num() > FMattekarRenditionP1Limits::MaxResidentKeysPerParticipant)
		{
			UE_LOG(LogAcAssets, Error,
				TEXT("Asset library: %d active Setup-mesh keys exceed the rendition "
					 "participant bound of %d; transition will retain the previous generation"),
				OutKeys.Num(),
				FMattekarRenditionP1Limits::MaxResidentKeysPerParticipant);
		}
	}
}

void FAcStaticMeshRenditionParticipant::Prepare(
	const FMattekarRenditionPrepareContext& Context,
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
	TFunction<void(FName)> Failed)
{
	UAcAssetLibrary* Domain = Owner.Get();
	if (!Domain)
	{
		Failed(TEXT("StaticMeshOwnerUnavailable"));
		return;
	}
	// A new Prepare supersedes every uncommitted handle owned by this
	// participant. Release runtime pins before planning/requesting the new
	// operation so stale prepared state cannot manufacture budget pressure.
	for (auto Iterator = Prepared.CreateIterator(); Iterator; ++Iterator)
	{
		ReleasePreparedRuntimePins(Iterator.Value());
		Iterator.RemoveCurrent();
	}
	TSharedRef<FAcStaticMeshLoadOperation> Operation =
		MakeShared<FAcStaticMeshLoadOperation>();
	Operation->Context = Context;
	for (uint64 ResidentKey : Context.ResidentKeys)
	{
		if (!Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Contains(ResidentKey))
		{
			continue;
		}
		uint32 SetupDid = 0;
		TOptional<uint32> PlacementVariant;
		if (!AcAssetLibraryPrivate::DecodeSetupMeshResidentKey(ResidentKey, SetupDid, PlacementVariant))
		{
			Failed(TEXT("StaticMeshResidentKeyInvalid"));
			return;
		}
		FSoftObjectPath Path;
		FString CandidateIdentity;
		uint64 CatalogEpoch = 0;
		EAcSetupMeshPlanSource Source = EAcSetupMeshPlanSource::None;
		uint32 RuntimeSourceId = 0;
		uint32 RuntimeVariant = 0;
		FString RuntimeRouteId;
		// Plan against the incoming choice; published status still describes the old generation.
		// The setup resolver owns per-asset downward fallback when no authored provider exists.
		if (!Domain->SetupMeshResolver->BuildSetupMeshPlan(
				SetupDid, PlacementVariant,
				static_cast<uint8>(Context.ProposedEffective.Get(EMattekarRenditionFamily::WorldArt)),
				Context.AttemptIndex, Path, CandidateIdentity,
				CatalogEpoch, Source, &RuntimeSourceId, &RuntimeVariant, &RuntimeRouteId))
		{
			continue;
		}
		FString SemanticKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupDid, PlacementVariant);
		if (Source == EAcSetupMeshPlanSource::RuntimeArchive &&
			(!Domain->RuntimeContentCache ||
			 !Domain->RuntimeContentCache->RequestBoundStaticMesh(RuntimeSourceId, RuntimeVariant)))
		{
			EAcRuntimeContentRequestFailure RuntimeFailure =
				EAcRuntimeContentRequestFailure::None;
			FString RuntimeError;
			if (Domain->RuntimeContentCache)
			{
				Domain->RuntimeContentCache->GetRequestFailure(
					RuntimeSourceId, RuntimeVariant, RuntimeFailure, RuntimeError);
			}
			Domain->SetupMeshResolver->RecordFailedSetupMeshRuntimeRoute(
				SemanticKey, RuntimeRouteId,
				AcAssetLibraryPrivate::RuntimeContentFallbackReason(RuntimeFailure,
					EMattekarRepresentationFallbackReason::RuntimeArchiveUnavailable),
				CatalogEpoch);
			// A source the corpus classifies unsupported has no mesh at any rendition, so it
			// stages none, as a refused plan does. Failing here would drop World Art a rendition
			// for every object whenever such a Setup is resident (#3971).
			if (RuntimeFailure == EAcRuntimeContentRequestFailure::Unsupported)
			{
				continue;
			}
			Failed(TEXT("RuntimeContentRequestRejected"));
			return;
		}
		Operation->SemanticKeys.Add(MoveTemp(SemanticKey));
		Operation->Paths.Add(Path);
		if (Source != EAcSetupMeshPlanSource::RuntimeArchive)
		{
			Operation->CookedPaths.Add(Path);
		}
		Operation->CandidateIdentities.Add(MoveTemp(CandidateIdentity));
		Operation->CatalogEpochs.Add(CatalogEpoch);
		Operation->Sources.Add(Source);
		Operation->RuntimeSourceIds.Add(RuntimeSourceId);
		Operation->RuntimeVariants.Add(RuntimeVariant);
		Operation->RuntimeRouteIds.Add(MoveTemp(RuntimeRouteId));
	}

	const uint64 Token = Context.TransactionToken;
	const uint64 OperationKey = (Token << 8) |
		static_cast<uint8>(Context.AttemptIndex);
	LatestOperationKey = OperationKey;
	for (auto Iterator = Operations.CreateIterator(); Iterator; ++Iterator)
	{
		if (Iterator.Key() != OperationKey) { Iterator.RemoveCurrent(); }
	}
	Operations.Add(OperationKey, Operation);
	Operation->Ready = MoveTemp(Ready);
	Operation->Failed = MoveTemp(Failed);
	if (Operation->Paths.IsEmpty())
	{
		Operations.Remove(OperationKey);
		Prepared.Add(Token, FAcPreparedStaticMeshes{});
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Token;
		Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
		if (Operation->Ready) { Operation->Ready(Handle); }
		return;
	}

	TWeakPtr<FAcStaticMeshRenditionParticipant> WeakThis = AsShared();
	if (Operation->CookedPaths.IsEmpty())
	{
		CompletePrepare(OperationKey, Token, {}, {});
		return;
	}
	// The prepare runs against the transaction deadline: load ahead of bulk world
	// streaming, which can queue hundreds of packages at startup (#3971).
	Operation->LoadHandle = Domain->SetupMeshResolver->StreamableManager.RequestAsyncLoad(
		Operation->CookedPaths,
		FStreamableDelegate::CreateLambda(
			[WeakThis, OperationKey, Token]() mutable
			{
				if (TSharedPtr<FAcStaticMeshRenditionParticipant> Participant =
					WeakThis.Pin())
				{
					Participant->CompletePrepare(
						OperationKey, Token, {}, {});
				}
			}),
		FStreamableManager::AsyncLoadHighPriority);
	if (!Operation->LoadHandle.IsValid())
	{
		Operations.Remove(OperationKey);
		if (Operation->Failed)
		{
			Operation->Failed(TEXT("StaticMeshAsyncLoadNotStarted"));
		}
	}
}

bool FAcStaticMeshRenditionParticipant::RebaseContinuity(
	const FMattekarRenditionPrepareContext&,
	const FMattekarRenditionPreparedHandle&)
{
	return Owner.IsValid();
}

void FAcStaticMeshRenditionParticipant::ReleasePreparedRuntimePins(const FAcPreparedStaticMeshes& Staged) const
{
	if (UAcAssetLibrary* Domain = Owner.Get())
	{
		for (const TPair<FString, uint32>& Runtime : Staged.RuntimeSourceIds)
		{
			if (Domain->RuntimeContentCache)
			{
				Domain->RuntimeContentCache->ReleaseBoundStaticMesh(
					Runtime.Value, Staged.RuntimeVariants.FindRef(Runtime.Key));
			}
		}
	}
}

void FAcStaticMeshRenditionParticipant::Commit(
	const FMattekarRenditionPrepareContext& Context,
	const FMattekarRenditionPreparedHandle&)
{
	UAcAssetLibrary* Domain = Owner.Get();
	if (Domain)
	{
		// ADR 0027 P3-A: World Art is a global elevated presentation; the terrain ground
		// follows its committed effective. Apply it here from ProposedEffective, NOT the
		// published status: the coordinator advances CommittedGeneration only AFTER this
		// Commit loop, so GetEffectiveWorldArtRendition() would read the previous generation.
		// ApplyWorldArtRenditionToTerrain is idempotent, so this runs cheaply every
		// transaction (this participant commits regardless of whether it staged a mesh) and a
		// transition that does not change World Art is a no-op for terrain.
		Domain->ApplyWorldArtRenditionToTerrain(
			static_cast<uint8>(Context.ProposedEffective.Get(EMattekarRenditionFamily::WorldArt)),
			static_cast<uint8>(Context.Request.Get(EMattekarRenditionFamily::WorldArt)));
	}
	FAcPreparedStaticMeshes Staged;
	if (!Domain || !Prepared.RemoveAndCopyValue(Context.TransactionToken, Staged))
	{
		return;
	}
	bool bPresentationChanged = false;
	for (uint64 ResidentKey : Context.ResidentKeys)
	{
		if (!Domain->SetupMeshResolver->ActiveSetupMeshResidentKeys.Contains(ResidentKey))
		{
			continue;
		}
		uint32 SetupDid = 0;
		TOptional<uint32> PlacementVariant;
		if (!AcAssetLibraryPrivate::DecodeSetupMeshResidentKey(ResidentKey, SetupDid, PlacementVariant))
		{
			continue;
		}
		const FString SemanticKey = AcAssetLibraryPrivate::SetupMeshSemanticKey(SetupDid, PlacementVariant);
		const bool bHadEntry = Domain->SetupMeshResolver->MirroredSetupMeshCache.Contains(SemanticKey);
		UStaticMesh* PreviousMesh = Domain->SetupMeshResolver->MirroredSetupMeshCache.FindRef(SemanticKey);
		const FString PreviousIdentity =
			Domain->SetupMeshResolver->MirroredSetupMeshCandidateIdentities.FindRef(SemanticKey);
		const uint64 PreviousEpoch =
			Domain->SetupMeshResolver->MirroredSetupMeshCatalogEpochs.FindRef(SemanticKey);
		Domain->SetupMeshResolver->ReleaseRuntimeSetupMeshPin(SemanticKey);
		Domain->SetupMeshResolver->MirroredSetupMeshCache.Remove(SemanticKey);
		Domain->SetupMeshResolver->MirroredSetupMeshChargeBytes.Remove(SemanticKey);
		Domain->SetupMeshResolver->MirroredSetupMeshCandidateIdentities.Remove(SemanticKey);
		Domain->SetupMeshResolver->MirroredSetupMeshCatalogEpochs.Remove(SemanticKey);
		Domain->SetupMeshResolver->MirroredSetupMeshPending.Remove(SemanticKey);
		if (UStaticMesh* const* Mesh = Staged.Meshes.Find(SemanticKey))
		{
			Domain->SetupMeshResolver->MirroredSetupMeshCache.Add(SemanticKey, *Mesh);
			Domain->SetupMeshResolver->MirroredSetupMeshChargeBytes.Add(
				SemanticKey, Staged.ChargeBytes.FindChecked(SemanticKey));
			Domain->SetupMeshResolver->MirroredSetupMeshCandidateIdentities.Add(
				SemanticKey, Staged.CandidateIdentities.FindChecked(SemanticKey));
			Domain->SetupMeshResolver->MirroredSetupMeshCatalogEpochs.Add(
				SemanticKey, Staged.CatalogEpochs.FindChecked(SemanticKey));
			uint32 RuntimeSourceId = 0;
			if (Staged.RuntimeSourceIds.RemoveAndCopyValue(
					SemanticKey, RuntimeSourceId))
			{
				uint32 RuntimeVariant = 0;
				Staged.RuntimeVariants.RemoveAndCopyValue(SemanticKey, RuntimeVariant);
				Domain->SetupMeshResolver->RuntimeSetupMeshPins.Add(SemanticKey,
					(static_cast<uint64>(RuntimeSourceId) << 32) | RuntimeVariant);
			}
			if (bHadEntry &&
				(PreviousMesh != *Mesh ||
				 PreviousIdentity != Staged.CandidateIdentities.FindChecked(SemanticKey) ||
				 PreviousEpoch != Staged.CatalogEpochs.FindChecked(SemanticKey)))
			{
				bPresentationChanged = true;
			}
		}
		else if (bHadEntry)
		{
			bPresentationChanged = true;
		}
	}
	for (const TPair<FString, uint32>& UnusedRuntime : Staged.RuntimeSourceIds)
	{
		if (Domain->RuntimeContentCache)
		{
			Domain->RuntimeContentCache->ReleaseBoundStaticMesh(
				UnusedRuntime.Value, Staged.RuntimeVariants.FindRef(UnusedRuntime.Key));
		}
	}
	if (bPresentationChanged)
	{
		++Domain->SetupMeshResolver->SetupMeshGeneration;
	}
	Operations.Remove((Context.TransactionToken << 8) |
		static_cast<uint8>(Context.AttemptIndex));
	if ((LatestOperationKey >> 8) == Context.TransactionToken)
	{
		LatestOperationKey = 0;
	}
}

void FAcStaticMeshRenditionParticipant::Abort(
	const FMattekarRenditionPrepareContext& Context,
	TSharedPtr<const FMattekarRenditionPreparedHandle>,
	TFunction<void()> Acknowledge)
{
	TSharedPtr<FAcStaticMeshLoadOperation> Operation;
	Operations.RemoveAndCopyValue((Context.TransactionToken << 8) |
		static_cast<uint8>(Context.AttemptIndex), Operation);
	if (Operation.IsValid() && Operation->LoadHandle.IsValid())
	{
		Operation->LoadHandle->CancelHandle();
		Operation->LoadHandle.Reset();
	}
	FAcPreparedStaticMeshes Aborted;
	if (Prepared.RemoveAndCopyValue(Context.TransactionToken, Aborted))
	{
		ReleasePreparedRuntimePins(Aborted);
	}
	if ((LatestOperationKey >> 8) == Context.TransactionToken)
	{
		LatestOperationKey = 0;
	}
	Acknowledge();
}

void FAcStaticMeshRenditionParticipant::PollRuntimePrepares()
{
	TArray<uint64> Keys;
	Operations.GetKeys(Keys);
	for (uint64 Key : Keys)
	{
		const TSharedPtr<FAcStaticMeshLoadOperation>* Operation = Operations.Find(Key);
		if (Operation && Operation->IsValid() &&
			(*Operation)->RuntimeSourceIds.ContainsByPredicate(
				[](uint32 SourceId) { return SourceId != 0; }))
		{
			CompletePrepare(Key, Key >> 8, {}, {});
		}
	}
}

void FAcStaticMeshRenditionParticipant::CompletePrepare(
	uint64 OperationKey,
	uint64 Token,
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
	TFunction<void(FName)> Failed)
{
	TSharedPtr<FAcStaticMeshLoadOperation> Operation = Operations.FindRef(OperationKey);
	if (!Operation.IsValid())
	{
		return;
	}
	if (Ready) { Operation->Ready = MoveTemp(Ready); }
	if (Failed) { Operation->Failed = MoveTemp(Failed); }
	auto FinishFailed = [this, OperationKey, Operation](FName Reason)
	{
		Operations.Remove(OperationKey);
		if (Operation->Failed) { Operation->Failed(Reason); }
	};
	UAcAssetLibrary* Domain = Owner.Get();
	bool bHasTransitionState = Domain && Domain->RenditionSubsystem;
	bool bTransitionActive = bHasTransitionState &&
		Domain->RenditionSubsystem->IsTransitionActive();
	FMattekarRenditionStatusSnapshot Status = bHasTransitionState
		? Domain->RenditionSubsystem->GetStatusSnapshot()
		: FMattekarRenditionStatusSnapshot();
#if WITH_DEV_AUTOMATION_TESTS
	if (bUseTestTransitionState)
	{
		bHasTransitionState = true;
		bTransitionActive = bTestTransitionActive;
		Status = TestTransitionStatus;
	}
#endif
	if (!Domain || !bHasTransitionState || !AcAssetLibraryPrivate::IsCurrentSetupMeshPrepareCompletion(
			OperationKey, LatestOperationKey, bTransitionActive,
			(static_cast<uint64>(Status.TransactionToken) << 8) |
				static_cast<uint8>(Status.AttemptIndex)))
	{
		Operations.Remove(OperationKey);
		TSharedRef<FMattekarRenditionPreparedHandle> StaleHandle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		StaleHandle->PayloadIdentity = Token;
		StaleHandle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
		if (Operation->Ready) { Operation->Ready(StaleHandle); }
		return;
	}
	if (Operation->LoadHandle.IsValid() && !Operation->LoadHandle->HasLoadCompleted())
	{
		return;
	}
	FAcPreparedStaticMeshes Staged;
	Staged.LoadHandle = Operation->LoadHandle;
	uint64 StrongBytes = 0;
	for (int32 Index = 0; Index < Operation->SemanticKeys.Num(); ++Index)
	{
		const EAcSetupMeshPlanSource Source = Operation->Sources[Index];
		UStaticMesh* Mesh = nullptr;
		if (Source == EAcSetupMeshPlanSource::RuntimeArchive)
		{
			const uint32 SourceId = Operation->RuntimeSourceIds[Index];
			const uint32 Variant = Operation->RuntimeVariants[Index];
			Mesh = Domain->RuntimeContentCache
				? Domain->RuntimeContentCache->FindBoundStaticMesh(SourceId, Variant) : nullptr;
			if (!Mesh)
			{
				EAcRuntimeContentRequestFailure RuntimeFailure =
					EAcRuntimeContentRequestFailure::None;
				FString RuntimeError;
				if (Domain->RuntimeContentCache &&
					Domain->RuntimeContentCache->AwaitBoundStaticMesh(
						SourceId, Variant, RuntimeFailure, RuntimeError))
				{
					return;
				}
				Domain->SetupMeshResolver->RecordFailedSetupMeshRuntimeRoute(
					Operation->SemanticKeys[Index], Operation->RuntimeRouteIds[Index],
					AcAssetLibraryPrivate::RuntimeContentFallbackReason(RuntimeFailure,
						EMattekarRepresentationFallbackReason::RuntimeConstructionFailure),
					Operation->CatalogEpochs[Index]);
				// Unsupported stages no mesh, as in Prepare (#3971).
				if (RuntimeFailure == EAcRuntimeContentRequestFailure::Unsupported)
				{
					continue;
				}
				UE_LOG(LogAcAssets, Warning,
					TEXT("Asset library: rendition prepare got no runtime mesh for Setup %s: %s"),
					*Operation->SemanticKeys[Index], RuntimeError.IsEmpty() ? TEXT("no reason recorded") : *RuntimeError);
				FinishFailed(TEXT("RuntimeContentPrepareFailed"));
				return;
			}
			Staged.RuntimeSourceIds.Add(Operation->SemanticKeys[Index], SourceId);
			Staged.RuntimeVariants.Add(Operation->SemanticKeys[Index], Variant);
		}
		else
		{
			Mesh = Cast<UStaticMesh>(Operation->Paths[Index].ResolveObject());
		}
		if (!Mesh && AcAssetLibraryPrivate::ShouldRetrySetupMesh(
				false, Operation->Context.AttemptIndex, Source))
		{
			if (Source == EAcSetupMeshPlanSource::CatalogCandidate)
			{
				Domain->SetupMeshResolver->RecordFailedSetupMeshCatalogCandidate(
					Operation->SemanticKeys[Index],
					Operation->CandidateIdentities[Index],
					Operation->CatalogEpochs[Index]);
			}
			FinishFailed(TEXT("SetupMeshCandidateLoadFailed"));
			return;
		}
		const FString& SemanticKey = Operation->SemanticKeys[Index];
		// A terminal missing candidate is a prepared absence, not an omitted key.
		// Commit it at the same fence so resident actors replace the old rendition
		// with their placeholder instead of retaining a stale mesh until a later tick.
		Staged.Meshes.Add(SemanticKey, Mesh);
		const uint64 MeshBytes = FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Mesh);
		Staged.ChargeBytes.Add(SemanticKey, MeshBytes);
		if (Mesh)
		{
			Staged.StrongMeshes.Emplace(Mesh);
			StrongBytes += MeshBytes;
		}
		Staged.CandidateIdentities.Add(
			SemanticKey, Operation->CandidateIdentities[Index]);
		Staged.CatalogEpochs.Add(
			SemanticKey, Operation->CatalogEpochs[Index]);
	}
	FMattekarRenditionCacheUsage Addition;
	Addition.Entries = Staged.Meshes.Num();
	Addition.StrongReferenceBytes = StrongBytes;
	if (FMattekarRenditionCachePolicy::CheckAdmission({}, Addition) !=
		EMattekarRenditionCachePressure::None)
	{
		FinishFailed(TEXT("SetupMeshCachePressure"));
		return;
	}
	TArray<TPair<FString, uint32>> AcquiredPins;
	for (const TPair<FString, uint32>& Runtime : Staged.RuntimeSourceIds)
	{
		const uint32 RuntimeVariant = Staged.RuntimeVariants.FindRef(Runtime.Key);
		UStaticMesh* AcquiredMesh = Domain->RuntimeContentCache
			? Domain->RuntimeContentCache->AcquireBoundStaticMesh(Runtime.Value, RuntimeVariant) : nullptr;
		if (!Domain->RuntimeContentCache ||
			AcquiredMesh != Staged.Meshes.FindRef(Runtime.Key))
		{
			if (AcquiredMesh && Domain->RuntimeContentCache)
			{
				Domain->RuntimeContentCache->ReleaseBoundStaticMesh(Runtime.Value, RuntimeVariant);
			}
			for (const TPair<FString, uint32>& Pin : AcquiredPins)
			{
				Domain->RuntimeContentCache->ReleaseBoundStaticMesh(
					Pin.Value, Staged.RuntimeVariants.FindRef(Pin.Key));
			}
			const int32 RuntimeIndex = Operation->SemanticKeys.IndexOfByKey(Runtime.Key);
			if (Operation->RuntimeRouteIds.IsValidIndex(RuntimeIndex) &&
				Operation->CatalogEpochs.IsValidIndex(RuntimeIndex))
			{
				Domain->SetupMeshResolver->RecordFailedSetupMeshRuntimeRoute(
					Runtime.Key, Operation->RuntimeRouteIds[RuntimeIndex],
					EMattekarRepresentationFallbackReason::RuntimeBudgetPressure,
					Operation->CatalogEpochs[RuntimeIndex]);
			}
			FinishFailed(TEXT("RuntimeContentPinPressure"));
			return;
		}
		AcquiredPins.Add(Runtime);
	}
	Operations.Remove(OperationKey);
	Prepared.Add(Token, MoveTemp(Staged));
	TSharedRef<FMattekarRenditionPreparedHandle> Handle =
		MakeShared<FMattekarRenditionPreparedHandle>();
	Handle->PayloadIdentity = Token;
	Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle) +
		Operation->SemanticKeys.Num() * sizeof(UStaticMesh*);
	if (Operation->Ready) { Operation->Ready(Handle); }
}

FAcContextualMeshRenditionParticipant::FAcContextualMeshRenditionParticipant(UAcAssetLibrary& InOwner)
	: Owner(&InOwner), ParticipantId(*FString::Printf(
		TEXT("Ac.AssetLibrary.ContextualWorldMeshes.%u"), InOwner.GetUniqueID()))
{
}

uint8 FAcContextualMeshRenditionParticipant::GetFamilyMask() const
{
	return static_cast<uint8>(1u << static_cast<uint8>(EMattekarRenditionFamily::WorldArt));
}

void FAcContextualMeshRenditionParticipant::GetResidentKeys(TArray<uint64>& OutKeys) const
{
	OutKeys.Reset();
	if (const UAcAssetLibrary* Domain = Owner.Get())
	{
		for (uint64 Key : Domain->ContextualMeshResolver->ContextualMeshResidentKeys) { OutKeys.Add(Key); }
		OutKeys.Sort();
	}
}

void FAcContextualMeshRenditionParticipant::Prepare(
	const FMattekarRenditionPrepareContext& Context,
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
	TFunction<void(FName)> Failed)
{
	UAcAssetLibrary* Domain = Owner.Get();
	if (!Domain) { Failed(TEXT("ContextualMeshOwnerUnavailable")); return; }
	TSharedRef<FAcContextualMeshLoadOperation> Operation =
		MakeShared<FAcContextualMeshLoadOperation>();
	Operation->Context = Context;
	for (uint64 ResidentKey : Context.ResidentKeys)
	{
		if (!Domain->ContextualMeshResolver->ContextualMeshResidentKeys.Contains(ResidentKey)) { continue; }
		EMattekarRenditionContextualMeshKind Kind;
		uint32 Source = 0;
		if (!AcAssetLibraryPrivate::DecodeContextualMeshResidentKey(ResidentKey, Kind, Source))
		{
			Failed(TEXT("ContextualMeshResidentKeyInvalid"));
			return;
		}
		FAcContextualMeshPlanEntry Entry;
		Entry.ResidentKey = ResidentKey;
		if (!Domain->ContextualMeshResolver->BuildContextualMeshPlan(
				static_cast<uint8>(Kind), Source,
				static_cast<uint8>(EMattekarRenditionChoiceV1::Classic),
				Context.AttemptIndex, Entry.PrimaryPath, Entry.BundlePaths,
				Entry.BundleExpectedClasses, Entry.BundleRequired, Entry.CandidateIdentity,
				Entry.CatalogEpoch, Entry.bCatalogCandidate))
		{
			continue;
		}
		for (const FSoftObjectPath& Path : Entry.BundlePaths)
		{
			Operation->AllPaths.AddUnique(Path);
		}
		Operation->Entries.Add(MoveTemp(Entry));
	}
	const uint64 Token = Context.TransactionToken;
	const uint64 OperationKey = (Token << 8) | static_cast<uint8>(Context.AttemptIndex);
	LatestOperationKey = OperationKey;
	Operations.Reset();
	Prepared.Reset();
	Operations.Add(OperationKey, Operation);
	if (Operation->AllPaths.IsEmpty())
	{
		Operations.Remove(OperationKey);
		Prepared.Add(Token, FAcPreparedContextualMeshes{});
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Token;
		Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
		Ready(Handle);
		return;
	}
	TWeakPtr<FAcContextualMeshRenditionParticipant> WeakThis = AsShared();
	// The prepare runs against the transaction deadline: load ahead of bulk world
	// streaming, which can queue hundreds of packages at startup (#3971).
	Operation->LoadHandle = Domain->ContextualMeshResolver->StreamableManager.RequestAsyncLoad(
		Operation->AllPaths,
		FStreamableDelegate::CreateLambda(
			[WeakThis, OperationKey, Token,
			 Ready, Failed]() mutable
			{
				if (TSharedPtr<FAcContextualMeshRenditionParticipant> Participant = WeakThis.Pin())
				{
					Participant->CompletePrepare(
						OperationKey, Token, MoveTemp(Ready), MoveTemp(Failed));
				}
			}),
		FStreamableManager::AsyncLoadHighPriority);
	if (!Operation->LoadHandle.IsValid())
	{
		Operations.Remove(OperationKey);
		Failed(TEXT("ContextualMeshAsyncLoadNotStarted"));
	}
}

bool FAcContextualMeshRenditionParticipant::RebaseContinuity(
	const FMattekarRenditionPrepareContext&,
	const FMattekarRenditionPreparedHandle&)
{
	return Owner.IsValid();
}

void FAcContextualMeshRenditionParticipant::Commit(
	const FMattekarRenditionPrepareContext& Context,
	const FMattekarRenditionPreparedHandle&)
{
	UAcAssetLibrary* Domain = Owner.Get();
	FAcPreparedContextualMeshes Staged;
	if (!Domain || !Prepared.RemoveAndCopyValue(Context.TransactionToken, Staged)) { return; }
	bool bChanged = false;
	UAcContextualMeshResolver* Resolver = Domain->ContextualMeshResolver;
	for (uint64 ResidentKey : Context.ResidentKeys)
	{
		if (!Resolver->ContextualMeshResidentKeys.Contains(ResidentKey)) { continue; }
		const bool bHad = Resolver->ContextualMeshCache.Contains(ResidentKey);
		UStaticMesh* Previous = Resolver->ContextualMeshCache.FindRef(ResidentKey);
		const FString PreviousIdentity =
			Resolver->ContextualMeshCandidateIdentities.FindRef(ResidentKey);
		const uint64 PreviousEpoch = Resolver->ContextualMeshCatalogEpochs.FindRef(ResidentKey);
		Resolver->ContextualMeshCache.Remove(ResidentKey);
		Resolver->ContextualMeshCandidateIdentities.Remove(ResidentKey);
		Resolver->ContextualMeshCatalogEpochs.Remove(ResidentKey);
		Resolver->ContextualMeshHandles.Remove(ResidentKey);
		Resolver->ContextualMeshPending.Remove(ResidentKey);
		if (UStaticMesh* const* Mesh = Staged.Meshes.Find(ResidentKey))
		{
			Resolver->ContextualMeshCache.Add(ResidentKey, *Mesh);
			Resolver->ContextualMeshCandidateIdentities.Add(
				ResidentKey, Staged.CandidateIdentities.FindChecked(ResidentKey));
			Resolver->ContextualMeshCatalogEpochs.Add(
				ResidentKey, Staged.CatalogEpochs.FindChecked(ResidentKey));
			Resolver->ContextualMeshHandles.Add(ResidentKey, Staged.LoadHandle);
			bChanged |= bHad && (Previous != *Mesh ||
				PreviousIdentity != Staged.CandidateIdentities.FindChecked(ResidentKey) ||
				PreviousEpoch != Staged.CatalogEpochs.FindChecked(ResidentKey));
		}
		else
		{
			bChanged |= bHad;
		}
	}
	if (bChanged) { ++Resolver->ContextualMeshGeneration; }
	Operations.Remove((Context.TransactionToken << 8) |
		static_cast<uint8>(Context.AttemptIndex));
	if ((LatestOperationKey >> 8) == Context.TransactionToken) { LatestOperationKey = 0; }
}

void FAcContextualMeshRenditionParticipant::Abort(
	const FMattekarRenditionPrepareContext& Context,
	TSharedPtr<const FMattekarRenditionPreparedHandle>,
	TFunction<void()> Acknowledge)
{
	TSharedPtr<FAcContextualMeshLoadOperation> Operation;
	Operations.RemoveAndCopyValue((Context.TransactionToken << 8) |
		static_cast<uint8>(Context.AttemptIndex), Operation);
	if (Operation.IsValid() && Operation->LoadHandle.IsValid())
	{
		Operation->LoadHandle->CancelHandle();
		Operation->LoadHandle.Reset();
	}
	Prepared.Remove(Context.TransactionToken);
	if ((LatestOperationKey >> 8) == Context.TransactionToken) { LatestOperationKey = 0; }
	Acknowledge();
}

void FAcContextualMeshRenditionParticipant::CompletePrepare(
	uint64 OperationKey,
	uint64 Token,
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
	TFunction<void(FName)> Failed)
{
	TSharedPtr<FAcContextualMeshLoadOperation> Operation;
	if (!Operations.RemoveAndCopyValue(OperationKey, Operation) || !Operation.IsValid()) { return; }
	UAcAssetLibrary* Domain = Owner.Get();
	const bool bCurrent = Domain && Domain->RenditionSubsystem &&
		Domain->RenditionSubsystem->IsTransitionActive();
	const FMattekarRenditionStatusSnapshot Status = bCurrent
		? Domain->RenditionSubsystem->GetStatusSnapshot()
		: FMattekarRenditionStatusSnapshot();
	if (!bCurrent || OperationKey != LatestOperationKey ||
		OperationKey != ((static_cast<uint64>(Status.TransactionToken) << 8) |
			static_cast<uint8>(Status.AttemptIndex)))
	{
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Token;
		Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
		Ready(Handle);
		return;
	}
	FAcPreparedContextualMeshes Staged;
	Staged.LoadHandle = Operation->LoadHandle;
	uint64 StrongBytes = 0;
	for (const FAcContextualMeshPlanEntry& Entry : Operation->Entries)
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Entry.PrimaryPath.ResolveObject());
		const bool bRequiredMissing = Mesh == nullptr || !AcAssetLibraryPrivate::IsContextualBundleComplete(
			Entry.BundlePaths, Entry.BundleExpectedClasses, Entry.BundleRequired);
		if (bRequiredMissing && Entry.bCatalogCandidate && ContextAttemptCanRetry(Operation->Context))
		{
			Domain->ContextualMeshResolver->RecordFailedContextualMeshCandidate(
				Entry.ResidentKey, Entry.CandidateIdentity, Entry.CatalogEpoch);
			Failed(TEXT("ContextualMeshCandidateLoadFailed"));
			return;
		}
		Staged.Meshes.Add(Entry.ResidentKey, Mesh);
		Staged.CandidateIdentities.Add(Entry.ResidentKey, Entry.CandidateIdentity);
		Staged.CatalogEpochs.Add(Entry.ResidentKey, Entry.CatalogEpoch);
	}
	for (const FSoftObjectPath& Path : Operation->AllPaths)
	{
		StrongBytes += FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(
			Path.ResolveObject());
	}
	FMattekarRenditionCacheUsage Addition;
	Addition.Entries = Staged.Meshes.Num();
	Addition.StrongReferenceBytes = StrongBytes;
	if (FMattekarRenditionCachePolicy::CheckAdmission({}, Addition) !=
		EMattekarRenditionCachePressure::None)
	{
		Failed(TEXT("ContextualMeshCachePressure"));
		return;
	}
	Prepared.Add(Token, MoveTemp(Staged));
	TSharedRef<FMattekarRenditionPreparedHandle> Handle =
		MakeShared<FMattekarRenditionPreparedHandle>();
	Handle->PayloadIdentity = Token;
	Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle) +
		Operation->AllPaths.Num() * sizeof(UObject*);
	Ready(Handle);
}

bool FAcContextualMeshRenditionParticipant::ContextAttemptCanRetry(const FMattekarRenditionPrepareContext& Context)
{
	return Context.AttemptIndex < 1;
}
