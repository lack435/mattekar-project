#include "AcBiomeDressingDomain.h"
#include "AcWorldSet.h"

#include "AcBiomeCompactCoverageArtifact.h"
#include "AcBiomeFamilyDressingArtifact.h"
#include "AcBiomeGroundFields.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "AcBiomeMotionResolver.h"
#include "AcBiomeProfileAsset.h"
#include "AcBiomeResponsePresentationResolver.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcBiomeRuntimeSpecies.h"
#include "AcRuntimeContentCacheDomain.h"
#include "MattekarContentBootstrap.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcManifest.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Engine/StreamableManager.h"
#include "Engine/StaticMesh.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "Materials/MaterialInterface.h"

namespace
{
	constexpr const TCHAR* BiomeArtifactNames[] = {
		TEXT("payload/environment/biome/dynamic_bounds.bin"),
		TEXT("payload/environment/biome/biome_exclusions.bin"),
		TEXT("payload/environment/biome/biome_dressing.bin"),
	};
	// Restored species only: the Local set's species bindings (Setup, shadow and LOD policy).
	constexpr const TCHAR* BiomeSpeciesBindingsName =
		TEXT("payload/environment/biome/biome_species_bindings.json");

	struct FBiomeArtifactReadState
	{
		TAtomic<bool> bCancelled{false};
		TAtomic<uint64> ReadStartedCycles{0};
		TAtomic<uint64> ReadFinishedCycles{0};
	};

	struct FBiomeArtifactReadResult
	{
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Artifacts;
		TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> DynamicBounds;
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> CompactCoverage;
		TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> FamilyDressing;
		TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> GroundFields;
		TMap<FString, FAcBiomeRuntimeSpeciesRow> RuntimeRows;
		FString Error;
		bool bLoaded = false;
	};

	struct FBiomePrepareOperation
	{
		~FBiomePrepareOperation()
		{
			check(IsInGameThread());
		}

		// Shared with the background artifact-read task; FBiomePrepareOperation itself (and its
		// FStreamableHandle) stays exclusively on the game thread (#9876).
		TSharedRef<FBiomeArtifactReadState, ESPMode::ThreadSafe> ReadState =
			MakeShared<FBiomeArtifactReadState, ESPMode::ThreadSafe>();
		FMattekarRenditionPrepareContext Context;
		FMattekarBiomePresentationResolution Resolution;
		TArray<FSoftObjectPath> ObjectPaths;
		TSharedPtr<FStreamableHandle> LoadHandle;
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Artifacts;
		TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> DynamicBounds;
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> CompactCoverage;
		TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> FamilyDressing;
		/** ADR 0049 ground-cover fields; null when the tier is absent (every channel neutral). */
		TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> GroundFields;
		FString WorldTierRoot;
		/** Restored species: the Local bindings rows, parsed off the game thread. */
		TMap<FString, FAcBiomeRuntimeSpeciesRow> RuntimeRows;
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready;
		TFunction<void(FName)> Failed;
		uint64 Identity = 0;
		EAcBiomeDressingQuality Quality = EAcBiomeDressingQuality::High;
		bool bRuntimeSpecies = false;
		/** Restored species: the artifacts are read and the species meshes are being built. */
		bool bAwaitingRuntimeMeshes = false;
		// Stage timings (#3971): a prepare that misses the coordinator's deadline names the
		// stage it was in. The pool thread stamps ReadState; the game thread owns the rest.
		const TCHAR* Stage = TEXT("ArtifactRead");
		uint64 StartedCycles = FPlatformTime::Cycles64();
		uint64 LoadStartedCycles = 0;
	};

	struct FBiomeOperationKey
	{
		uint64 TransactionToken = 0;
		int32 AttemptIndex = 0;

		bool operator==(const FBiomeOperationKey& Other) const
		{
			return TransactionToken == Other.TransactionToken && AttemptIndex == Other.AttemptIndex;
		}
		friend uint32 GetTypeHash(const FBiomeOperationKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.TransactionToken), GetTypeHash(Key.AttemptIndex));
		}
	};

	struct FBiomePreparedTransaction
	{
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Artifacts;
		TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> DynamicBounds;
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> CompactCoverage;
		TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> FamilyDressing;
		TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> GroundFields;
		FString WorldTierRoot;
		TArray<FAcBiomeSpeciesBinding> SpeciesBindings;
		TObjectPtr<UAcBiomeProfileAsset> Profile = nullptr;
		TSharedPtr<FStreamableHandle> LoadHandle;
		/** Restored species: the pinned runtime meshes; the commit hands them to the domain. */
		TSharedPtr<const FAcBiomeRuntimeMeshPins> RuntimeMeshPins;
		FString ProviderCandidateIdentity;
		/** Non-empty when unbound emitted species were dropped; published to crash context on Commit. */
		FString UnboundSpeciesCrashSummary;
		uint64 CatalogEpoch = 0;
		uint64 Generation = 0;
		uint64 Identity = 0;
		EAcBiomeDressingQuality Quality = EAcBiomeDressingQuality::High;
		bool bClassic = false;
		bool bMesoProfileEnabled = false;
		bool bRemasteredOnlyAdmitted = false;
	};

	struct FBiomeTransactionQualityLatch
	{
		EAcBiomeDressingQuality Capture(uint64 TransactionToken)
		{
			if (Token != TransactionToken)
			{
				Token = TransactionToken;
				Quality = UMattekarPlayerSettings::Get()->GetBiomeDressingQuality();
			}
			return Quality;
		}

		void Reset()
		{
			Token = 0;
			Quality = EAcBiomeDressingQuality::High;
		}

		uint64 Token = 0;
		EAcBiomeDressingQuality Quality = EAcBiomeDressingQuality::High;
	};

	TSharedRef<const FMattekarRenditionPreparedHandle> MakeBiomeHandle(uint64 Identity)
	{
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Identity;
		Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
		return Handle;
	}

	FMattekarRenditionRequestVector CurrentRenditionRequest()
	{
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
		return Request;
	}

	// The Local Restored bundle names retail Setups the runtime builds from the Local bound-mesh
	// corpus (issue #1682): no profile, no object paths, one Setup per species.
	bool IsRuntimeSpeciesBundle(const FMattekarBiomePresentationResolution& Resolution)
	{
		if (Resolution.Species.IsEmpty() || !Resolution.ProfileDefinitionPath.IsEmpty())
		{
			return false;
		}
		for (const FMattekarBiomeSpeciesResolution& Species : Resolution.Species)
		{
			if (Species.SetupId == 0 || Species.SpeciesKey.IsEmpty() ||
				Species.CandidateIdentity.IsEmpty() || !Species.MeshPath.IsEmpty())
			{
				return false;
			}
		}
		return true;
	}

	bool BuildAuthoredBundleObjectPaths(
		const FMattekarBiomePresentationResolution& Resolution,
		TArray<FSoftObjectPath>& OutPaths)
	{
		OutPaths.Reset();
		if (Resolution.Species.IsEmpty() || Resolution.ProfileDefinitionPath.IsEmpty())
		{
			return false;
		}
		OutPaths.Add(FSoftObjectPath(Resolution.ProfileDefinitionPath));
		for (const FMattekarBiomeSpeciesResolution& Species : Resolution.Species)
		{
			if (Species.SpeciesKey.IsEmpty() || Species.MeshPath.IsEmpty() ||
				Species.MaterialPath.IsEmpty() || Species.CandidateIdentity.IsEmpty())
			{
				OutPaths.Reset();
				return false;
			}
			OutPaths.AddUnique(FSoftObjectPath(Species.MeshPath));
			for (const FString& Alternate : Species.AlternateMeshPaths)
			{
				OutPaths.AddUnique(FSoftObjectPath(Alternate));
			}
			OutPaths.AddUnique(FSoftObjectPath(Species.MaterialPath));
		}
		return true;
	}
}

