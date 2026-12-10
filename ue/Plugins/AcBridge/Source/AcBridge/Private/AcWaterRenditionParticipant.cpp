// Water dedicated-surface rendition participant and its (un)registration.
// UAcWaterDomain is declared once in the public header and implemented across several
// translation units; this file carries the FAcWaterRenditionParticipant async prepare/commit and participant registration. Pure code motion split out of
// AcWaterDomain.cpp -- behavior is unchanged.

#include "AcWaterDomain.h"

#include "AcEnvironmentInteractionDomain.h"
#include "AcLegacyViewDomain.h"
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
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeLock.h"
#include "UObject/SoftObjectPath.h"

#include "AcWaterDomainInternal.h"

namespace
{
	constexpr const TCHAR* WaterArtifactNames[] = {
		TEXT("payload/environment/water/water_surface_registry.acwr"),
		TEXT("payload/environment/water/water_index.acwb"),
		TEXT("payload/environment/water/water_tiles.acwt"),
		TEXT("payload/environment/water/water_masks.acwm"),
	};

	struct FWaterPrepareOperation
	{
		TAtomic<bool> bCancelled{false};
	};

	struct FWaterPreparedTransaction
	{
		TSharedPtr<const UAcWaterDomain::FCandidate, ESPMode::ThreadSafe> Candidate;
		uint64 Identity = 0;
	};
}

