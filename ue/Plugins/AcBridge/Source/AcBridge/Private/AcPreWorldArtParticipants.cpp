#include "AcPreWorldArtParticipants.h"

#include "AcPreWorldArt.h"
#include "AcPreWorldArtTypes.h"
#include "AcPreWorldArtUtilities.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"

FAcPreWorldArtRenditionParticipant::FAcPreWorldArtRenditionParticipant(
	UAcPreWorldArtSubsystem& InOwner)
	: Owner(&InOwner), ParticipantId(*FString::Printf(
		TEXT("Ac.PreWorld.Art.%u"), InOwner.GetUniqueID()))
{
}

FName FAcPreWorldArtRenditionParticipant::GetParticipantId() const
{
	return ParticipantId;
}

uint8 FAcPreWorldArtRenditionParticipant::GetFamilyMask() const
{
	return static_cast<uint8>(
		1u << static_cast<uint8>(EMattekarRenditionFamily::InterfaceArt));
}

void FAcPreWorldArtRenditionParticipant::GetResidentKeys(TArray<uint64>& OutKeys) const
{
	OutKeys.Reset();
	if (const UAcPreWorldArtSubsystem* Art = Owner.Get(); Art && Art->State)
	{
		for (const TPair<FString, UTexture2D*>& Entry : Art->State->LoadedTextures)
		{
			if (const uint64* Key = Art->State->ResidentKeysByHash.Find(Entry.Key))
			{
				OutKeys.Add(*Key);
			}
		}
		OutKeys.Sort();
	}
}

void FAcPreWorldArtRenditionParticipant::Prepare(
	const FMattekarRenditionPrepareContext& Context,
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
	TFunction<void(FName)> Failed)
{
	UAcPreWorldArtSubsystem* Art = Owner.Get();
	if (!Art || !Art->State)
	{
		Failed(TEXT("PreWorldArtOwnerUnavailable"));
		return;
	}
	TSharedRef<FAcPreWorldArtPrepareOperation> Operation =
		MakeShared<FAcPreWorldArtPrepareOperation>();
	Operation->Context = Context;
	for (uint64 ResidentKey : Context.ResidentKeys)
	{
		const FString* Hash = Art->State->HashesByResidentKey.Find(ResidentKey);
		if (!Hash)
		{
			Failed(TEXT("PreWorldArtResidentKeyInvalid"));
			return;
		}
		const FAcPreWorldArtAsset* Asset = FindAsset(*Art, *Hash);
		if (!Asset)
		{
			continue;
		}
		FAcPreWorldArtPlan Plan;
		if (!Art->BuildTexturePlan(*Asset, Context.AttemptIndex, Plan))
		{
			continue;
		}
		for (const FSoftObjectPath& Path : Plan.Paths)
		{
			Operation->AllPaths.AddUnique(Path);
		}
		Operation->Plans.Add(MoveTemp(Plan));
	}
	const uint64 Token = Context.TransactionToken;
	const uint64 OperationKey = (Token << 8) |
		static_cast<uint8>(Context.AttemptIndex);
	LatestOperationKey = OperationKey;
	Operations.Reset();
	Prepared.Reset();
	Operations.Add(OperationKey, Operation);
	if (Operation->AllPaths.IsEmpty())
	{
		Operations.Remove(OperationKey);
		Prepared.Add(Token, FAcPreWorldArtPrepared{});
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Token;
		Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
		Ready(Handle);
		return;
	}
	TWeakPtr<FAcPreWorldArtRenditionParticipant> WeakThis = AsShared();
	// The prepare runs against the transaction deadline: load ahead of bulk world
	// streaming, which can queue hundreds of packages at startup (#3971).
	Operation->LoadHandle = Art->State->StreamableManager.RequestAsyncLoad(
		Operation->AllPaths,
		FStreamableDelegate::CreateLambda(
			[WeakThis, OperationKey, Token,
			 Ready, Failed]() mutable
			{
				if (TSharedPtr<FAcPreWorldArtRenditionParticipant> Participant = WeakThis.Pin())
				{
					Participant->CompletePrepare(
						OperationKey, Token, MoveTemp(Ready), MoveTemp(Failed));
				}
			}),
		FStreamableManager::AsyncLoadHighPriority);
	if (!Operation->LoadHandle.IsValid())
	{
		Operations.Remove(OperationKey);
		Failed(TEXT("PreWorldArtAsyncLoadNotStarted"));
	}
}