static double BiomeCyclesToMs(uint64 From, uint64 To)
{
	return From != 0 && To >= From ? FPlatformTime::ToMilliseconds64(To - From) : -1.0;
}

// queued = waiting for a pool thread; read = artifact read and parse; load = object load or
// runtime species meshes. -1 marks a stage the operation has not reached.
static FString DescribeBiomePrepareTiming(const FBiomePrepareOperation& Operation)
{
	const uint64 Now = FPlatformTime::Cycles64();
	const uint64 ReadStarted = Operation.ReadState->ReadStartedCycles.Load();
	const uint64 ReadFinished = Operation.ReadState->ReadFinishedCycles.Load();
	return FString::Printf(
		TEXT("stage=%s total_ms=%.0f queued_ms=%.0f read_ms=%.0f load_ms=%.0f"),
		Operation.Stage, BiomeCyclesToMs(Operation.StartedCycles, Now),
		BiomeCyclesToMs(Operation.StartedCycles, ReadStarted != 0 ? ReadStarted : Now),
		BiomeCyclesToMs(ReadStarted, ReadFinished != 0 ? ReadFinished : Now),
		BiomeCyclesToMs(Operation.LoadStartedCycles, Now));
}

class FAcBiomeRenditionParticipant final
	: public IMattekarRenditionParticipant,
	  public TSharedFromThis<FAcBiomeRenditionParticipant>
{
public:
	explicit FAcBiomeRenditionParticipant(UAcBiomeDressingDomain& InOwner) : Owner(&InOwner) {}

	~FAcBiomeRenditionParticipant() override
	{
		CancelAll();
	}

	void CancelAll()
	{
		for (TPair<FBiomeOperationKey, TSharedPtr<FBiomePrepareOperation>>& Pair : Operations)
		{
			if (Pair.Value)
			{
				Pair.Value->ReadState->bCancelled.Store(true);
				if (Pair.Value->LoadHandle)
				{
					Pair.Value->LoadHandle->CancelHandle();
					Pair.Value->LoadHandle.Reset();
				}
			}
		}
		Operations.Reset();
		// Dropping a prepared Restored transaction releases its runtime mesh pins.
		Prepared.Reset();
		QualityLatch.Reset();
		if (RuntimePollHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(RuntimePollHandle);
			RuntimePollHandle.Reset();
		}
	}

	FName GetParticipantId() const override { return TEXT("environment.biome_dressing"); }

	uint8 GetFamilyMask() const override
	{
		return 1u << static_cast<uint8>(EMattekarRenditionFamily::Environment);
	}

	void GetResidentKeys(TArray<uint64>& OutKeys) const override
	{
		OutKeys.Reset();
		if (const UAcBiomeDressingDomain* Domain = Owner.Get())
		{
			TSet<uint32> Landblocks;
			Domain->CollectResidentLandblocks(Landblocks);
			Domain->RemoveUncoveredLandblocks(Landblocks);
			for (uint32 Landblock : Landblocks)
			{
				OutKeys.Add(Landblock);
			}
			OutKeys.Sort();
		}
	}

	bool CaptureContinuity(TArray<uint8>& OutBytes) const override
	{
		const UAcBiomeDressingDomain* Domain = Owner.Get();
		return Domain != nullptr && Domain->CaptureRenditionContinuity(OutBytes);
	}

	void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) override
	{
		UAcBiomeDressingDomain* Domain = Owner.Get();
		if (Domain == nullptr ||
			Context.ResidentKeys.Num() > FMattekarRenditionP1Limits::MaxResidentKeysPerParticipant ||
			Operations.Num() + Prepared.Num() >=
				FMattekarRenditionP1Limits::MaxTerminalCallbacksPerTransaction)
		{
			Failed(TEXT("BiomePrepareBoundedFailure"));
			return;
		}

		const EMattekarRenditionChoiceV1 Choice =
			Context.ProposedEffective.Get(EMattekarRenditionFamily::Environment);
		uint64 Identity = HashCombineFast(Context.CatalogEpoch, Context.TransactionToken);
		Identity = HashCombineFast(Identity, static_cast<uint64>(Choice));
		const EAcBiomeDressingQuality Quality =
			QualityLatch.Capture(Context.TransactionToken);
		if (Quality == EAcBiomeDressingQuality::Off)
		{
			// Off is a clear-only transaction. It must remain available even when Base
			// Classic-none or Local provider content is absent or quarantined.
			FBiomePreparedTransaction Transaction;
			Transaction.Identity = Identity;
			Transaction.Quality = Quality;
			Transaction.bClassic = true;
			Prepared.Add(Context.TransactionToken, MoveTemp(Transaction));
			Ready(MakeBiomeHandle(Identity));
			return;
		}
		if (Domain->RenditionSubsystem == nullptr || Domain->StreamableManager == nullptr)
		{
			Failed(TEXT("BiomePrepareBoundedFailure"));
			return;
		}
		TArray<uint8> TargetKey;
		FMattekarBiomePresentationResolution Resolution;
		if (!Domain->RenditionSubsystem->GetUniqueBiomePresentationTarget(TargetKey) ||
			!Domain->RenditionSubsystem->ResolveBiomePresentation(
				TargetKey, Context.ProposedEffective, Resolution) ||
			Resolution.CatalogEpoch != Context.CatalogEpoch ||
			Resolution.EffectiveRendition != Choice)
		{
			Failed(TEXT("BiomeProviderUnavailable"));
			return;
		}
		if (Choice == EMattekarRenditionChoiceV1::Classic)
		{
			if (Resolution.ProviderRole != EMattekarRenditionPackRole::Base ||
				Resolution.ProfileDefinitionPath.IsEmpty() || !Resolution.Species.IsEmpty())
			{
				Failed(TEXT("BiomeClassicNoneInvalid"));
				return;
			}
			TSharedRef<FBiomePrepareOperation> Operation = MakeShared<FBiomePrepareOperation>();
			Operation->Context = Context;
			Operation->Quality = Quality;
			Operation->Resolution = MoveTemp(Resolution);
			Operation->ObjectPaths.Add(
				FSoftObjectPath(Operation->Resolution.ProfileDefinitionPath));
			Identity = HashCombineFast(Identity,
				static_cast<uint64>(GetTypeHash(Operation->Resolution.ProviderCandidateId)));
			Operation->Identity = Identity;
			Operation->Ready = MoveTemp(Ready);
			Operation->Failed = MoveTemp(Failed);
			const FBiomeOperationKey OperationKey{
				Context.TransactionToken, Context.AttemptIndex};
			Operations.Add(OperationKey, Operation);
			BeginObjectLoad(OperationKey, Operation, true, FString());
			return;
		}

		const bool bRuntimeSpecies = IsRuntimeSpeciesBundle(Resolution);
		if (bRuntimeSpecies && !RequestRuntimeSpeciesMeshes(*Domain, Resolution))
		{
			Failed(TEXT("BiomeRuntimeMeshUnavailable"));
			return;
		}
		TArray<FString> RelativeNames;
		TArray<uint64> ExpectedSizes;
		const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
		TArray<const TCHAR*> ArtifactNames(BiomeArtifactNames, UE_ARRAY_COUNT(BiomeArtifactNames));
		if (bRuntimeSpecies)
		{
			ArtifactNames.Add(BiomeSpeciesBindingsName);
		}
		for (const TCHAR* Name : ArtifactNames)
		{
			const FString Relative = FString(TEXT("AcAssets/")) + Name;
			const FMattekarLocalLooseArtifactSnapshot* Artifact = Snapshot.FindLooseArtifact(Relative);
			if (Artifact == nullptr || AcUtil::AcLooseArtifactPath(Name).IsEmpty())
			{
				Failed(TEXT("BiomeArtifactNotAdmitted"));
				return;
			}
			RelativeNames.Add(Relative);
			ExpectedSizes.Add(Artifact->Bytes);
		}
		TSharedRef<FBiomePrepareOperation> Operation = MakeShared<FBiomePrepareOperation>();
		Operation->WorldTierRoot = AcWorldSet::GetTierRoot();
		Operation->Context = Context;
		Operation->Quality = Quality;
		Operation->Resolution = MoveTemp(Resolution);
		Operation->bRuntimeSpecies = bRuntimeSpecies;
		if (!Operation->Resolution.Species.IsEmpty())
		{
			if (!bRuntimeSpecies &&
				!BuildAuthoredBundleObjectPaths(Operation->Resolution, Operation->ObjectPaths))
			{
				Failed(TEXT("BiomeBundleObjectInvalid"));
				return;
			}
		}
		else
		{
			Operation->ObjectPaths = {
				FSoftObjectPath(Operation->Resolution.ProfileDefinitionPath),
				FSoftObjectPath(Operation->Resolution.MicroMeshPath),
				FSoftObjectPath(Operation->Resolution.MicroMaterialPath),
				FSoftObjectPath(Operation->Resolution.MesoMeshPath),
				FSoftObjectPath(Operation->Resolution.MesoMaterialPath),
			};
		}
		Identity = HashCombineFast(Identity,
			static_cast<uint64>(GetTypeHash(Operation->Resolution.ProviderCandidateId)));
		Operation->Identity = Identity;
		Operation->Ready = MoveTemp(Ready);
		Operation->Failed = MoveTemp(Failed);
		const FBiomeOperationKey OperationKey{
			Context.TransactionToken, Context.AttemptIndex};
		Operations.Add(OperationKey, Operation);

		LaunchArtifactRead(OperationKey, Operation, Snapshot, MoveTemp(RelativeNames), MoveTemp(ExpectedSizes));
	}

	bool RebaseContinuity(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) override
	{
		const FBiomePreparedTransaction* Transaction = Prepared.Find(Context.TransactionToken);
		// Prepared providers own artifacts and bindings, never the old generation's
		// actors or meso state. Every commit clears those and realizes current residency
		// on later ticks, so streaming progress and bridge loss are compatible here.
		// The coordinator guards the transaction/catalog epoch; retain handle ownership.
		return Owner.IsValid() && Transaction &&
			Transaction->Identity == Handle.PayloadIdentity;
	}

	void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) override
	{
		FBiomePreparedTransaction Transaction;
		UAcBiomeDressingDomain* Domain = Owner.Get();
		if (Domain == nullptr ||
			!Prepared.RemoveAndCopyValue(Context.TransactionToken, Transaction) ||
			Transaction.Identity != Handle.PayloadIdentity)
		{
			return;
		}
		if (Transaction.Quality == EAcBiomeDressingQuality::Off)
		{
			// Off owns no resolved provider state. In particular, a Classic-none
			// transaction must not republish its profile after clearing the domain.
			Domain->ClearResolvedCandidate();
			Domain->SetBiomeDressingQuality(EAcBiomeDressingQuality::Off);
			QualityLatch.Reset();
			return;
		}
		if (Transaction.bClassic)
		{
			Domain->ClearResolvedCandidate();
			Domain->ProfileAsset = Transaction.Profile;
			Domain->ProviderCandidateIdentity = MoveTemp(Transaction.ProviderCandidateIdentity);
			Domain->CatalogEpoch = Transaction.CatalogEpoch;
			Domain->bMesoProfileEnabled = false;
			Domain->bRemasteredOnlyAdmitted = false;
			Domain->SetBiomeDressingQuality(Transaction.Quality);
			QualityLatch.Reset();
			return;
		}
		const bool bDomainConfigChanged =
			Domain->WorldTierRoot != Transaction.WorldTierRoot ||
			Domain->bMesoProfileEnabled != Transaction.bMesoProfileEnabled ||
			Domain->bRemasteredOnlyAdmitted != Transaction.bRemasteredOnlyAdmitted;
		if (bDomainConfigChanged)
		{
			Domain->WorldTierRoot = Transaction.WorldTierRoot;
			Domain->bMesoProfileEnabled = Transaction.bMesoProfileEnabled;
			Domain->bRemasteredOnlyAdmitted = Transaction.bRemasteredOnlyAdmitted;
			Domain->DestroyAll();
			Domain->ResetMesoState();
		}
		FString Error;
		const bool bCommitted = Domain->CommitPreparedArtifact(
				MoveTemp(Transaction.Artifacts), Transaction.DynamicBounds,
				Transaction.CompactCoverage, Transaction.FamilyDressing,
				Transaction.SpeciesBindings, Transaction.Generation,
				Transaction.ProviderCandidateIdentity, Error);
		checkf(bCommitted, TEXT("prevalidated biome Commit must not fail: %s"), *Error);
		Domain->SetGroundFields(MoveTemp(Transaction.GroundFields));
		Domain->WorldTierRoot = MoveTemp(Transaction.WorldTierRoot);
		// The committed candidate owns its runtime mesh pins; replacing it releases the old ones.
		Domain->RuntimeSpeciesPins = MoveTemp(Transaction.RuntimeMeshPins);
		Domain->ProfileAsset = Transaction.Profile;
		Domain->bMesoProfileEnabled = Transaction.bMesoProfileEnabled;
		Domain->bRemasteredOnlyAdmitted = Transaction.bRemasteredOnlyAdmitted;
		Domain->CatalogEpoch = Transaction.CatalogEpoch;
		Domain->SetBiomeDressingQuality(Transaction.Quality);
		FGenericCrashContext::SetGameData(
			TEXT("Mattekar.BiomeUnboundSpecies"), Transaction.UnboundSpeciesCrashSummary);
		QualityLatch.Reset();
	}

	void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override
	{
		const FBiomeOperationKey OperationKey{
			Context.TransactionToken, Context.AttemptIndex};
		TSharedPtr<FBiomePrepareOperation> Operation;
		if (Operations.RemoveAndCopyValue(OperationKey, Operation) && Operation)
		{
			UE_LOG(LogAcWorldStream, Display, TEXT("Biome prepare aborted while pending: %s"),
				*DescribeBiomePrepareTiming(*Operation));
			Operation->ReadState->bCancelled.Store(true);
			if (Operation->LoadHandle)
			{
				Operation->LoadHandle->CancelHandle();
				Operation->LoadHandle.Reset();
			}
		}
		// Dropping a prepared Restored transaction releases its runtime mesh pins.
		Prepared.Remove(Context.TransactionToken);
		Acknowledge();
	}

