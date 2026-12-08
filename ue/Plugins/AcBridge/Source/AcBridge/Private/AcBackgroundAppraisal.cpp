// ADR 0046 P3-14b: the Inventory's slow background appraisal queue (see AcBackgroundAppraisal.h).

#include "AcBackgroundAppraisal.h"

#include "AcUiInventoryModel.h"
#include "Math/UnrealMathUtility.h"
#include "ac_bridge_protocol.h"

EAcBackgroundAppraisalHold FAcBackgroundAppraisalQueue::GateHold(const FAcBackgroundAppraisalGate& Gate)
{
	if (!Gate.bSnapshotComplete)
	{
		return EAcBackgroundAppraisalHold::IncompleteSnapshot;
	}
	if (Gate.bInputDisabled)
	{
		return EAcBackgroundAppraisalHold::InputDisabled;
	}
	if (Gate.bOperationPending)
	{
		return EAcBackgroundAppraisalHold::OperationPending;
	}
	if (Gate.SecondsSincePlayerCommand < PlayerCommandYieldSeconds)
	{
		return EAcBackgroundAppraisalHold::PlayerCommand;
	}
	if (Gate.SecondsSinceAdminTargetUse < AdminTargetHoldSeconds)
	{
		return EAcBackgroundAppraisalHold::AdminTarget;
	}
	return EAcBackgroundAppraisalHold::None;
}

const TCHAR* FAcBackgroundAppraisalQueue::HoldName(EAcBackgroundAppraisalHold Hold)
{
	switch (Hold)
	{
	case EAcBackgroundAppraisalHold::None: return TEXT("None");
	case EAcBackgroundAppraisalHold::InFlight: return TEXT("InFlight");
	case EAcBackgroundAppraisalHold::IncompleteSnapshot: return TEXT("IncompleteSnapshot");
	case EAcBackgroundAppraisalHold::InputDisabled: return TEXT("InputDisabled");
	case EAcBackgroundAppraisalHold::OperationPending: return TEXT("OperationPending");
	case EAcBackgroundAppraisalHold::PlayerCommand: return TEXT("PlayerCommand");
	case EAcBackgroundAppraisalHold::AdminTarget: return TEXT("AdminTarget");
	case EAcBackgroundAppraisalHold::Pacing: return TEXT("Pacing");
	}
	return TEXT("Unknown");
}

bool FAcBackgroundAppraisalQueue::IsGateHold(EAcBackgroundAppraisalHold Hold)
{
	return Hold != EAcBackgroundAppraisalHold::None && Hold != EAcBackgroundAppraisalHold::InFlight &&
		Hold != EAcBackgroundAppraisalHold::Pacing;
}

bool FAcBackgroundAppraisalQueue::NeedsAppraisal(const FAcUiInventoryDetail* Detail)
{
	return Detail == nullptr || Detail->AppraisalState != EAcUiInventoryDetailState::Known ||
		Detail->State == EAcUiInventoryDetailState::Stale;
}

bool FAcBackgroundAppraisalQueue::IsManaRefreshDue(const FAcUiInventoryItem& Item,
	const FAcUiInventoryDetail* Detail, double Now)
{
	if (!Item.bWielded || Detail == nullptr ||
		!Detail->HasValue(AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA) ||
		Detail->Values[AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA] <= 0)
	{
		return false;
	}
	return Now - static_cast<double>(Detail->LastRefreshedSeconds) >= ManaRefreshSeconds;
}

bool FAcBackgroundAppraisalQueue::IsEnchantmentRefreshDue(const FAcUiInventoryDetail* Detail, double Now)
{
	if (!Detail || Detail->AppraisalState != EAcUiInventoryDetailState::Known ||
		Now - static_cast<double>(Detail->LastRefreshedSeconds) < EnchantmentRefreshSeconds)
	{
		return false;
	}
	for (const int64 Spell : Detail->Spells)
	{
		if ((Spell & 0x80000000ll) != 0)
		{
			return true;
		}
	}
	return false;
}

void FAcBackgroundAppraisalQueue::Reset()
{
	*this = FAcBackgroundAppraisalQueue();
}

void FAcBackgroundAppraisalQueue::SetHovered(int64 Iid, double Now)
{
	if (Iid != HoveredIid)
	{
		HoveredIid = Iid;
		HoverSinceSeconds = Now;
		// #7488: a fresh hover is the player asking again, whether or not the item has an Inspect.
		Unanswered.Remove(Iid);
	}
}

void FAcBackgroundAppraisalQueue::ClearHovered(int64 Iid)
{
	if (Iid != 0 && Iid == HoveredIid)
	{
		HoveredIid = 0;
	}
}