bool FAcPreWorldArtRenditionParticipant::RebaseContinuity(
	const FMattekarRenditionPrepareContext&,
	const FMattekarRenditionPreparedHandle&)
{
	return Owner.IsValid();
}

void FAcPreWorldArtRenditionParticipant::Commit(
	const FMattekarRenditionPrepareContext& Context,
	const FMattekarRenditionPreparedHandle&)
{
	UAcPreWorldArtSubsystem* Art = Owner.Get();
	FAcPreWorldArtPrepared Staged;
	if (!Art || !Art->State ||
		!Prepared.RemoveAndCopyValue(Context.TransactionToken, Staged))
	{
		return;
	}
	bool bChanged = false;
	for (uint64 ResidentKey : Context.ResidentKeys)
	{
		const FString* Hash = Art->State->HashesByResidentKey.Find(ResidentKey);
		if (!Hash)
		{
			continue;
		}
		UTexture2D* Previous = Art->State->LoadedTextures.FindRef(*Hash);
		const bool bHad = Art->State->LoadedTextures.Contains(*Hash);
		const FString PreviousIdentity =
			Art->State->LoadedCandidateIdentities.FindRef(*Hash);
		const uint64 PreviousEpoch = Art->State->LoadedCatalogEpochs.FindRef(*Hash);
		Art->State->LoadedTextures.Remove(*Hash);
		Art->State->LoadedCandidateIdentities.Remove(*Hash);
		Art->State->LoadedCatalogEpochs.Remove(*Hash);
		Art->State->LoadedHandles.Remove(*Hash);
		Art->State->PendingLoads.Remove(*Hash);
		if (UTexture2D* const* Texture = Staged.Textures.Find(ResidentKey))
		{
			Art->State->LoadedTextures.Add(*Hash, *Texture);
			Art->State->LoadedCandidateIdentities.Add(
				*Hash, Staged.CandidateIdentities.FindChecked(ResidentKey));
			Art->State->LoadedCatalogEpochs.Add(
				*Hash, Staged.CatalogEpochs.FindChecked(ResidentKey));
			Art->State->LoadedHandles.Add(*Hash, Staged.LoadHandle);
			bChanged |= !bHad || Previous != *Texture ||
				PreviousIdentity != Staged.CandidateIdentities.FindChecked(ResidentKey) ||
				PreviousEpoch != Staged.CatalogEpochs.FindChecked(ResidentKey);
		}
		else
		{
			bChanged |= bHad;
		}
	}
	Operations.Remove((Context.TransactionToken << 8) |
		static_cast<uint8>(Context.AttemptIndex));
	if ((LatestOperationKey >> 8) == Context.TransactionToken)
	{
		LatestOperationKey = 0;
	}
	Art->RebuildStrongTextures();
	if (bChanged)
	{
		++Art->State->Generation;
		Art->ArtChanged.Broadcast();
	}
}

void FAcPreWorldArtRenditionParticipant::Abort(
	const FMattekarRenditionPrepareContext& Context,
	TSharedPtr<const FMattekarRenditionPreparedHandle>,
	TFunction<void()> Acknowledge)
{
	TSharedPtr<FAcPreWorldArtPrepareOperation> Operation;
	Operations.RemoveAndCopyValue((Context.TransactionToken << 8) |
		static_cast<uint8>(Context.AttemptIndex), Operation);
	if (Operation.IsValid() && Operation->LoadHandle.IsValid())
	{
		Operation->LoadHandle->CancelHandle();
		Operation->LoadHandle.Reset();
	}
	Prepared.Remove(Context.TransactionToken);
	if ((LatestOperationKey >> 8) == Context.TransactionToken)
	{
		LatestOperationKey = 0;
	}
	Acknowledge();
}