private:
	friend class FAcBiomeRuntimeSpeciesLifecycleTest;
	friend class FAcBiomeStreamingContinuityTest;
	friend class FAcBiomeQualitySwapContinuityTest;
	friend class FAcBiomePrepareLoadHandleThreadSafetyTest;
	friend class FAcBiomeUnboundSpeciesDroppedTest;

	// Queue every Restored species Setup on the setup-mesh cache; false when the cache cannot
	// build one (no corpus, or a terminal failure such as an unsupported Setup).
	static bool RequestRuntimeSpeciesMeshes(
		UAcBiomeDressingDomain& Domain, const FMattekarBiomePresentationResolution& Resolution)
	{
		UAcRuntimeContentCacheDomain* Cache = Domain.RuntimeSetupCache;
		if (Cache == nullptr || !Cache->IsRequestRouteAvailable())
		{
			UE_LOG(LogAcWorldStream, Warning,
				TEXT("Restored biome species need the runtime setup-mesh corpus, which is not mounted"));
			return false;
		}
		for (const FMattekarBiomeSpeciesResolution& Species : Resolution.Species)
		{
			EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
			FString Error;
			if (!Cache->RequestBoundStaticMesh(Species.SetupId) &&
				Cache->GetRequestFailure(Species.SetupId, 0, Failure, Error))
			{
				UE_LOG(LogAcWorldStream, Warning,
					TEXT("Restored biome species %s Setup 0x%08X cannot be built: %s"),
					*Species.SpeciesKey, Species.SetupId, *Error);
				return false;
			}
		}
		return true;
	}

	void EnsureRuntimePoll()
	{
		if (RuntimePollHandle.IsValid())
		{
			return;
		}
		// The setup-mesh cache commits on the bridge subsystem's provider prefix, which runs
		// every frame even before the client connects; the biome domain itself only ticks with a
		// bridge frame, so the wait is driven by the core ticker instead.
		TWeakPtr<FAcBiomeRenditionParticipant> WeakThis = AsShared();
		RuntimePollHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([WeakThis](float) -> bool
			{
				const TSharedPtr<FAcBiomeRenditionParticipant> Participant = WeakThis.Pin();
				if (!Participant.IsValid())
				{
					return false;
				}
				const bool bWaiting = Participant->PollRuntimeSpecies();
				if (!bWaiting)
				{
					Participant->RuntimePollHandle.Reset();
				}
				return bWaiting;
			}));
	}

	/** Advance every operation waiting on runtime species meshes; true while one still waits. */
	bool PollRuntimeSpecies()
	{
		TArray<FBiomeOperationKey> Keys;
		Operations.GetKeys(Keys);
		bool bWaiting = false;
		for (const FBiomeOperationKey& Key : Keys)
		{
			bWaiting |= AdvanceRuntimeSpecies(Key);
		}
		return bWaiting;
	}

	// Once every species mesh is resident in the same game-thread turn, validate and pin them
	// and publish the prepared transaction. A mesh that is not resident yet is requested again
	// (the request coalesces while it is queued, and re-queues a mesh evicted while it waited).
	// Returns true while the operation still waits.
	bool AdvanceRuntimeSpecies(FBiomeOperationKey OperationKey)
	{
		const TSharedPtr<FBiomePrepareOperation> Operation = Operations.FindRef(OperationKey);
		if (!Operation || Operation->ReadState->bCancelled.Load() || !Operation->bAwaitingRuntimeMeshes)
		{
			return false;
		}
		UAcBiomeDressingDomain* Domain = Owner.Get();
		UAcRuntimeContentCacheDomain* Cache = Domain ? Domain->RuntimeSetupCache.Get() : nullptr;
		if (Cache == nullptr || !Cache->IsRequestRouteAvailable())
		{
			Operations.Remove(OperationKey);
			Operation->Failed(TEXT("BiomeRuntimeMeshUnavailable"));
			return false;
		}
		TArray<UStaticMesh*> Meshes;
		bool bWaiting = false;
		for (const FMattekarBiomeSpeciesResolution& Species : Operation->Resolution.Species)
		{
			UStaticMesh* Mesh = Cache->FindBoundStaticMesh(Species.SetupId);
			EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
			FString Error;
			if (Mesh == nullptr && !Cache->RequestBoundStaticMesh(Species.SetupId) &&
				Cache->GetRequestFailure(Species.SetupId, 0, Failure, Error))
			{
				UE_LOG(LogAcWorldStream, Warning,
					TEXT("Restored biome species %s Setup 0x%08X failed to build: %s"),
					*Species.SpeciesKey, Species.SetupId, *Error);
				Operations.Remove(OperationKey);
				Operation->Failed(TEXT("BiomeRuntimeMeshUnavailable"));
				return false;
			}
			bWaiting |= Mesh == nullptr;
			Meshes.Add(Mesh);
		}
		if (bWaiting)
		{
			return true;
		}
		Operations.Remove(OperationKey);
		CompleteRuntimeSpecies(*Operation, *Domain, *Cache, Meshes);
		return false;
	}

	void CompleteRuntimeSpecies(
		FBiomePrepareOperation& Operation, UAcBiomeDressingDomain& Domain,
		UAcRuntimeContentCacheDomain& Cache, const TArray<UStaticMesh*>& Meshes)
	{
		FBiomePreparedTransaction Transaction = MakeSpeciesTransaction(Operation);
		TArray<FString> BoundSpeciesKeys;
		for (int32 Index = 0; Index < Operation.Resolution.Species.Num(); ++Index)
		{
			const FMattekarBiomeSpeciesResolution& Species = Operation.Resolution.Species[Index];
			const FAcBiomeRuntimeSpeciesRow* Row = Operation.RuntimeRows.Find(Species.SpeciesKey);
			FString Rejected;
			if (Row == nullptr || Row->SetupId != Species.SetupId ||
				!AcIsCertifiedBiomeRuntimeMesh(*Meshes[Index], Rejected))
			{
				UE_LOG(LogAcWorldStream, Warning,
					TEXT("Restored biome species %s Setup 0x%08X is not certified dressing: %s"),
					*Species.SpeciesKey, Species.SetupId, Row == nullptr
						? TEXT("the Local bindings do not name it")
						: Row->SetupId != Species.SetupId
						? TEXT("the Local bindings name another Setup")
						: *FString::Printf(TEXT("section master %s is not a runtime surface"), *Rejected));
				Operation.Failed(TEXT("BiomeBundleObjectInvalid"));
				return;
			}
			BoundSpeciesKeys.Add(Species.SpeciesKey);
			FAcBiomeSpeciesBinding& Binding = Transaction.SpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = Species.SpeciesKey;
			Binding.Mesh = Meshes[Index];
			// The runtime mesh draws with its own section materials.
			Binding.Material = nullptr;
			Binding.MeshCandidateIdentity = Species.CandidateIdentity;
			Binding.MaterialCandidateIdentity =
				Species.CandidateIdentity + TEXT(":runtime-setup-material");
			Binding.LodPolicy = Row->LodPolicy;
			Binding.bCastShadow = Row->bCastShadow;
		}
		// Omissions belong to this Restored composition. They satisfy coverage explicitly,
		// but carry no mesh, consume no cache pin, and are filtered before placement ranking.
		for (const TPair<FString, FAcBiomeRuntimeSpeciesRow>& Row : Operation.RuntimeRows)
		{
			if (!Row.Value.bOmitted)
			{
				continue;
			}
			BoundSpeciesKeys.Add(Row.Key);
			FAcBiomeSpeciesBinding& Binding = Transaction.SpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = Row.Key;
			Binding.bOmitted = true;
			Binding.MeshCandidateIdentity = Operation.Resolution.ProviderCandidateId + TEXT(":omitted:") + Row.Key;
			Binding.MaterialCandidateIdentity = Binding.MeshCandidateIdentity;
			Binding.LodPolicy = TEXT("omitted");
		}
		// Pin every mesh in this same turn so none can be evicted before the commit. A failed
		// prepare drops the transaction, which releases the pins.
		TArray<uint32> Pinned;
		bool bPinned = true;
		for (int32 Index = 0; Index < Meshes.Num(); ++Index)
		{
			const uint32 SetupId = Operation.Resolution.Species[Index].SetupId;
			UStaticMesh* PinnedMesh = Cache.AcquireBoundStaticMesh(SetupId);
			if (PinnedMesh != nullptr)
			{
				Pinned.Add(SetupId);
			}
			bPinned &= PinnedMesh == Meshes[Index];
		}
		Transaction.RuntimeMeshPins = MakeShared<FAcBiomeRuntimeMeshPins>(Cache, MoveTemp(Pinned));
		if (!bPinned)
		{
			Operation.Failed(TEXT("BiomeRuntimeMeshUnavailable"));
			return;
		}
		PublishSpeciesTransaction(Operation, Domain, BoundSpeciesKeys, MoveTemp(Transaction));
	}

	// The prepared state every species transaction shares; the caller adds the bindings.
	static FBiomePreparedTransaction MakeSpeciesTransaction(FBiomePrepareOperation& Operation)
	{
		FBiomePreparedTransaction Transaction;
		Transaction.LoadHandle = MoveTemp(Operation.LoadHandle);
		Transaction.ProviderCandidateIdentity = Operation.Resolution.ProviderCandidateId;
		Transaction.CatalogEpoch = Operation.Resolution.CatalogEpoch;
		Transaction.Generation = Operation.Context.ProposedGeneration;
		Transaction.Identity = Operation.Identity;
		Transaction.Quality = Operation.Quality;
		// Density is a property of the player's requested profile: a Remastered request that
		// resolves downward to the Restored species still admits Meso.
		Transaction.bMesoProfileEnabled =
			Operation.Context.Request.Get(EMattekarRenditionFamily::Environment) ==
			EMattekarRenditionChoiceV1::Remastered;
		Transaction.bRemasteredOnlyAdmitted =
			Operation.Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Remastered;
		return Transaction;
	}

	// Validate a species transaction against the prepared artifacts, then publish it as prepared.
	void PublishSpeciesTransaction(
		FBiomePrepareOperation& Operation, const UAcBiomeDressingDomain& Domain,
		const TArray<FString>& BoundSpeciesKeys, FBiomePreparedTransaction&& Transaction)
	{
		FString CoverageError;
		FAcBiomeUnboundSpeciesSummary UnboundSummary;
		if (!Operation.Artifacts->GetDressing()->ValidateSpeciesCoverage(
				BoundSpeciesKeys,
				Transaction.bRemasteredOnlyAdmitted,
				FAcBiomeDressingArtifact::P2MaximumProviderCoverageLandblocks,
				FAcBiomeDressingArtifact::P2MaximumProviderCoveragePlacements,
				CoverageError,
				&UnboundSummary))
		{
			UE_LOG(LogAcWorldStream, Warning,
				TEXT("Biome provider coverage prepare failed: %s"), *CoverageError);
			Operation.Failed(CoverageError.Contains(TEXT("budget"))
				? TEXT("BiomeCoverageBudgetExceeded")
				: TEXT("BiomeSpeciesCoverageIncomplete"));
			return;
		}
		if (UnboundSummary.DroppedPlacementCount > 0)
		{
			TArray<FString> UnboundKeys;
			UnboundSummary.PlacementCountsBySpecies.GetKeys(UnboundKeys);
			UnboundKeys.Sort();
			constexpr int32 MaxListedSpecies = 8;
			FString Listed;
			for (int32 Index = 0; Index < UnboundKeys.Num(); ++Index)
			{
				const FString& SpeciesKey = UnboundKeys[Index];
				FAcBiomeSpeciesBinding& Binding = Transaction.SpeciesBindings.AddDefaulted_GetRef();
				Binding.SpeciesKey = SpeciesKey;
				Binding.bOmitted = true;
				Binding.MeshCandidateIdentity =
					Transaction.ProviderCandidateIdentity + TEXT(":unbound:") + SpeciesKey;
				Binding.MaterialCandidateIdentity = Binding.MeshCandidateIdentity;
				Binding.LodPolicy = TEXT("unbound");
				if (Index < MaxListedSpecies)
				{
					if (!Listed.IsEmpty())
					{
						Listed += TEXT(", ");
					}
					Listed += FString::Printf(TEXT("%s (%d)"),
						*SpeciesKey, UnboundSummary.PlacementCountsBySpecies[SpeciesKey]);
				}
			}
			if (UnboundKeys.Num() > MaxListedSpecies)
			{
				Listed += FString::Printf(TEXT(", +%d more"), UnboundKeys.Num() - MaxListedSpecies);
			}
			Transaction.UnboundSpeciesCrashSummary = FString::Printf(
				TEXT("%d species, %d/%d placements: %s"),
				UnboundKeys.Num(),
				UnboundSummary.DroppedPlacementCount,
				UnboundSummary.AdmittedPlacementCount,
				*Listed);
			UE_LOG(LogAcWorldStream, Warning,
				TEXT("Biome provider dropped %d/%d placements across %d unbound species (%s); ")
				TEXT("regenerate Local biome artifacts if recipes changed"),
				UnboundSummary.DroppedPlacementCount,
				UnboundSummary.AdmittedPlacementCount,
				UnboundKeys.Num(),
				*Listed);
		}
		Transaction.Artifacts = MoveTemp(Operation.Artifacts);
		Transaction.DynamicBounds = MoveTemp(Operation.DynamicBounds);
		Transaction.CompactCoverage = MoveTemp(Operation.CompactCoverage);
		Transaction.FamilyDressing = MoveTemp(Operation.FamilyDressing);
		Transaction.GroundFields = MoveTemp(Operation.GroundFields);
		Transaction.WorldTierRoot = MoveTemp(Operation.WorldTierRoot);
		FString ValidationError;
		if (!Domain.ValidatePreparedArtifact(
				Transaction.Artifacts, Transaction.DynamicBounds,
				Transaction.SpeciesBindings, Transaction.Generation, ValidationError))
		{
			UE_LOG(LogAcWorldStream, Warning,
				TEXT("Biome provider bundle prepare failed: %s"), *ValidationError);
			Operation.Failed(TEXT("BiomeArtifactBundleInvalid"));
			return;
		}
		Prepared.Add(Operation.Context.TransactionToken, MoveTemp(Transaction));
		UE_LOG(LogAcWorldStream, Display, TEXT("Biome prepare ready: %s"),
			*DescribeBiomePrepareTiming(Operation));
		Operation.Ready(MakeBiomeHandle(Operation.Identity));
	}

	TFuture<void> LaunchArtifactRead(
		FBiomeOperationKey OperationKey,
		const TSharedRef<FBiomePrepareOperation>& Operation,
		FMattekarLocalBootstrapSnapshot Snapshot,
		TArray<FString> RelativeNames,
		TArray<uint64> ExpectedSizes)
	{
		TWeakPtr<FAcBiomeRenditionParticipant> WeakThis = AsShared();
		const TSharedRef<FBiomeArtifactReadState, ESPMode::ThreadSafe> ReadState = Operation->ReadState;
		FString WorldTierRoot = Operation->WorldTierRoot;
		const bool bOperationRuntimeSpecies = Operation->bRuntimeSpecies;
#if WITH_DEV_AUTOMATION_TESTS
		TFunction<void()> BeforeUnwind = OnArtifactReadWorkerBeforeUnwindForTesting;
#endif
		return Async(EAsyncExecution::ThreadPool,
			[WeakThis, ReadState, OperationKey, Snapshot = MoveTemp(Snapshot),
			 RelativeNames = MoveTemp(RelativeNames), ExpectedSizes = MoveTemp(ExpectedSizes),
			 WorldTierRoot = MoveTemp(WorldTierRoot), bOperationRuntimeSpecies
#if WITH_DEV_AUTOMATION_TESTS
			 , BeforeUnwind = MoveTemp(BeforeUnwind)
#endif
			]() mutable
		{
			ReadState->ReadStartedCycles.Store(FPlatformTime::Cycles64());
			TArray<TArray<uint8>> Bytes;
			Bytes.SetNum(RelativeNames.Num());
			FBiomeArtifactReadResult Result;
			Result.bLoaded = !RelativeNames.IsEmpty();
			for (int32 Index = 0; Index < RelativeNames.Num(); ++Index)
			{
				if (ReadState->bCancelled.Load() ||
					!FMattekarContentBootstrap::LoadLooseArtifact(
						Snapshot, *RelativeNames[Index], ExpectedSizes[Index], Bytes[Index], Result.Error))
				{
					Result.bLoaded = false;
					break;
				}
			}
			if (Result.bLoaded && !ReadState->bCancelled.Load())
			{
				Result.DynamicBounds = FAcBiomeDynamicBoundsArtifact::Parse(Bytes[0], Result.Error);
				if (Result.DynamicBounds)
				{
					Result.Artifacts = FAcBiomePreparedArtifacts::Parse(Bytes[1], Bytes[2], Result.Error);
				}
				if (Result.Artifacts && !ReadState->bCancelled.Load())
				{
					AcWorldSet::FBiomeTiers Tiers = AcWorldSet::LoadBiomeTiers(WorldTierRoot);
					Result.CompactCoverage = MoveTemp(Tiers.Coverage);
					Result.FamilyDressing = MoveTemp(Tiers.Dressing);
					Result.GroundFields = MoveTemp(Tiers.Fields);
				}
				Result.bLoaded = Result.DynamicBounds.IsValid() && Result.Artifacts.IsValid();
				if (Result.bLoaded && bOperationRuntimeSpecies)
				{
					Result.bLoaded = AcParseBiomeRuntimeSpeciesBindings(
						Bytes.Last(), Result.RuntimeRows, Result.Error);
				}
			}
			ReadState->ReadFinishedCycles.Store(FPlatformTime::Cycles64());
			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, ReadState, OperationKey, Result = MoveTemp(Result)]() mutable
			{
				if (TSharedPtr<FAcBiomeRenditionParticipant> Participant = WeakThis.Pin())
				{
					Participant->FinishArtifactRead(OperationKey, ReadState, MoveTemp(Result));
				}
			});
#if WITH_DEV_AUTOMATION_TESTS
			if (BeforeUnwind)
			{
				BeforeUnwind();
			}
#endif
		});
	}

	void FinishArtifactRead(
		FBiomeOperationKey OperationKey,
		const TSharedRef<FBiomeArtifactReadState, ESPMode::ThreadSafe>& ReadState,
		FBiomeArtifactReadResult&& Result)
	{
		check(IsInGameThread());
		const TSharedPtr<FBiomePrepareOperation>* Current = Operations.Find(OperationKey);
		if (Current == nullptr || !Current->IsValid() ||
			&(*Current)->ReadState.Get() != &ReadState.Get() ||
			ReadState->bCancelled.Load())
		{
			return;
		}
		const TSharedRef<FBiomePrepareOperation> Operation = Current->ToSharedRef();
		Operation->Artifacts = MoveTemp(Result.Artifacts);
		Operation->DynamicBounds = MoveTemp(Result.DynamicBounds);
		Operation->CompactCoverage = MoveTemp(Result.CompactCoverage);
		Operation->FamilyDressing = MoveTemp(Result.FamilyDressing);
		Operation->GroundFields = MoveTemp(Result.GroundFields);
		Operation->RuntimeRows = MoveTemp(Result.RuntimeRows);
		BeginObjectLoad(OperationKey, Operation, Result.bLoaded, Result.Error);
	}

	void BeginObjectLoad(
		FBiomeOperationKey OperationKey,
		const TSharedRef<FBiomePrepareOperation>& Operation,
		bool bArtifactsLoaded,
		const FString& Error)
	{
		check(IsInGameThread());
		const TSharedPtr<FBiomePrepareOperation>* Current = Operations.Find(OperationKey);
		if (Current == nullptr || Current->Get() != &Operation.Get() ||
			Operation->ReadState->bCancelled.Load())
		{
			return;
		}
		if (!bArtifactsLoaded)
		{
			TFunction<void(FName)> Failed = MoveTemp(Operation->Failed);
			Operations.Remove(OperationKey);
			UE_LOG(LogAcWorldStream, Warning, TEXT("Biome artifact prepare failed: %s"),
				Error.IsEmpty() ? TEXT("artifact read failed") : *Error);
			Failed(TEXT("BiomeArtifactInvalid"));
			return;
		}
		UAcBiomeDressingDomain* Domain = Owner.Get();
		if (Domain == nullptr || Domain->StreamableManager == nullptr)
		{
			TFunction<void(FName)> Failed = MoveTemp(Operation->Failed);
			Operations.Remove(OperationKey);
			Failed(TEXT("BiomeOwnerUnavailable"));
			return;
		}
		Operation->LoadStartedCycles = FPlatformTime::Cycles64();
		if (Operation->bRuntimeSpecies)
		{
			// The species meshes come from the setup-mesh cache, not the streamable manager.
			Operation->Stage = TEXT("RuntimeSpeciesMeshes");
			Operation->bAwaitingRuntimeMeshes = true;
			if (AdvanceRuntimeSpecies(OperationKey))
			{
				EnsureRuntimePoll();
			}
			return;
		}
		Operation->Stage = TEXT("ObjectLoad");
		TWeakPtr<FAcBiomeRenditionParticipant> WeakThis = AsShared();
		// The prepare runs against the transaction deadline: load ahead of bulk world
		// streaming, which can queue hundreds of packages at startup (#3971).
		Operation->LoadHandle = Domain->StreamableManager->RequestAsyncLoad(
			Operation->ObjectPaths,
			FStreamableDelegate::CreateLambda([WeakThis, OperationKey]()
			{
				if (TSharedPtr<FAcBiomeRenditionParticipant> Participant = WeakThis.Pin())
				{
					Participant->CompleteObjectLoad(OperationKey);
				}
			}),
			FStreamableManager::AsyncLoadHighPriority);
		if (!Operation->LoadHandle)
		{
			TFunction<void(FName)> Failed = MoveTemp(Operation->Failed);
			Operations.Remove(OperationKey);
			Failed(TEXT("BiomeAsyncLoadNotStarted"));
		}
	}

	void CompleteObjectLoad(FBiomeOperationKey OperationKey)
	{
		TSharedPtr<FBiomePrepareOperation> Operation;
		if (!Operations.RemoveAndCopyValue(OperationKey, Operation) || !Operation ||
			Operation->ReadState->bCancelled.Load())
		{
			return;
		}
		UAcBiomeDressingDomain* Domain = Owner.Get();
		if (Domain == nullptr)
		{
			Operation->Failed(TEXT("BiomeOwnerUnavailable"));
			return;
		}
		UAcBiomeProfileAsset* Profile = Cast<UAcBiomeProfileAsset>(
			Operation->ObjectPaths[0].ResolveObject());
		if (Operation->Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Classic)
		{
			const bool bClassicNoneValid = Profile != nullptr &&
				Operation->Resolution.ProviderRole == EMattekarRenditionPackRole::Base &&
				Operation->ObjectPaths.Num() == 1 &&
				Profile->ProfileKey == TEXT("profile/classic-none") &&
				Profile->MicroSpeciesKeys.IsEmpty() && Profile->MesoSpeciesKeys.IsEmpty() &&
				Profile->AuthoredSpeciesBindings.IsEmpty() &&
				Profile->MicroMesh.IsNull() && Profile->MicroMaterial.IsNull() &&
				Profile->MesoMesh.IsNull() && Profile->MesoMaterial.IsNull() &&
				Profile->LodPolicy == TEXT("classic-none") && !Profile->bCastShadow;
			if (!bClassicNoneValid)
			{
				Operation->Failed(TEXT("BiomeClassicNoneInvalid"));
				return;
			}
			FBiomePreparedTransaction Transaction;
			Transaction.Profile = Profile;
			Transaction.LoadHandle = MoveTemp(Operation->LoadHandle);
			Transaction.ProviderCandidateIdentity = Operation->Resolution.ProviderCandidateId;
			Transaction.CatalogEpoch = Operation->Resolution.CatalogEpoch;
			Transaction.Generation = Operation->Context.ProposedGeneration;
			Transaction.Identity = Operation->Identity;
			Transaction.Quality = Operation->Quality;
			Transaction.bClassic = true;
			Prepared.Add(Operation->Context.TransactionToken, MoveTemp(Transaction));
			Operation->Ready(MakeBiomeHandle(Operation->Identity));
			return;
		}
		if (!Operation->Resolution.Species.IsEmpty())
		{
			if (Profile == nullptr ||
				Operation->Resolution.ProviderRole != EMattekarRenditionPackRole::Base ||
				Operation->Resolution.EffectiveRendition !=
					EMattekarRenditionChoiceV1::Remastered ||
				Profile->ProfileKey.IsEmpty() || Profile->LodPolicy.IsEmpty() ||
				Profile->MicroSpeciesKeys.IsEmpty() || Profile->MesoSpeciesKeys.IsEmpty() ||
				Profile->AuthoredSpeciesBindings.Num() != Operation->Resolution.Species.Num() ||
				Operation->ObjectPaths.IsEmpty() ||
				Operation->ObjectPaths[0] !=
					FSoftObjectPath(Operation->Resolution.ProfileDefinitionPath))
			{
				Operation->Failed(TEXT("BiomeBundleObjectInvalid"));
				return;
			}
			const FMattekarBiomeSpeciesResolution* TemperateMicro =
				Operation->Resolution.Species.FindByPredicate(
					[](const FMattekarBiomeSpeciesResolution& Species)
					{
						return Species.SpeciesKey == TEXT("species/grass-blade");
					});
			const FMattekarBiomeSpeciesResolution* TemperateMeso =
				Operation->Resolution.Species.FindByPredicate(
					[](const FMattekarBiomeSpeciesResolution& Species)
					{
						return Species.SpeciesKey == TEXT("species/fern-clump");
					});
			if (TemperateMicro == nullptr || TemperateMeso == nullptr ||
				Profile->MicroMesh.ToSoftObjectPath() !=
					FSoftObjectPath(TemperateMicro->MeshPath) ||
				Profile->MicroMaterial.ToSoftObjectPath() !=
					FSoftObjectPath(TemperateMicro->MaterialPath) ||
				Profile->MesoMesh.ToSoftObjectPath() !=
					FSoftObjectPath(TemperateMeso->MeshPath) ||
				Profile->MesoMaterial.ToSoftObjectPath() !=
					FSoftObjectPath(TemperateMeso->MaterialPath))
			{
				Operation->Failed(TEXT("BiomeBundleObjectInvalid"));
				return;
			}
			TArray<FString> BoundSpeciesKeys;
			FBiomePreparedTransaction Transaction = MakeSpeciesTransaction(*Operation);
			Transaction.Profile = Profile;
			TSet<FString> SeenSpecies;
			for (const FMattekarBiomeSpeciesResolution& Species : Operation->Resolution.Species)
			{
				const FAcBiomeAuthoredSpeciesAssetBinding* AssetBinding =
					Profile->AuthoredSpeciesBindings.FindByPredicate(
						[&Species](const FAcBiomeAuthoredSpeciesAssetBinding& Candidate)
						{
							return Candidate.SpeciesKey == Species.SpeciesKey;
						});
				UStaticMesh* Mesh = Cast<UStaticMesh>(
					FSoftObjectPath(Species.MeshPath).ResolveObject());
				UMaterialInterface* Material = Cast<UMaterialInterface>(
					FSoftObjectPath(Species.MaterialPath).ResolveObject());
				if (AssetBinding == nullptr || SeenSpecies.Contains(Species.SpeciesKey) ||
					Mesh == nullptr || Material == nullptr ||
					AssetBinding->Mesh.ToSoftObjectPath() != FSoftObjectPath(Species.MeshPath) ||
					AssetBinding->Material.ToSoftObjectPath() !=
						FSoftObjectPath(Species.MaterialPath) ||
					AssetBinding->bMeso != Profile->MesoSpeciesKeys.Contains(Species.SpeciesKey))
				{
					Operation->Failed(TEXT("BiomeBundleObjectInvalid"));
					return;
				}
				SeenSpecies.Add(Species.SpeciesKey);
				BoundSpeciesKeys.Add(Species.SpeciesKey);
				FAcBiomeSpeciesBinding& Binding =
					Transaction.SpeciesBindings.AddDefaulted_GetRef();
				Binding.SpeciesKey = Species.SpeciesKey;
				Binding.Mesh = Mesh;
				Binding.Material = Material;
				Binding.MeshCandidateIdentity = Species.CandidateIdentity + TEXT(":mesh");
				for (const FString& Path : Species.AlternateMeshPaths)
				{
					UStaticMesh* const Alternate = Cast<UStaticMesh>(FSoftObjectPath(Path).ResolveObject());
					if (!Alternate || Alternate->GetMaterial(0) != Material)
					{
						Operation->Failed(TEXT("BiomeBundleObjectInvalid"));
						return;
					}
					Binding.AlternateMeshes.Add(Alternate);
				}
				Binding.MaterialCandidateIdentity = Species.CandidateIdentity + TEXT(":material");
				Binding.LodPolicy = Profile->LodPolicy;
				Binding.bCastShadow = Profile->bCastShadow;
			}
			PublishSpeciesTransaction(*Operation, *Domain, BoundSpeciesKeys, MoveTemp(Transaction));
			return;
		}
		UStaticMesh* MicroMesh = Cast<UStaticMesh>(Operation->ObjectPaths[1].ResolveObject());
		UMaterialInterface* MicroMaterial = Cast<UMaterialInterface>(
			Operation->ObjectPaths[2].ResolveObject());
		UStaticMesh* MesoMesh = Cast<UStaticMesh>(Operation->ObjectPaths[3].ResolveObject());
		UMaterialInterface* MesoMaterial = Cast<UMaterialInterface>(
			Operation->ObjectPaths[4].ResolveObject());
		const bool bProfileMatches = Profile && !Profile->ProfileKey.IsEmpty() &&
			!Profile->MicroSpeciesKeys.IsEmpty() && !Profile->MesoSpeciesKeys.IsEmpty() &&
			!Profile->LodPolicy.IsEmpty() &&
			Profile->MicroMesh.ToSoftObjectPath() == Operation->ObjectPaths[1] &&
			Profile->MicroMaterial.ToSoftObjectPath() == Operation->ObjectPaths[2] &&
			Profile->MesoMesh.ToSoftObjectPath() == Operation->ObjectPaths[3] &&
			Profile->MesoMaterial.ToSoftObjectPath() == Operation->ObjectPaths[4];
		if (!bProfileMatches || !MicroMesh || !MicroMaterial || !MesoMesh || !MesoMaterial)
		{
			Operation->Failed(TEXT("BiomeBundleObjectInvalid"));
			return;
		}

		TArray<FString> BoundSpeciesKeys = Profile->MicroSpeciesKeys;
		BoundSpeciesKeys.Append(Profile->MesoSpeciesKeys);
		FBiomePreparedTransaction Transaction = MakeSpeciesTransaction(*Operation);
		Transaction.Profile = Profile;
		auto AddBindings = [&Transaction, Profile, &Operation](
			const TArray<FString>& SpeciesKeys, UStaticMesh* Mesh,
			UMaterialInterface* Material, const TCHAR* Layer)
		{
			for (const FString& SpeciesKey : SpeciesKeys)
			{
				FAcBiomeSpeciesBinding& Binding =
					Transaction.SpeciesBindings.AddDefaulted_GetRef();
				Binding.SpeciesKey = SpeciesKey;
				Binding.Mesh = Mesh;
				Binding.Material = Material;
				Binding.MeshCandidateIdentity = Operation->Resolution.ProviderCandidateId +
					FString::Printf(TEXT(":%s-mesh"), Layer);
				Binding.MaterialCandidateIdentity = Operation->Resolution.ProviderCandidateId +
					FString::Printf(TEXT(":%s-material"), Layer);
				Binding.LodPolicy = Profile->LodPolicy;
				Binding.bCastShadow = Profile->bCastShadow;
			}
		};
		AddBindings(Profile->MicroSpeciesKeys, MicroMesh, MicroMaterial, TEXT("micro"));
		AddBindings(Profile->MesoSpeciesKeys, MesoMesh, MesoMaterial, TEXT("meso"));
		PublishSpeciesTransaction(*Operation, *Domain, BoundSpeciesKeys, MoveTemp(Transaction));
	}

	TWeakObjectPtr<UAcBiomeDressingDomain> Owner;
	FBiomeTransactionQualityLatch QualityLatch;
	TMap<FBiomeOperationKey, TSharedPtr<FBiomePrepareOperation>> Operations;
	TMap<uint64, FBiomePreparedTransaction> Prepared;
	/** Registered while a Restored prepare waits on the setup-mesh cache. */
	FTSTicker::FDelegateHandle RuntimePollHandle;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<void()> OnArtifactReadWorkerBeforeUnwindForTesting;
