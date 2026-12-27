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
	bool bAllowRefresh, double Now, bool bAllowPromote) const
{
	if (Iid <= 0 || (IsInFlight(Iid) && !(bAllowPromote && Stage == EStage::AwaitingSend && !bInFlightHover)))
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
	double Now, bool bAllowPromote) const
{
	if (Iid <= 0)
	{
		return 0;
	}
	if (IsWanted(Model, Iid, bHovered, true, Now, bAllowPromote))
	{
		return Iid;
	}
	// Its tooltip compares it with what it would replace, so those come with it.
	for (const FAcUiInventoryItem& Occupant : Model.GetEquippedOccupants(Iid))
	{
		if (IsWanted(Model, Occupant.Iid, false, true, Now, bAllowPromote))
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

int64 FAcBackgroundAppraisalQueue::PickOpenContainerMagic(const UAcUiInventoryModel& Model, double Now) const
{
	// The Magical UI effect (retail's UI_EFFECT_MAGICAL): only an item with spells can have a cantrip to show.
	constexpr int64 MagicalUiEffect = 0x1;
	for (const FAcUiInventoryItem& Item : Model.GetExternalItems())
	{
		if ((Item.UiEffects & MagicalUiEffect) == 0 || Item.ItemCapacity > 0 || Item.ContainerCapacity > 0 ||
			Item.Iid <= 0 || IsInFlight(Item.Iid) || IsGivenUp(Item.Iid, Now) || !Model.IsOpenExternalItem(Item.Iid))
		{
			continue;
		}
		if (NeedsAppraisal(Model.FindItemDetail(Item.Iid)))
		{
			return Item.Iid;
		}
	}
	return 0;
}

int64 FAcBackgroundAppraisalQueue::PickEquipped(const UAcUiInventoryModel& Model, double Now) const
{
	for (const FAcUiInventoryItem& Item : Model.GetItems())
	{
		if (!Item.bWielded || Item.ItemCapacity > 0 || Item.ContainerCapacity > 0)
		{
			continue;
		}
		if (IsWanted(Model, Item.Iid, false, false, Now))
		{
			return Item.Iid;
		}
	}
	return 0;
}

EAcBackgroundAppraisalHold FAcBackgroundAppraisalQueue::Next(const UAcUiInventoryModel& Model,
	const FAcBackgroundAppraisalGate& Gate, const FAcBackgroundAppraisalFocus& Focus, double Now, int64& OutIid,
	bool* bOutHover)
{
	OutIid = 0;
	if (bOutHover)
	{
		*bOutHover = false;
	}
	const EAcBackgroundAppraisalHold Hold = GateHold(Gate);
	if (Stage == EStage::AwaitingSend)
	{
		// #9827: while a request is still queued in the native pacer (not yet sent), a dwelling hovered item may
		// preempt a stale request -- or promote the same item from background priority to hover priority ahead of
		// plugin work. Suppress re-queueing once the awaiting-send request already serves the current hover at hover
		// priority (either the hovered item itself or one of the equipped occupants it compares against).
		if (Now >= NextSubmissionSeconds)
		{
			const int64 DwellingHover = GetDwellingHoveredIid(Now);
			if (DwellingHover != 0)
			{
				const bool bAllowPromote = !bInFlightHover;
				if (Hold == EAcBackgroundAppraisalHold::None)
				{
					bool bAlreadyServingHover = bInFlightHover && InFlightIid == DwellingHover;
					if (bInFlightHover && !bAlreadyServingHover)
					{
						for (const FAcUiInventoryItem& Occupant : Model.GetEquippedOccupants(DwellingHover))
						{
							if (Occupant.Iid == InFlightIid)
							{
								bAlreadyServingHover = true;
								break;
							}
						}
					}
					if (!bAlreadyServingHover)
					{
						const int64 Hovered = PickFocused(Model, DwellingHover, true, Now, bAllowPromote);
						if (Hovered != 0)
						{
							OutIid = Hovered;
							if (bOutHover)
							{
								*bOutHover = true;
							}
							return EAcBackgroundAppraisalHold::None;
						}
					}
				}
				else if (Hold == EAcBackgroundAppraisalHold::AdminTarget)
				{
					FAcUiInventoryItem Owned;
					if ((!bInFlightHover || DwellingHover != InFlightIid) && Model.FindItem(DwellingHover, Owned) &&
						IsWanted(Model, DwellingHover, true, false, Now, bAllowPromote))
					{
						OutIid = DwellingHover;
						if (bOutHover)
						{
							*bOutHover = true;
						}
						return EAcBackgroundAppraisalHold::None;
					}
				}
			}
		}
		return EAcBackgroundAppraisalHold::InFlight;
	}
	if (Stage != EStage::Idle)
	{
		return EAcBackgroundAppraisalHold::InFlight;
	}
	// #8646: the examined creature in a fight, on retail's own clock (gmExaminationUI::UseTime asks whatever else the
	// player is doing): only a world not yet complete holds it, and an admin command's target, which the appraisal
	// would replace as the server's last-appraised object.
	// The admin deadline is read on its own: GateHold names an earlier reason first, and an admin command is also a
	// player command.
	// #8650: the target's Details and Original View's examination window may each show a different creature; they take
	// turns on the one clock, the one not asked last first.
	const bool bDetailsLive = Focus.LiveIid > 0 && !IsGivenUp(Focus.LiveIid, Now);
	const bool bExaminedLive = Focus.ExaminedLiveIid > 0 && !IsGivenUp(Focus.ExaminedLiveIid, Now);
	const int64 LiveIid = bDetailsLive && bExaminedLive
		? (Focus.LiveIid == LastLiveIid ? Focus.ExaminedLiveIid : Focus.LiveIid)
		: (bDetailsLive ? Focus.LiveIid : (bExaminedLive ? Focus.ExaminedLiveIid : 0));
	if (LiveIid > 0 && Gate.bSnapshotComplete && Gate.SecondsSinceAdminTargetUse >= AdminTargetHoldSeconds &&
		Now >= NextSubmissionSeconds && Now >= NextLiveSeconds)
	{
		NextLiveSeconds = Now + LiveRefreshSeconds;
		LastLiveIid = LiveIid;
		OutIid = LiveIid;
		return EAcBackgroundAppraisalHold::None;
	}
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
			if (bOutHover)
			{
				*bOutHover = true;
			}
			return EAcBackgroundAppraisalHold::None;
		}
		return Hold;
	}
	// The hovered item is what the player is reading now: it goes as soon as the hover delay has
	// passed, without waiting out the spacing.
	OutIid = PickFocused(Model, GetDwellingHoveredIid(Now), true, Now);
	if (OutIid != 0)
	{
		if (bOutHover)
		{
			*bOutHover = true;
		}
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
	// #8746: while the Character window's Cantrips page is open, appraise unappraised equipped items once.
	if (Focus.bSweepEquipped)
	{
		OutIid = PickEquipped(Model, Now);
		if (OutIid != 0)
		{
			return EAcBackgroundAppraisalHold::None;
		}
	}
	// #4783: the sweep of owned items waits for a window that shows them.
	if (Focus.bItemWindowShown)
	{
		OutIid = PickFocused(Model, Focus.SelectedIid, false, Now);
		if (OutIid == 0 && Focus.bSweepOpenContainer)
		{
			OutIid = PickOpenContainerMagic(Model, Now);
		}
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
	bInFlightHover = false;
	Deadline = Now + AckTimeoutSeconds;
}

void FAcBackgroundAppraisalQueue::NoteQueued(int64 Iid, double Now)
{
	Stage = EStage::AwaitingAnswer;
	InFlightIid = Iid;
	InFlightSeq = 0u;
	bInFlightHover = false;
	Deadline = Now + AnswerTimeoutSeconds;
}

void FAcBackgroundAppraisalQueue::NoteAwaitingSend(int64 Iid, bool bHover)
{
	Stage = EStage::AwaitingSend;
	InFlightIid = Iid;
	InFlightSeq = 0u;
	bInFlightHover = bHover;
	Deadline = 0.0;
}

void FAcBackgroundAppraisalQueue::NoteDispatched(int64 Iid, double Now)
{
	if (Stage == EStage::AwaitingSend && Iid != 0 && Iid == InFlightIid)
	{
		NoteQueued(Iid, Now);
	}
}

void FAcBackgroundAppraisalQueue::CancelAwaitingSend()
{
	if (Stage == EStage::AwaitingSend)
	{
		Stage = EStage::Idle;
		InFlightIid = 0;
		InFlightSeq = 0u;
		bInFlightHover = false;
		Deadline = 0.0;
	}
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
	if (Stage != EStage::Idle && Stage != EStage::AwaitingSend && Now >= Deadline)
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
	bInFlightHover = false;
	Deadline = 0.0;
	NextAllowedSeconds = Now + (Outcome == EOutcome::Refused ? RefusedRetrySeconds : SpacingSeconds);
	if (Outcome == EOutcome::Refused)
	{
		// #8646: a bridge that defers every request (an MCP hold) is not asked again at the live cadence either.
		NextLiveSeconds = FMath::Max(NextLiveSeconds, NextAllowedSeconds);
	}
}
