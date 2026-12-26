#include "AcNativeSessionWorker.h"

#include "AcCore/AcItemNames.h"
#include "AcNativeSession.h"
#include "AcNativeWireText.h"
#include "Misc/ScopeLock.h"

EAcNativeGameplayResult FAcNativeSession::RequestAppraise(uint32 ObjectId, bool bBackground, bool bHoldAdminTarget)
{
	return Worker ? Worker->RequestAppraise(ObjectId, bBackground, bHoldAdminTarget) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestAppraise(uint32 ObjectId, bool bBackground, bool bHoldAdminTarget)
{
	FScopeLock Lock(&UpdateMutex);
	return ObjectId && !bCloseRequested.load()
		? GameplayCommands.Enqueue(FAcNativeAppraiseCommand{ObjectId, bBackground, bHoldAdminTarget})
		: EAcNativeGameplayResult::Unavailable;
}

double FAcNativeSession::GetLastPlayerCommandSeconds() const
{
	return Worker ? Worker->GetLastPlayerCommandSeconds() : 0.0;
}

double FAcNativeSessionWorker::GetLastPlayerCommandSeconds() const
{
	FScopeLock Lock(&UpdateMutex);
	return GameplayCommands.GetLastPlayerCommandSeconds();
}

double FAcNativeSession::GetLastAdminTargetSeconds() const
{
	return Worker ? Worker->GetLastAdminTargetSeconds() : 0.0;
}

double FAcNativeSessionWorker::GetLastAdminTargetSeconds() const
{
	FScopeLock Lock(&UpdateMutex);
	return GameplayCommands.GetLastAdminTargetSeconds();
}

bool FAcNativeSessionWorker::SendAppraise(uint32 ObjectId)
{
	const uint32 Sequence = LastActionSequence.load() + 1u;
	const std::array<uint8, 16> Message = AcCore::EncodeAppraise(Sequence, ObjectId);
	return SendGameAction(Sequence, {Message.begin(), Message.end()});
}

static uint32 PositiveAppraisalInteger(const AcCore::FAppraisalProfile& Profile, uint32 Key)
{
	const auto Entry = Profile.Integers.Entries.find(Key);
	return Entry != Profile.Integers.Entries.end() && Entry->second > 0 ? static_cast<uint32>(Entry->second) : 0u;
}

void FAcNativeSessionWorker::ObserveAppraisal(AcCore::FInboundMessage& Message)
{
	AcCore::FAppraisalResponse* Reply = std::get_if<AcCore::FAppraisalResponse>(&Message.Payload);
	if (!Reply || !Reply->ObjectId || Phase != EAcNativeSessionPhase::InWorld ||
		(Reply->Envelope && Reply->Envelope->ObjectId != PlayerId))
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load())
	{
		return;
	}

	FAcNativeAppraisal Appraisal;
	Appraisal.ObjectId = Reply->ObjectId;
	Appraisal.Inscription = AcCore::MakeInscriptionAppraisal(WorldState,
		Reply->Profile, Reply->ObjectId, ++AppraisalRevision);
	Appraisal.Profile = MoveTemp(Reply->Profile);
	if (Appraisal.Profile.Creature && Appraisal.Profile.WireSuccess)
	{
		constexpr uint32 RankProperty = 30;
		constexpr uint32 HeritageProperty = 188;
		constexpr uint32 GenderProperty = 113;
		if (const FString* Title = AllegianceTitles.Find(PositiveAppraisalInteger(Appraisal.Profile, RankProperty),
			PositiveAppraisalInteger(Appraisal.Profile, HeritageProperty), PositiveAppraisalInteger(Appraisal.Profile, GenderProperty)))
		{
			Appraisal.AllegianceRankTitle = *Title;
		}
	}
	const auto& Objects = WorldState.GetObjects();
	if (const auto Object = Objects.find(Reply->ObjectId); Object != Objects.end())
	{
		const AcCore::FPublicWeenieDesc& Description = Object->second.Description.Weenie;
		const std::string Name = AcCore::FormatItemDisplayName(Description);
		Appraisal.Name = AcDecodeNativeWireText(Name);
		Appraisal.ItemType = Description.ItemType;
		Appraisal.DescriptionFlags = Description.DescriptionFlags;
		Appraisal.ValidLocations = Description.ValidLocations;
		Appraisal.ClothingPriority = Description.Priority;
		Appraisal.AmmoType = Description.AmmoType;
		Appraisal.ItemCapacity = Description.ItemCapacity;
		Appraisal.ContainerCapacity = Description.ContainerCapacity;
	}
	const FAcNativeAppraisalRef Published = MakeShared<FAcNativeAppraisal>(MoveTemp(Appraisal));
	RetainedAppraisals.Add(Reply->ObjectId, Published);
	TrimRetainedAppraisalsLocked();
	AppendUiEvent({Published});
}

void FAcNativeSessionWorker::TrimRetainedAppraisalsLocked()
{
	// The player's own items stay for as long as they are owned: their inscriptions are written from here, and a plugin
	// that identifies all the loot it sees turns over everything else in minutes (#9325).
	if (RetainedAppraisals.Num() <= AC_ITEM_DETAIL_MAX)
	{
		return;
	}
	TArray<TPair<uint32, uint32>> Others; // generation, object
	for (const TPair<uint32, FAcNativeAppraisalRef>& Entry : RetainedAppraisals)
	{
		if (!WorldState.IsItemOwned(Entry.Key))
		{
			Others.Emplace(Entry.Value->Inscription.Generation, Entry.Key);
		}
	}
	const int32 Excess = Others.Num() - AC_ITEM_DETAIL_MAX;
	if (Excess > 0)
	{
		Others.Sort();
		for (int32 Index = 0; Index < Excess; ++Index)
		{
			RetainedAppraisals.Remove(Others[Index].Value);
		}
	}
}