#endif
};

#if WITH_DEV_AUTOMATION_TESTS
#include "AcBiomeRenditionParticipantTests.inl"
#endif

void UAcBiomeDressingDomain::RegisterRenditionParticipant()
{
	if (RenditionSubsystem == nullptr || RenditionParticipant.IsValid())
	{
		return;
	}
	TSharedRef<FAcBiomeRenditionParticipant> Participant =
		MakeShared<FAcBiomeRenditionParticipant>(*this);
	FString Error;
	if (!RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcWorldStream, Error,
			TEXT("Biome rendition participant registration failed: %s"), *Error);
		return;
	}
	RenditionParticipant = Participant;
	RenditionSubsystem->SetBiomeDressingDemand(
		BiomeDressingQuality != EAcBiomeDressingQuality::Off);
	FString TransitionError;
	if (!RenditionSubsystem->RequestTransition(
			CurrentRenditionRequest(), EMattekarRenditionCause::Catalog, TransitionError))
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("Biome startup rendition transition was not accepted: %s"),
			*TransitionError);
	}
}

void UAcBiomeDressingDomain::UnregisterRenditionParticipant()
{
	if (RenditionSubsystem == nullptr || !RenditionParticipant.IsValid())
	{
		return;
	}
	StaticCastSharedPtr<FAcBiomeRenditionParticipant>(RenditionParticipant)->CancelAll();
	FString Error;
	if (!RenditionSubsystem->UnregisterParticipant(
			RenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("Biome rendition participant unregistration failed: %s"), *Error);
	}
	RenditionParticipant.Reset();
}