bool FAcBackgroundAppraisalQueue::IsGivenUp(int64 Iid, double Now) const
{
	const FUnanswered* Entry = Unanswered.Find(Iid);
	return Entry != nullptr && Entry->Attempts >= MaxAttempts && Now < Entry->RetryAfterSeconds;
}

int64 FAcBackgroundAppraisalQueue::GetDwellingHoveredIid(double Now) const
{
	return HoveredIid != 0 && Now - HoverSinceSeconds >= HoverDelaySeconds ? HoveredIid : 0;
}

bool FAcBackgroundAppraisalQueue::IsWanted(const UAcUiInventoryModel& Model, int64 Iid, bool bHovered,
	bool bAllowRefresh, double Now) const
{
	if (Iid <= 0 || IsInFlight(Iid))
	{
		return false;
	}
	if (IsGivenUp(Iid, Now))
	{
		return false;
	}
	FAcUiInventoryDetail Detail;
	const FAcUiInventoryDetail* Known = Model.GetItemDetail(Iid, Detail) ? &Detail : nullptr;
	FAcUiInventoryItem Item;
	if (!Model.FindItem(Iid, Item))
	{
		// #2321, #2325, #3019: the vendor's goods, the open container's items, or a trade partner's, only while
		// the player reads one (its row or slot hovered), never a sweep.
		FAcUiVendorItem Goods;
		return bHovered && (Model.FindVendorGoods(Iid, Goods) || Model.IsOpenExternalItem(Iid) ||
			Model.IsTradeItem(Iid)) && NeedsAppraisal(Known);
	}
	return NeedsAppraisal(Known) || (bHovered && bAllowRefresh &&
		(IsManaRefreshDue(Item, Known, Now) || IsEnchantmentRefreshDue(Known, Now)));
}

int64 FAcBackgroundAppraisalQueue::PickFocused(const UAcUiInventoryModel& Model, int64 Iid, bool bHovered,
	double Now) const
{
	if (Iid <= 0)
	{
		return 0;
	}
	if (IsWanted(Model, Iid, bHovered, true, Now))
	{
		return Iid;
	}
	// Its tooltip compares it with what it would replace, so those come with it.
	for (const FAcUiInventoryItem& Occupant : Model.GetEquippedOccupants(Iid))
	{
		if (IsWanted(Model, Occupant.Iid, false, true, Now))
		{
			return Occupant.Iid;
		}
	}
	return 0;
}