class FAcWaterRenditionParticipant final
	: public IMattekarRenditionParticipant,
	  public TSharedFromThis<FAcWaterRenditionParticipant>
{
public:
	explicit FAcWaterRenditionParticipant(UAcWaterDomain& InOwner) : Owner(&InOwner) {}
#if WITH_DEV_AUTOMATION_TESTS
	FAcWaterRenditionParticipant(
		UAcWaterDomain& InOwner,
		const FMattekarWaterPresentationResolution& InResolution,
		const TArray<FString>& InArtifactPaths)
		: Owner(&InOwner), TestResolution(InResolution), TestArtifactPaths(InArtifactPaths)
	{
	}
#endif
	virtual ~FAcWaterRenditionParticipant() override
	{
		for (const TPair<uint64, TSharedPtr<FWaterPrepareOperation, ESPMode::ThreadSafe>>& Pair :
			Operations)
		{
			if (Pair.Value)
			{
				Pair.Value->bCancelled.Store(true);
			}
		}
	}

	virtual FName GetParticipantId() const override { return TEXT("water.dedicated_surface"); }
	virtual uint8 GetFamilyMask() const override
	{
		return 1u << static_cast<uint8>(EMattekarRenditionFamily::Water);
	}
	virtual EMattekarRenditionServiceCapability GetServiceCapabilities() const override
	{
		return EMattekarRenditionServiceCapability::None;
	}
	virtual void GetResidentKeys(TArray<uint64>& OutKeys) const override
	{
		OutKeys.Reset();
		const UAcWaterDomain* Domain = Owner.Get();
		if (Domain == nullptr)
		{
			return;
		}
		TSet<uint32> Landblocks;
		Domain->CollectResidentLandblocks(Landblocks);
		for (uint32 Landblock : Landblocks)
		{
			OutKeys.Add(Landblock);
		}
		OutKeys.Sort();
	}
	virtual bool CaptureContinuity(TArray<uint8>& OutBytes) const override
	{
		OutBytes.Reset();
		const UAcWaterDomain* Domain = Owner.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		OutBytes.Append(
			reinterpret_cast<const uint8*>(&Domain->CandidateGeneration),
			sizeof(Domain->CandidateGeneration));
		const uint64 CatalogEpoch = Domain->Candidate ? Domain->Candidate->CatalogEpoch : 0;
		OutBytes.Append(reinterpret_cast<const uint8*>(&CatalogEpoch), sizeof(CatalogEpoch));
		return true;
	}
	virtual void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) override
	{
		UAcWaterDomain* Domain = Owner.Get();
		if (Domain == nullptr ||
#if WITH_DEV_AUTOMATION_TESTS
			(Domain->RenditionSubsystem == nullptr && !TestResolution.IsSet()) ||
#else
			Domain->RenditionSubsystem == nullptr ||
#endif
			Context.ResidentKeys.Num() > FMattekarRenditionP1Limits::MaxResidentKeysPerParticipant ||
			Operations.Num() + Prepared.Num() >=
				FMattekarRenditionP1Limits::MaxTerminalCallbacksPerTransaction)
		{
			Failed(TEXT("WaterPrepareBoundedFailure"));
			return;
		}
		const EMattekarRenditionChoiceV1 Choice =
			Context.ProposedEffective.Get(EMattekarRenditionFamily::Water);
		uint64 Identity = HashCombineFast(Context.CatalogEpoch, Context.TransactionToken);
		Identity = HashCombineFast(Identity, static_cast<uint64>(Choice));
		if (Choice == EMattekarRenditionChoiceV1::Classic)
		{
			if (!Domain->CanReleaseStagedLandblocks())
			{
				Failed(TEXT("WaterClassicInverseNotReady"));
				return;
			}
			Prepared.Add(Context.TransactionToken, {nullptr, Identity});
			Ready(MakeHandle(Identity));
			return;
		}

		TArray<uint8> TargetKey;
		FMattekarWaterPresentationResolution Resolution;
		bool bResolved = false;
#if WITH_DEV_AUTOMATION_TESTS
		if (TestResolution.IsSet())
		{
			Resolution = TestResolution.GetValue();
			Resolution.Requested = Context.Request;
			Resolution.Effective = Context.ProposedEffective;
			Resolution.EffectiveRendition = Choice;
			Resolution.CatalogEpoch = Context.CatalogEpoch;
			bResolved = true;
		}
		else
#endif
		{
			bResolved = Domain->RenditionSubsystem->GetUniqueWaterPresentationTarget(TargetKey) &&
				Domain->RenditionSubsystem->ResolveWaterPresentation(
					TargetKey, Context.ProposedEffective, Resolution);
		}
		if (!bResolved)
		{
			const int32 TargetCount = Domain->RenditionSubsystem
				? Domain->RenditionSubsystem->GetWaterPresentationTargetCount()
				: 0;
			UE_LOG(LogAcWaterDomain, Warning,
				TEXT("Dedicated water request retained prior/Classic state: %s"),
				TargetCount == 0
					? TEXT("no admitted water provider target")
					: (TargetCount > 1
						? TEXT("ambiguous water provider targets")
						: TEXT("sole water provider target is incompatible")));
			Prepared.Add(Context.TransactionToken, {Domain->Candidate, Identity});
			Ready(MakeHandle(Identity));
			return;
		}
		if (Resolution.CatalogEpoch != Context.CatalogEpoch)
		{
			Failed(TEXT("WaterProviderEpochMismatch"));
			return;
		}
		Identity = HashCombineFast(Identity, static_cast<uint64>(GetTypeHash(
			Resolution.ProviderCandidateId)));
		Identity = HashCombineFast(Identity, static_cast<uint64>(Resolution.ProviderRole));
		TArray<FString> Paths;
		TArray<FString> RelativeNames;
		TArray<uint64> ExpectedSizes;
		FMattekarLocalBootstrapSnapshot Snapshot;
#if WITH_DEV_AUTOMATION_TESTS
		if (!TestArtifactPaths.IsEmpty())
		{
			Paths = TestArtifactPaths;
			for (const FString& Path : Paths)
			{
				const int64 Size = IFileManager::Get().FileSize(*Path);
				if (Size < 0)
				{
					Failed(TEXT("WaterArtifactNotAdmitted"));
					return;
				}
				ExpectedSizes.Add(static_cast<uint64>(Size));
			}
		}
		else
#endif
		{
			Snapshot = FMattekarContentBootstrap::GetSnapshot();
			for (const TCHAR* Name : WaterArtifactNames)
			{
				const FString Relative = FString(TEXT("AcAssets/")) + Name;
				FString Path = AcUtil::AcLooseArtifactPath(Name);
				const FMattekarLocalLooseArtifactSnapshot* Artifact =
					Snapshot.FindLooseArtifact(Relative);
				if (Path.IsEmpty() || Artifact == nullptr)
				{
					Failed(TEXT("WaterArtifactNotAdmitted"));
					return;
				}
				Paths.Add(MoveTemp(Path));
				RelativeNames.Add(Relative);
				ExpectedSizes.Add(Artifact->Bytes);
			}
		}
		if (Paths.Num() != 4 || ExpectedSizes.Num() != 4 ||
			FAcWaterArtifactGroup::ExceedsStagingByteCap(
				ExpectedSizes[0], ExpectedSizes[1], ExpectedSizes[2], ExpectedSizes[3]))
		{
			Failed(TEXT("WaterArtifactGroupExcessive"));
			return;
		}

		TSharedRef<FWaterPrepareOperation, ESPMode::ThreadSafe> Operation =
			MakeShared<FWaterPrepareOperation, ESPMode::ThreadSafe>();
		Operations.Add(Context.TransactionToken, Operation);
		TWeakPtr<FAcWaterRenditionParticipant> WeakThis = AsShared();
		const uint64 Token = Context.TransactionToken;
		Async(EAsyncExecution::ThreadPool,
			[WeakThis, Operation, Resolution = MoveTemp(Resolution), Snapshot = MoveTemp(Snapshot),
				Paths = MoveTemp(Paths), RelativeNames = MoveTemp(RelativeNames),
				ExpectedSizes = MoveTemp(ExpectedSizes), Identity, Token,
				Ready = MoveTemp(Ready), Failed = MoveTemp(Failed)]() mutable
		{
			TArray<uint8> Bytes[4];
			FString Error;
			bool bLoaded = true;
			check(Paths.Num() == UE_ARRAY_COUNT(Bytes));
			for (int32 Index = 0; Index < Paths.Num(); ++Index)
			{
				if (Operation->bCancelled.Load())
				{
					bLoaded = false;
					break;
				}
				if (!RelativeNames.IsEmpty())
				{
					bLoaded = FMattekarContentBootstrap::LoadLooseArtifact(
						Snapshot, *RelativeNames[Index], ExpectedSizes[Index], Bytes[Index], Error);
				}
				else
				{
					bLoaded = FFileHelper::LoadFileToArray(Bytes[Index], *Paths[Index]) &&
						static_cast<uint64>(Bytes[Index].Num()) == ExpectedSizes[Index];
				}
				if (!bLoaded) { break; }
			}
			TSharedPtr<const UAcWaterDomain::FCandidate, ESPMode::ThreadSafe> Candidate;
			if (bLoaded && !Operation->bCancelled.Load())
			{
				bLoaded = UAcWaterDomain::PrepareResolvedCandidate(
					Resolution, Bytes[0], Bytes[1], Bytes[2], Bytes[3], Candidate, Error);
			}
			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, Operation, Candidate = MoveTemp(Candidate), Error = MoveTemp(Error),
					bLoaded, Identity, Token, Ready = MoveTemp(Ready), Failed = MoveTemp(Failed)]() mutable
			{
				TSharedPtr<FAcWaterRenditionParticipant> Participant = WeakThis.Pin();
				if (!Participant || Operation->bCancelled.Load())
				{
					return;
				}
				const TSharedPtr<FWaterPrepareOperation, ESPMode::ThreadSafe>* Current =
					Participant->Operations.Find(Token);
				if (Current == nullptr || Current->Get() != &Operation.Get())
				{
					return;
				}
				Participant->Operations.Remove(Token);
				if (!bLoaded || !Candidate)
				{
					UE_LOG(LogAcWaterDomain, Warning,
						TEXT("Water provider prepare failed: %s"),
						Error.IsEmpty() ? TEXT("artifact read failed") : *Error);
					Failed(TEXT("WaterArtifactInvalid"));
					return;
				}
				UAcWaterDomain* Domain = Participant->Owner.Get();
				if (!Domain || !Domain->CanReleaseStagedLandblocks())
				{
					Failed(TEXT("WaterCandidateInverseNotReady"));
					return;
				}
				Participant->Prepared.Add(Token, {MoveTemp(Candidate), Identity});
				Ready(MakeHandle(Identity));
			});
		});
	}
	virtual bool RebaseContinuity(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) override
	{
		const FWaterPreparedTransaction* Transaction = Prepared.Find(Context.TransactionToken);
		return Owner.IsValid() && Transaction != nullptr &&
			Transaction->Identity == Handle.PayloadIdentity;
	}
	virtual void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) override
	{
		FWaterPreparedTransaction Transaction;
		UAcWaterDomain* Domain = Owner.Get();
		if (Domain == nullptr ||
			!Prepared.RemoveAndCopyValue(Context.TransactionToken, Transaction) ||
			Transaction.Identity != Handle.PayloadIdentity)
		{
			return;
		}
		if (!Transaction.Candidate)
		{
			if (!Domain->ClearResolvedCandidate())
			{
				UE_LOG(LogAcWaterDomain, Error,
					TEXT("Water Classic commit retained the prior dedicated candidate"));
			}
			return;
		}
		FString Error;
		if (!Domain->CommitPreparedCandidate(MoveTemp(Transaction.Candidate), Error))
		{
			UE_LOG(LogAcWaterDomain, Error,
				TEXT("Water prepared candidate commit failed: %s"), *Error);
		}
	}
	virtual void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override
	{
		if (TSharedPtr<FWaterPrepareOperation, ESPMode::ThreadSafe>* Operation =
			Operations.Find(Context.TransactionToken))
		{
			(*Operation)->bCancelled.Store(true);
		}
		Operations.Remove(Context.TransactionToken);
		Prepared.Remove(Context.TransactionToken);
		Acknowledge();
	}