const FAcPreWorldArtAsset* FAcPreWorldArtRenditionParticipant::FindAsset(
	const UAcPreWorldArtSubsystem& Art, const FString& Hash)
{
	auto Match = [&Hash](const FAcPreWorldArtAsset& Asset)
	{
		return Asset.PointerHash == Hash;
	};
	for (const FAcPreWorldArtOption& Option : Art.Heritages)
	{
		if (Match(Option.Illustration)) { return &Option.Illustration; }
		if (Match(Option.Icon)) { return &Option.Icon; }
	}
	for (const FAcPreWorldArtOption& Option : Art.Professions)
	{
		if (Match(Option.Illustration)) { return &Option.Illustration; }
		if (Match(Option.Icon)) { return &Option.Icon; }
	}
	if (Match(Art.Map.Image)) { return &Art.Map.Image; }
	if (Match(Art.Map.MarkerNormal)) { return &Art.Map.MarkerNormal; }
	if (Match(Art.Map.MarkerSelected)) { return &Art.Map.MarkerSelected; }
	return nullptr;
}

void FAcPreWorldArtRenditionParticipant::CompletePrepare(
	uint64 OperationKey, uint64 Token,
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
	TFunction<void(FName)> Failed)
{
	TSharedPtr<FAcPreWorldArtPrepareOperation> Operation;
	if (!Operations.RemoveAndCopyValue(OperationKey, Operation) || !Operation.IsValid())
	{
		return;
	}
	UAcPreWorldArtSubsystem* Art = Owner.Get();
	const bool bCurrent = Art && Art->State && Art->State->Rendition.IsValid() &&
		Art->State->Rendition->IsTransitionActive();
	const FMattekarRenditionStatusSnapshot Status = bCurrent
		? Art->State->Rendition->GetStatusSnapshot()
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
	FAcPreWorldArtPrepared Staged;
	Staged.LoadHandle = Operation->LoadHandle;
	uint64 StrongBytes = 0;
	for (const FAcPreWorldArtPlan& Plan : Operation->Plans)
	{
		UObject* Primary = Plan.PrimaryPath.ResolveObject();
		UTexture2D* Texture = Cast<UTexture2D>(Primary);
		const bool bComplete = Texture &&
			Primary->GetClass()->GetPathName() == AcPreWorldArtPrivate::Texture2DClass &&
			AcPreWorldArtPrivate::IsBundleComplete(Plan.Paths, Plan.ExpectedClasses, Plan.Required);
		if (!bComplete && Plan.bCatalogCandidate && Operation->Context.AttemptIndex < 1)
		{
			Art->RecordFailedCatalogCandidate(
				Plan.PointerHash, Plan.CandidateIdentity, Plan.CatalogEpoch);
			Failed(TEXT("PreWorldArtCatalogCandidateLoadFailed"));
			return;
		}
		Staged.Textures.Add(Plan.ResidentKey, bComplete ? Texture : nullptr);
		Staged.CandidateIdentities.Add(Plan.ResidentKey, Plan.CandidateIdentity);
		Staged.CatalogEpochs.Add(Plan.ResidentKey, Plan.CatalogEpoch);
		if (bComplete)
		{
			Staged.StrongTextures.Emplace(Texture);
			StrongBytes += FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Texture);
		}
	}
	FMattekarRenditionCacheUsage Addition;
	Addition.Entries = Staged.Textures.Num();
	Addition.StrongReferenceBytes = StrongBytes;
	if (FMattekarRenditionCachePolicy::CheckAdmission({}, Addition) !=
		EMattekarRenditionCachePressure::None)
	{
		Failed(TEXT("PreWorldArtCachePressure"));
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