int64 FAcBackgroundAppraisalQueue::PickRest(const UAcUiInventoryModel& Model, int64 OpenPackIid,
	double Now) const
{
	// #2552: at a vendor, what it would buy first: the server refuses an item its appraisal calls
	// unsellable, and only an appraisal shows that before the sale.
	if (Model.GetVendor().bActive)
	{
		for (const FAcUiVendorItem& Candidate : Model.GetVendorItems())
		{
			if ((Candidate.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0 &&
				(Candidate.Flags & AC_VENDOR_ITEM_ACCEPTED) != 0 && IsWanted(Model, Candidate.Iid, false, true, Now))
			{
				return Candidate.Iid;
			}
		}
	}
	const TArray<FAcUiInventoryItem> Items = Model.GetItems();
	if (OpenPackIid > 0)
	{
		for (const FAcUiInventoryItem& Item : Items)
		{
			if (Item.ParentIid == OpenPackIid && IsWanted(Model, Item.Iid, false, true, Now))
			{
				return Item.Iid;
			}
		}
	}
	for (const FAcUiInventoryItem& Item : Items)
	{
		if (IsWanted(Model, Item.Iid, false, true, Now))
		{
			return Item.Iid;
		}
	}
	return 0;
}

EAcBackgroundAppraisalHold FAcBackgroundAppraisalQueue::Next(const UAcUiInventoryModel& Model,
	const FAcBackgroundAppraisalGate& Gate, const FAcBackgroundAppraisalFocus& Focus, double Now, int64& OutIid)
{
	OutIid = 0;
	if (Stage != EStage::Idle)
	{
		return EAcBackgroundAppraisalHold::InFlight;
	}
	const EAcBackgroundAppraisalHold Hold = GateHold(Gate);
	if (Hold != EAcBackgroundAppraisalHold::None && Hold != EAcBackgroundAppraisalHold::AdminTarget)
	{
		return Hold;
	}
	if (Now < NextSubmissionSeconds)
	{
		return EAcBackgroundAppraisalHold::Pacing;
	}
	if (Hold == EAcBackgroundAppraisalHold::AdminTarget)
	{
		// #7349: the admin command's target holds everything the player does not see happen, but a hovered owned item
		// with no appraisal is what the player reads (the loot an @ciloot just made): it alone goes, without its
		// refreshes or the equipped items it would replace. A vendor's, container's or trade partner's row waits.
		const int64 Hovered = GetDwellingHoveredIid(Now);
		FAcUiInventoryItem Owned;
		if (Model.FindItem(Hovered, Owned) && IsWanted(Model, Hovered, true, false, Now))
		{
			OutIid = Hovered;
			return EAcBackgroundAppraisalHold::None;
		}
		return Hold;
	}
	// The hovered item is what the player is reading now: it goes as soon as the hover delay has
	// passed, without waiting out the spacing.
	OutIid = PickFocused(Model, GetDwellingHoveredIid(Now), true, Now);
	if (OutIid != 0)
	{
		return EAcBackgroundAppraisalHold::None;
	}
	if (Now < NextAllowedSeconds)
	{
		return EAcBackgroundAppraisalHold::Pacing;
	}
	if (IsWorldWanted(Focus.WorldIid, Now))
	{
		OutIid = Focus.WorldIid;
		return EAcBackgroundAppraisalHold::None;
	}
	// #4783: the sweep of owned items waits for a window that shows them.
	if (Focus.bItemWindowShown)
	{
		OutIid = PickFocused(Model, Focus.SelectedIid, false, Now);
		if (OutIid == 0)
		{
			OutIid = PickRest(Model, Focus.OpenPackIid, Now);
		}
	}
	if (OutIid == 0)
	{
		// Nothing needs appraising: look again after the spacing rather than every frame.
		NextAllowedSeconds = Now + SpacingSeconds;
	}
	return EAcBackgroundAppraisalHold::None;
}

void FAcBackgroundAppraisalQueue::NoteSent(int64 Iid, uint32 Seq, double Now)
{
	Stage = EStage::AwaitingAck;
	InFlightIid = Iid;
	InFlightSeq = Seq;
	Deadline = Now + AckTimeoutSeconds;
}

void FAcBackgroundAppraisalQueue::NoteQueued(int64 Iid, double Now)
{
	Stage = EStage::AwaitingAnswer;
	InFlightIid = Iid;
	InFlightSeq = 0u;
	Deadline = Now + AnswerTimeoutSeconds;
}

void FAcBackgroundAppraisalQueue::DeferSubmission(double Now)
{
	NextSubmissionSeconds = Now + RefusedRetrySeconds;
}

void FAcBackgroundAppraisalQueue::NoteAck(uint32 Seq, uint32 Result, double Now)
{
	if (Stage != EStage::AwaitingAck || Seq == 0u || Seq != InFlightSeq)
	{
		return;
	}
	if (Result == AC_APPRAISAL_ACK_SENT)
	{
		NoteQueued(InFlightIid, Now);
	}
	else if (Result == AC_APPRAISAL_ACK_NOT_IN_WORLD || Result == AC_APPRAISAL_ACK_DEFERRED)
	{
		// Nothing was sent and the item is not at fault (no player, or an MCP appraise and its
		// command are using the server's last-appraised target): try again a little later.
		Finish(EOutcome::Refused, Now);
	}
	else
	{
		Finish(EOutcome::Unanswered, Now);
	}
}

bool FAcBackgroundAppraisalQueue::IsWorldWanted(int64 Iid, double Now) const
{
	return Iid > 0 && !IsInFlight(Iid) && !IsGivenUp(Iid, Now);
}

void FAcBackgroundAppraisalQueue::NoteAppraisal(int64 Iid, double Now)
{
	Unanswered.Remove(Iid);
	if (Stage != EStage::Idle && Iid == InFlightIid)
	{
		Finish(EOutcome::Answered, Now);
	}
}

void FAcBackgroundAppraisalQueue::Tick(double Now)
{
	if (Stage != EStage::Idle && Now >= Deadline)
	{
		Finish(EOutcome::Unanswered, Now);
	}
}

void FAcBackgroundAppraisalQueue::Finish(EOutcome Outcome, double Now)
{
	if (Outcome == EOutcome::Unanswered)
	{
		// #7488: given up for a while, never for good: the wait doubles with each miss past MaxAttempts.
		FUnanswered& Entry = Unanswered.FindOrAdd(InFlightIid);
		++Entry.Attempts;
		if (Entry.Attempts >= MaxAttempts)
		{
			const int32 Doublings = FMath::Min(Entry.Attempts - MaxAttempts, 8);
			Entry.RetryAfterSeconds = Now + FMath::Min(GiveUpRetrySeconds * static_cast<double>(1 << Doublings),
				GiveUpRetryMaxSeconds);
		}
	}
	Stage = EStage::Idle;
	InFlightIid = 0;
	InFlightSeq = 0u;
	Deadline = 0.0;
	NextAllowedSeconds = Now + (Outcome == EOutcome::Refused ? RefusedRetrySeconds : SpacingSeconds);
}
