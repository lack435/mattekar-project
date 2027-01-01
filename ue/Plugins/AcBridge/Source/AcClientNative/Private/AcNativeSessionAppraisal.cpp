#include "AcNativeSessionWorker.h"

#include "AcCore/AcItemNames.h"
#include "AcNativeSession.h"
#include "AcNativeWireText.h"
#include "Misc/ScopeLock.h"

EAcNativeGameplayResult FAcNativeSession::RequestAppraise(uint32 ObjectId, bool bBackground, bool bHoldAdminTarget,
	bool bHover)
{
	return Worker ? Worker->RequestAppraise(ObjectId, bBackground, bHoldAdminTarget, bHover) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult FAcNativeSession::RequestModAppraise(uint32 ObjectId)
{
	return Worker ? Worker->RequestAppraise(ObjectId, /*bBackground=*/true, /*bHoldAdminTarget=*/false, /*bHover=*/false, /*bMod=*/true) : EAcNativeGameplayResult::Unavailable;
}

bool FAcNativeSession::IsObjectKnown(uint32 ObjectId) const
{
	return Worker && Worker->IsObjectKnown(ObjectId);
}

TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe> FAcNativeSession::FindAppraisal(uint32 ObjectId) const
{
	return Worker ? Worker->FindAppraisal(ObjectId) : nullptr;
}

EAcNativeAppraisalDispatch FAcNativeSession::GetAppraisalDispatch(uint32 ObjectId, double AfterSeconds,
	double& OutSentAtSeconds) const
{
	return Worker ? Worker->GetAppraisalDispatch(ObjectId, AfterSeconds, OutSentAtSeconds) : EAcNativeAppraisalDispatch::None;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestAppraise(uint32 ObjectId, bool bBackground,
	bool bHoldAdminTarget, bool bHover, bool bMod)
{
	return RequestAppraiseAt(ObjectId, bBackground, bHoldAdminTarget, bHover, FPlatformTime::Seconds(), bMod);
}

bool FAcNativeSessionWorker::IsObjectKnown(uint32 ObjectId) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && ObjectId != 0 &&
		(FindSelectionDescriptionLocked(ObjectId) != nullptr || WorldState.IsItemOwned(ObjectId));
}

TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe> FAcNativeSessionWorker::FindAppraisal(uint32 ObjectId) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !ObjectId)
	{
		return nullptr;
	}
	const FAcNativeAppraisalRef* Found = RetainedAppraisals.Find(ObjectId);
	return Found ? TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe>(*Found) : nullptr;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestAppraiseAt(uint32 ObjectId, bool bBackground,
	bool bHoldAdminTarget, bool bHover, double Now, bool bMod)
{
	FScopeLock Lock(&UpdateMutex);
	if (!ObjectId || bCloseRequested.load())
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	if (GetClientRules().AppraisalInterval > 0.0)
	{
		if (!GameplayCommands.IsOpen())
		{
			return EAcNativeGameplayResult::Unavailable;
		}
		if (!bMod)
		{
			GameplayCommands.NoteAppraise(bBackground, bHoldAdminTarget);
		}
		const EAcNativeAppraisePriority Priority = bMod
			? EAcNativeAppraisePriority::Plugin
			: (!bBackground
				? EAcNativeAppraisePriority::Player
				: (bHover ? EAcNativeAppraisePriority::Hover : EAcNativeAppraisePriority::Background));
		return AppraisalPacer.Enqueue(ObjectId, Priority, Now)
			? EAcNativeGameplayResult::Queued : EAcNativeGameplayResult::Busy;
	}
	return GameplayCommands.Enqueue(FAcNativeAppraiseCommand{ObjectId, bBackground || bMod, !bMod && bHoldAdminTarget});
}

EAcNativeAppraisalDispatch FAcNativeSessionWorker::GetAppraisalDispatch(uint32 ObjectId, double AfterSeconds,
	double& OutSentAtSeconds) const
{
	FScopeLock Lock(&UpdateMutex);
	if (!ObjectId || bCloseRequested.load())
	{
		return EAcNativeAppraisalDispatch::None;
	}
	if (AppraisalPacer.IsQueued(ObjectId))
	{
		return EAcNativeAppraisalDispatch::Pending;
	}
	if (AppraisalPacer.FindSent(ObjectId, AfterSeconds, OutSentAtSeconds))
	{
		return EAcNativeAppraisalDispatch::Sent;
	}
	return EAcNativeAppraisalDispatch::None;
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

bool FAcNativeSessionWorker::SubmitPluginAppraise(uint32 ObjectId, double Now)
{
	if (!ObjectId || Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load())
	{
		return false;
	}
	if (GetClientRules().AppraisalInterval <= 0.0)
	{
		return SendAppraise(ObjectId);
	}
	bool bQueued = false;
	{
		FScopeLock Lock(&UpdateMutex);
		bQueued = AppraisalPacer.Enqueue(ObjectId, EAcNativeAppraisePriority::Plugin, Now);
	}
	if (!bQueued)
	{
		return false;
	}
	PumpAppraisals(Now);
	return true;
}

void FAcNativeSessionWorker::PumpAppraisals(double Now)
{
	const double Interval = GetClientRules().AppraisalInterval;
	if (Interval <= 0.0 || Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load())
	{
		return;
	}
	TOptional<FAcNativeAppraisalPacer::FNextRequest> Next;
	uint64 PacerGeneration = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		Next = AppraisalPacer.BeginSend(Now, Interval, &PacerGeneration);
	}
	if (Next)
	{
		const bool bSent = SendAppraise(Next->ObjectId);
		FScopeLock Lock(&UpdateMutex);
		AppraisalPacer.FinishSend(bSent, Now, Interval, PacerGeneration);
	}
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
	AppraisalPacer.NoteAppraisal(Reply->ObjectId);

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