void UAcBiomeDressingDomain::ClearResolvedCandidate()
{
	check(IsInGameThread());
#if WITH_DEV_AUTOMATION_TESTS
	ResetTestArtifactOwnership(true);
#endif
	DestroyAll();
	ResetMesoState();
	if (ResponsePresentation)
	{
		ResponsePresentation->ReleaseResponsePresentation(
			false, Subsystem ? Subsystem->GetWorld() : nullptr);
		ResponsePresentation->ClearResponseArtifact();
	}
	Artifact.Reset();
	PreparedArtifacts.Reset();
	CompactCoverageArtifact.Reset();
	FamilyDressingArtifact.Reset();
	SpeciesBindings.Reset();
	// The committed Restored species meshes are no longer drawn: release their pins.
	RuntimeSpeciesPins.Reset();
	ProfileAsset = nullptr;
	ProviderCandidateIdentity.Reset();
	CatalogEpoch = 0;
	ArtifactGeneration = 0;
	if (MotionResolver) { MotionResolver->ResetCertifiedMotion(); }
	FailedBlocks.Reset();
	bMesoProfileEnabled = false;
	bRemasteredOnlyAdmitted = false;
	FGenericCrashContext::SetGameData(TEXT("Mattekar.BiomeUnboundSpecies"), FString());
}