private:
	static TSharedRef<const FMattekarRenditionPreparedHandle> MakeHandle(uint64 Identity)
	{
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Identity;
		Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
		return Handle;
	}

	TWeakObjectPtr<UAcWaterDomain> Owner;
	TMap<uint64, TSharedPtr<FWaterPrepareOperation, ESPMode::ThreadSafe>> Operations;
	TMap<uint64, FWaterPreparedTransaction> Prepared;
#if WITH_DEV_AUTOMATION_TESTS
	TOptional<FMattekarWaterPresentationResolution> TestResolution;
	TArray<FString> TestArtifactPaths;
#endif
};

void UAcWaterDomain::RegisterRenditionParticipant()
{
	if (RenditionSubsystem == nullptr || RenditionParticipant.IsValid())
	{
		return;
	}
	TSharedRef<FAcWaterRenditionParticipant> Participant =
		MakeShared<FAcWaterRenditionParticipant>(*this);
	FString Error;
	if (!RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcWaterDomain, Error,
			TEXT("Water rendition participant registration failed: %s"), *Error);
		return;
	}
	RenditionParticipant = Participant;
	// ADR 0031: signal water presentation demand so the coordinator elevates the Water family's
	// effective rendition from its available mask (mirrors AcBiomeRenditionParticipant's
	// SetBiomeDressingDemand). Unlike biome dressing, EAcWaterQuality has no Off tier -- dedicated
	// water is gated by the water RENDITION request (Classic vs Restored/Remastered), not a quality
	// Off -- so presentation is always demanded here; without this the Water family never leaves
	// Classic and dedicated water can never activate.
	RenditionSubsystem->SetWaterPresentationDemand(true);
	// Domains initialize in sequence, and biome starts a startup rendition transition before Water
	// registers (AcBridgeSubsystem). That transition snapshots participants without this one, and
	// registering during an active transition only adds the participant -- it does not queue a
	// replacement. Request the current rendition vector now (mirrors AcBiomeRenditionParticipant's
	// startup RequestTransition; the coordinator queues a replacement if a transition is active) so
	// a saved non-Classic Water rendition actually prepares and stages a dedicated candidate with
	// the real participant present, rather than committing a non-Classic Water effective with no
	// staged water until some later transition.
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
	if (!RenditionSubsystem->RequestTransition(
			Request, EMattekarRenditionCause::Catalog, TransitionError))
	{
		UE_LOG(LogAcWaterDomain, Warning,
			TEXT("Water startup rendition transition was not accepted: %s"), *TransitionError);
	}
}

void UAcWaterDomain::UnregisterRenditionParticipant()
{
	if (RenditionSubsystem == nullptr || !RenditionParticipant.IsValid())
	{
		return;
	}
	FString Error;
	if (!RenditionSubsystem->UnregisterParticipant(
			RenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcWaterDomain, Warning,
			TEXT("Water rendition participant unregistration failed: %s"), *Error);
	}
	RenditionParticipant.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<IMattekarRenditionParticipant> UAcWaterDomain::CreateRenditionParticipantForTesting(
	const FMattekarWaterPresentationResolution& Resolution,
	const TArray<FString>& ArtifactPaths)
{
	return MakeShared<FAcWaterRenditionParticipant>(*this, Resolution, ArtifactPaths);
}
#endif
