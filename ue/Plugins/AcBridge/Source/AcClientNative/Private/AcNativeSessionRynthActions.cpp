#include "AcNativeSessionWorker.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcRynthLink.h"
#include "AcCore/AcVendorTradeGameplay.h"
#include "AcNativeCombat.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeGameplay.h"
#include "AcNativeInventory.h"
#include "AcNativeRynthLink.h"
#include "AcNativeWireText.h"
#include "Misc/ScopeLock.h"

#include <algorithm>
#include <map>
#include <set>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeRynthActions, Log, All);

// Rynth's game actions (re/wire/native-rynthlink.md "Actions"): each one maps onto the session's own typed operation,
// with the same checks and pacing as the player's or a Decal plugin's. Nothing Rynth sends goes to the server raw.

using RynthActionStatus = AcCore::RynthLink::EActionStatus;
namespace RynthActionTypes = AcCore::RynthLink::ActionType;

static RynthActionStatus RynthStatusOf(EAcNativeGameplayResult Result)
{
	switch (Result)
	{
	case EAcNativeGameplayResult::Queued:
		return RynthActionStatus::Accepted;
	case EAcNativeGameplayResult::Busy:
	case EAcNativeGameplayResult::BusyCasting:
		return RynthActionStatus::Busy;
	default:
		return RynthActionStatus::Refused;
	}
}

static RynthActionStatus RynthStatusOf(AcDecal::EResult Result)
{
	switch (Result)
	{
	case AcDecal::EResult::Succeeded:
		return RynthActionStatus::Accepted;
	case AcDecal::EResult::Busy:
		return RynthActionStatus::Busy;
	default:
		return RynthActionStatus::Refused;
	}
}

// Longer than the combat bar's own waits for a stance (8 s) and an attack (15 s), which end the request first.
static constexpr double RynthCombatWaitSeconds = 20.0;

// Rynth opens the salvage panel when its items are still in the pack 3 s after it asked.
static constexpr double RynthSalvageHoldSeconds = 2.5;

// Rynth gives a weapon swap up 4 s after it asked for the hands to be emptied.
static constexpr double RynthStowHoldSeconds = 3.5;
static constexpr int32 MaxRynthHeldItems = 8;

// Unknown action types named in the log, per connection.
static constexpr int32 MaxRynthInvalidActionsLogged = 64;

static bool IsRynthUse(uint32 Type)
{
	return Type == RynthActionTypes::Use || Type == RynthActionTypes::UseWithTarget;
}

static bool IsRynthCast(uint32 Type)
{
	return Type == RynthActionTypes::CastUntargeted || Type == RynthActionTypes::CastTargeted;
}

static bool IsRynthCommerce(uint32 Type)
{
	switch (Type)
	{
	case RynthActionTypes::VendorBuy:
	case RynthActionTypes::VendorSell:
	case RynthActionTypes::TradeOpen:
	case RynthActionTypes::TradeAdd:
	case RynthActionTypes::TradeAccept:
	case RynthActionTypes::TradeDecline:
	case RynthActionTypes::TradeReset:
	case RynthActionTypes::TradeClose:
		return true;
	default:
		return false;
	}
}

// The player's own command for a recall, or null for any other action.
static const TCHAR* RynthRecallCommand(uint32 Type)
{
	switch (Type)
	{
	case RynthActionTypes::RecallLifestone:
		return TEXT("/lifestone");
	case RynthActionTypes::RecallMarketplace:
		return TEXT("/marketplace");
	case RynthActionTypes::RecallHouse:
		return TEXT("/house recall");
	case RynthActionTypes::RecallMansion:
		return TEXT("/house mansion_recall");
	case RynthActionTypes::RecallAllegianceHometown:
		return TEXT("/allegiance hometown");
	default:
		return nullptr;
	}
}

static uint32 RynthPayloadWord(const uint8_t* Payload, size_t Index)
{
	uint32 Word = 0;
	FMemory::Memcpy(&Word, Payload + Index * 4, 4);
	return Word;
}

// Whether a sent stance change or attack is the one Rynth asked for: its stance, or its target, height and power.
static bool IsRynthCombatSend(uint32 ActionType, uint32 Object, uint32 Second, float Power, const uint8_t* Payload,
	size_t Size)
{
	if (ActionType == RynthActionTypes::ChangeCombatMode)
	{
		return Size >= 4 && RynthPayloadWord(Payload, 0) == Second;
	}
	if (Size < 12)
	{
		return false;
	}
	float SentPower = 0.0f;
	const uint32 PowerBits = RynthPayloadWord(Payload, 2);
	FMemory::Memcpy(&SentPower, &PowerBits, 4);
	return RynthPayloadWord(Payload, 0) == Object && RynthPayloadWord(Payload, 1) == Second
		&& FMath::Abs(SentPower - Power) <= 0.01f;
}

void FAcNativeSessionWorker::PumpHeldRynthSalvage(double Now)
{
	if (!RynthHeldSalvage)
	{
		return;
	}
	RynthActionStatus Status = RynthActionStatus::Busy;
	if (Now < RynthHeldSalvage->Deadline)
	{
		RynthSend = {};
		RynthSend.bActive = true;
		Status = RunRynthAction(RynthHeldSalvage->Action, Now);
		RynthSend = {};
		if (Status == RynthActionStatus::Busy)
		{
			return;
		}
	}
	else
	{
		// Too late to send, even if it could go now: Rynth is about to open the panel with the same items.
		LogRynthSalvageUnsent(Status, RynthSalvageBusyReason);
	}
	if (RynthHeldSalvage->bTracked && RynthLink)
	{
		RynthLink->SendActionResult(RynthHeldSalvage->Id, Status, 0);
	}
	RynthHeldSalvage.Reset();
}

bool FAcNativeSessionWorker::HoldRynthItemAction(const FAcRynthLinkAction& Request, double Now)
{
	const bool bUse = Request.Action.Type == RynthActionTypes::Use;
	if ((!bUse && Request.Action.Type != RynthActionTypes::PutItemInContainer) || RynthHeldItems.Num() >= MaxRynthHeldItems ||
		RynthHeldItems.ContainsByPredicate([&Request](const FRynthHeldItem& Held)
		{
			return Held.Action.Object == Request.Action.Object;
		}))
	{
		return false;
	}
	{
		FScopeLock Lock(&UpdateMutex);
		if (bUse)
		{
			// A kit or potion asked for during a swing or shot goes once the server ends it, as retail would take it
			// (#9623): Rynth asks again only seconds later, which can miss every gap in a repeating attack.
			if (!Combat.IsAttacking() || !IsCarriedItemUse({AcCore::EInventoryIntent::Use, Request.Action.Object}))
			{
				return false;
			}
			LogUseWhileAttacking(TEXT("held for Rynth"), Request.Action.Object, Now);
			RynthHeldItems.Add({Request.Action, Request.Id, Request.bTracked, Now + AttackUseHoldSeconds});
			return true;
		}
		// Rynth empties both hands for a two-handed weapon with two moves in one go, never asks again, and wields only
		// when both are away (#9569). The game client sends such moves as they come; here the second waits for the first.
		const auto Item = WorldState.GetItems().find(Request.Action.Object);
		if (Item == WorldState.GetItems().end() || !Item->second.bWielded ||
			Item->second.ParentId != WorldState.GetPlayerId() ||
			(RynthHeldItems.IsEmpty() && !RynthHeldSalvage && !IsInventoryBusyLocked()))
		{
			return false;
		}
	}
	RynthHeldItems.Add({Request.Action, Request.Id, Request.bTracked, Now + RynthStowHoldSeconds});
	return true;
}

void FAcNativeSessionWorker::PumpHeldRynthItems(double Now)
{
	ExpireTimedOutAttack(Now);
	while (!RynthHeldItems.IsEmpty())
	{
		bool bBlocked = false;
		{
			FScopeLock Lock(&UpdateMutex);
			bBlocked = RynthHeldSalvage || IsInventoryBusyLocked() || Combat.IsAttacking();
		}
		RynthActionStatus Status = RynthActionStatus::Busy;
		if (!bBlocked)
		{
			RynthSend = {};
			RynthSend.bActive = true;
			Status = RunRynthAction(RynthHeldItems[0].Action, Now);
			RynthSend = {};
			if (RynthHeldItems[0].Action.Type == RynthActionTypes::Use && Status == RynthActionStatus::Accepted)
			{
				UE_LOG(LogAcNativeRynthActions, Log, TEXT("Rynth's use of item 0x%08x sent after waiting %.1f s for the attack to end"),
					RynthHeldItems[0].Action.Object, Now - (RynthHeldItems[0].Deadline - AttackUseHoldSeconds));
			}
		}
		else if (Now < RynthHeldItems[0].Deadline)
		{
			return;
		}
		else if (RynthHeldItems[0].Action.Type == RynthActionTypes::Use)
		{
			LogUseWhileAttacking(TEXT("refused for Rynth"), RynthHeldItems[0].Action.Object, Now);
			NotePluginRefusal({EAcNativePlugin::Rynth, TEXT("use"), RynthHeldItems[0].Action.Object, 0, true,
				TEXT("the attack or item action before it did not end in time")}, Now);
		}
		const FRynthHeldItem Held = RynthHeldItems[0];
		RynthHeldItems.RemoveAt(0);
		if (Held.bTracked && RynthLink)
		{
			RynthLink->SendActionResult(Held.Id, Status, 0);
		}
	}
}

void FAcNativeSessionWorker::RunRynthActions(const TArray<FAcRynthLinkAction>& Actions, double Now)
{
	// The held ones first: an action that came after them would take the item route again.
	PumpHeldRynthSalvage(Now);
	PumpHeldRynthItems(Now);
	for (const FAcRynthLinkAction& Request : Actions)
	{
		RynthActionStatus Status = RynthActionStatus::Refused;
		const bool bSalvage = Request.Action.Type == RynthActionTypes::Salvage;
		if (Request.bValid && bSalvage && RynthHeldSalvage)
		{
			Status = RynthActionStatus::Busy;
			LogRynthSalvageUnsent(Status, TEXT("an earlier one still waits to be sent"));
		}
		else if (Request.bValid && HoldRynthItemAction(Request, Now))
		{
			continue;
		}
		else if (Request.bValid)
		{
			// The action's game actions go out now, inside this call: what it sends is Rynth's, not the player's.
			RynthSend = {};
			RynthSend.bActive = true;
			Status = RunRynthAction(Request.Action, Now);
			const uint32 WaitingType = RynthSend.WaitingType;
			RynthSend = {};
			if (bSalvage && Status == RynthActionStatus::Busy)
			{
				// #9335: a pickup holds the item route for a second or two. Answered once it goes, or at the deadline.
				RynthHeldSalvage = FRynthHeldSalvage{Request.Action, Request.Id, Request.bTracked, Now + RynthSalvageHoldSeconds};
				continue;
			}
			if (WaitingType)
			{
				// The combat bar sends it once the character is ready: answered then (TakeRynthEcho), or refused.
				UE_LOG(LogAcNativeRynthActions, Verbose, TEXT("RynthLink: action 0x%04x waits for the combat bar"),
					Request.Action.Type);
				if (Request.bTracked)
				{
					RynthCombatResults.Add({Request.Id, WaitingType, Now + RynthCombatWaitSeconds, Request.Action.Object,
						Request.Action.Second, Request.Action.Power});
				}
				continue;
			}
		}
		else if (RynthInvalidActionsLogged.Num() < MaxRynthInvalidActionsLogged &&
			!RynthInvalidActionsLogged.Contains(Request.Action.Type))
		{
			// A type this client does not know, or a payload that does not fit it: a newer or broken Rynth. Each once.
			RynthInvalidActionsLogged.Add(Request.Action.Type);
			UE_LOG(LogAcNativeRynthActions, Warning, TEXT("RynthLink: refused action 0x%04x: not a type Rynth sends, or its payload does not fit."),
				Request.Action.Type);
		}
		if (Request.bValid && Status != RynthActionStatus::Accepted && IsRynthCommerce(Request.Action.Type))
		{
			NotePluginRefusal({EAcNativePlugin::Rynth, FString::Printf(TEXT("vendor or trade action 0x%04x"), Request.Action.Type),
				Request.Action.Object, 0, Status == RynthActionStatus::Busy,
				TEXT("the vendor or trade does not take it now")}, Now);
		}
		UE_LOG(LogAcNativeRynthActions, Verbose, TEXT("RynthLink: action 0x%04x -> status %u"), Request.Action.Type,
			static_cast<uint32>(Status));
		if (Request.bTracked && RynthLink)
		{
			// Accepted means sent to the server. Code 0: Rynth records a busy as AC's "You're too busy" and takes back a use's or a cast's busy count.
			RynthLink->SendActionResult(Request.Id, Status, 0);
		}
	}
}

RynthActionStatus FAcNativeSessionWorker::RunRynthAction(const AcCore::RynthLink::FAction& Action, double Now)
{
	if (bCloseRequested.load() || bCharacterLogoffRequested.load() || Phase != EAcNativeSessionPhase::InWorld)
	{
		return RynthActionStatus::Refused;
	}
	if (const TCHAR* Recall = RynthRecallCommand(Action.Type))
	{
		// As the typed command, behind the player's earlier lines; the server decides whether the recall starts.
		// A logoff starts under this lock: one that came since the check above drops the queue, so it is refused.
		FScopeLock Lock(&UpdateMutex);
		return bCharacterLogoffRequested.load() ? RynthActionStatus::Refused
			: RynthStatusOf(SubmitChatCommand(Recall, 0, true));
	}
	AcCore::FInventoryIntent Intent{};
	switch (Action.Type)
	{
	case RynthActionTypes::MeleeAttack:
	case RynthActionTypes::MissileAttack:
	{
		const RynthActionStatus Status = RunRynthAttack(Action, Now);
		return Status == RynthActionStatus::Accepted ? SendRynthCombat(Action.Type, Now) : Status;
	}
	case RynthActionTypes::CancelAttack:
	{
		{
			FScopeLock Lock(&UpdateMutex);
			Combat.ApplyInput({EAcNativeCombatInputKind::Cancel}, WorldState, PlayerMovement.GetCombatMotion(WorldState),
				SelectedObjectId, Now);
		}
		// Nothing to cancel sends nothing: refused.
		return SendRynthCombat(Action.Type, Now);
	}
	case RynthActionTypes::ChangeCombatMode:
	{
		{
			FScopeLock Lock(&UpdateMutex);
			switch (Combat.RequestMode(static_cast<AcCore::ECombatMode>(Action.Second), WorldState,
				PlayerMovement.GetCombatMotion(WorldState), Now))
			{
			case EAcNativeStanceRequest::Accepted:
				PublishedRequestedCombatMode = Combat.GetRequestedMode();
				break;
			case EAcNativeStanceRequest::Pending:
				return RynthActionStatus::Busy;
			default:
				return RynthActionStatus::Refused;
			}
		}
		return SendRynthCombat(Action.Type, Now);
	}
	case RynthActionTypes::Talk:
	case RynthActionTypes::Tell:
	case RynthActionTypes::Emote:
	case RynthActionTypes::SoulEmote:
		return RunRynthChat(Action);
	case RynthActionTypes::CastUntargeted:
	case RynthActionTypes::CastTargeted:
		return RynthStatusOf(SendSpellCast(Action.Second, Action.Object, nullptr, EAcNativePlugin::Rynth));
	case RynthActionTypes::Identify:
		return Action.Object && SubmitPluginAppraise(Action.Object, Now) ? RynthActionStatus::Accepted : RynthActionStatus::Refused;
	case RynthActionTypes::QueryHealth:
	{
		// The session queries the selected object's health itself (FAcNativeSelectionQueries) and the server's answers
		// reach Rynth as server messages. A query of anything else would take the server's one health target from it.
		FScopeLock Lock(&UpdateMutex);
		return !Action.Object || Action.Object == SelectedObjectId ? RynthActionStatus::Accepted : RynthActionStatus::Refused;
	}
	case RynthActionTypes::AnswerConfirmation:
	{
		const bool bAccepted = Action.Third != 0;
		AcDecal::EResult Result = ReplyToSocialConfirmation(Action.Object, Action.Second, bAccepted);
		if (Result == AcDecal::EResult::Unsupported)
		{
			Result = ReplyToCraftConfirmation(Action.Object, Action.Second, bAccepted);
		}
		if (Result == AcDecal::EResult::Unsupported)
		{
			Result = ReplyToServerQuestion(Action.Object, Action.Second, bAccepted);
		}
		return RynthStatusOf(Result);
	}
	case RynthActionTypes::Salvage:
		return RunRynthSalvage(Action, Now);
	case RynthActionTypes::VendorBuy:
	case RynthActionTypes::VendorSell:
		return RunRynthVendor(Action, Now);
	case RynthActionTypes::TradeOpen:
		return RunRynthTradeOpen(Action.Object, Now);
	case RynthActionTypes::TradeAdd:
	case RynthActionTypes::TradeAccept:
	case RynthActionTypes::TradeDecline:
	case RynthActionTypes::TradeReset:
	case RynthActionTypes::TradeClose:
		return RunRynthTrade(Action);
	case RynthActionTypes::RaiseVital:
	case RynthActionTypes::RaiseAttribute:
	case RynthActionTypes::RaiseSkill:
	case RynthActionTypes::TrainSkill:
		return RunRynthAdvance(Action, Now);
	case RynthActionTypes::Use:
		Intent = {AcCore::EInventoryIntent::Use, Action.Object};
		break;
	case RynthActionTypes::UseWithTarget:
		Intent = {AcCore::EInventoryIntent::UseOnTarget, Action.Object, Action.Second};
		break;
	case RynthActionTypes::Drop:
	{
		// The game's drop names only the item: the whole stack goes, where a smaller amount would be a split.
		FScopeLock Lock(&UpdateMutex);
		Intent.Kind = AcCore::EInventoryIntent::Drop;
		Intent.ItemId = Action.Object;
		Intent.Quantity = AcNativeStackCount(WorldState, Action.Object);
		break;
	}
	case RynthActionTypes::PutItemInContainer:
		Intent.Kind = AcCore::EInventoryIntent::Move;
		Intent.ItemId = Action.Object;
		Intent.DestinationId = Action.Second;
		Intent.Slot = static_cast<uint32>(Action.Placement);
		break;
	case RynthActionTypes::SplitToContainer:
		Intent.Kind = AcCore::EInventoryIntent::SplitToContainer;
		Intent.ItemId = Action.Object;
		Intent.DestinationId = Action.Second;
		Intent.Slot = static_cast<uint32>(Action.Placement);
		Intent.Quantity = static_cast<uint32>(Action.Amount);
		break;
	case RynthActionTypes::GetAndWield:
		Intent.Kind = AcCore::EInventoryIntent::WieldSlot;
		Intent.ItemId = Action.Object;
		Intent.Slot = Action.Second;
		break;
	case RynthActionTypes::MergeStacks:
		Intent.Kind = AcCore::EInventoryIntent::Merge;
		Intent.ItemId = Action.Object;
		Intent.TargetId = Action.Second;
		Intent.Quantity = static_cast<uint32>(Action.Amount);
		break;
	case RynthActionTypes::Give:
		Intent.Kind = AcCore::EInventoryIntent::Give;
		Intent.TargetId = Action.Object;
		Intent.ItemId = Action.Second;
		Intent.Quantity = static_cast<uint32>(Action.Amount);
		break;
	case RynthActionTypes::StopViewingContents:
		Intent = {AcCore::EInventoryIntent::CloseContainer, Action.Object};
		break;
	default:
		return RynthActionStatus::Refused;
	}
	return RunRynthInventory(Intent, Now);
}

RynthActionStatus FAcNativeSessionWorker::RunRynthInventory(const AcCore::FInventoryIntent& Intent, double Now)
{
	// The inventory route: one item action at a time, held as the player's own (RequestInventory), then planned and
	// sent at once rather than queued, so the answer is whether it went to the server.
	bool bRouteBusy = false;
	{
		FScopeLock Lock(&UpdateMutex);
		// An item action after a held salvage could move or use up its items.
		bRouteBusy = RynthHeldSalvage || IsInventoryBusyLocked();
		if (!bRouteBusy)
		{
			HoldInventoryLocked();
		}
	}
	if (bRouteBusy)
	{
		ShowInventoryFailure(Intent, AC_INVENTORY_ERROR_NATIVE_NOT_READY, RynthHeldSalvage ?
			TEXT("a salvage waits to be sent") : TEXT("another item action is still in progress"), Now);
		return RynthActionStatus::Busy;
	}
	SendInventory(FAcNativeInventoryCommand{Intent, 0}, Now);
	if (RynthSend.bSent)
	{
		// #9334: Rynth counts its use busy until a UseDone. The server sends none for a use that went as a move or a wield.
		const bool bUse = Intent.Kind == AcCore::EInventoryIntent::Use || Intent.Kind == AcCore::EInventoryIntent::UseOnTarget;
		const bool bSentUse = bUse && RynthSend.SentTypes.ContainsByPredicate(&IsRynthUse);
		bRynthAwaitsUseDone = bUse && !bSentUse;
		if (bUse)
		{
			RynthUseDeadline = bSentUse ? InventoryDeadline : 0.0;
		}
		return RynthActionStatus::Accepted;
	}
	if (RynthSend.InventoryError == AC_INVENTORY_ERROR_NONE || RynthSend.InventoryError == AC_INVENTORY_ERROR_NOT_IMPLEMENTED)
	{
		ShowInventoryFailure(Intent, AC_INVENTORY_ERROR_NOT_IMPLEMENTED, TEXT("nothing to send for it"), Now);
	}
	// Not sent: refused by the plan, completed locally, or not ready (attacking, or the use pacing).
	return RynthSend.InventoryError == AC_INVENTORY_ERROR_NATIVE_NOT_READY ? RynthActionStatus::Busy
		: RynthActionStatus::Refused;
}

RynthActionStatus FAcNativeSessionWorker::RunRynthVendor(const AcCore::RynthLink::FAction& Action, double Now)
{
	FAcNativeVendorCommand Order;
	Order.bSell = Action.Type == RynthActionTypes::VendorSell;
	{
		FScopeLock Lock(&UpdateMutex);
		const std::optional<AcCore::FVendorInfo>& Profile = WorldState.GetVendor();
		if (!Profile || Profile->VendorId != Vendor.Id || Vendor.Id != Action.Object)
		{
			return RynthActionStatus::Refused;
		}
		// Not behind a Use still awaiting its UseDone either: that one would end the order (HandleDecalVendorBuy).
		if (RynthHeldSalvage || bInventoryQueued || bUseDoneUncertain || Combat.IsAttacking())
		{
			return RynthActionStatus::Busy;
		}
		TArray<FAcNativeVendorStageLine> Lines;
		for (size_t Index = 0; Index < Action.Items.size(); ++Index)
		{
			const uint32 ItemId = Action.Items[Index];
			// The order goes beside the vendor window's lists, never through them. What the player put up for sale is theirs.
			if (Order.bSell && DecalVendorStage.VendorId == Vendor.Id && DecalVendorStage.Generation == Vendor.Generation
				&& DecalVendorStage.SellItems.ContainsByPredicate(
					[ItemId](const FAcNativeVendorStageLine& Line) { return Line.ItemId == ItemId; }))
			{
				return RynthActionStatus::Refused;
			}
			FAcNativeVendorStageLine& Line = Lines.AddDefaulted_GetRef();
			Line.ItemId = ItemId;
			Line.Quantity = Action.Amounts[Index];
		}
		Order.Order.VendorId = Vendor.Id;
		Order.SessionGeneration = Vendor.Generation;
		if (!Order.bSell)
		{
			// Refused when it is not the vendor's own currency.
			Order.Order.CurrencyDataId = Action.Second;
		}
		if (!FillVendorOrderLocked(Lines, Order))
		{
			return RynthActionStatus::Refused;
		}
		HoldInventoryLocked();
	}
	SendVendor(Order, Now);
	return RynthSend.bSent ? RynthActionStatus::Accepted : RynthActionStatus::Refused;
}

RynthActionStatus FAcNativeSessionWorker::RunRynthTradeOpen(uint32 TargetId, double Now)
{
	FAcNativeTradeCommand Command;
	{
		FScopeLock Lock(&UpdateMutex);
		if (Trade.bQueued)
		{
			return RynthActionStatus::Busy;
		}
		Command.Operation = AC_TRADE_OP_OPEN;
		Command.TargetId = TargetId;
		Command.SessionGeneration = WorldState.GetTrade().Generation;
		// Planned here too, so a refusal is not published as the trade window's.
		if (AcCore::PlanTradeAction(WorldState, AcCore::ETradeIntent::Open, TargetId, Command.SessionGeneration,
			AcCore::MaxTradeItems).Refusal != AcCore::ETradeRefusal::None)
		{
			return RynthActionStatus::Refused;
		}
		Trade.bQueued = true;
	}
	SendTrade(Command, Now);
	return RynthSend.bSent ? RynthActionStatus::Accepted : RynthActionStatus::Refused;
}

// Whether Rynth's side of a trade is the one the session shows: the same items, each once.
static bool IsSameTradeSide(const std::vector<uint32_t>& Asked, const std::map<uint32_t, uint32_t>& Offered)
{
	const std::set<uint32_t> Items(Asked.begin(), Asked.end());
	return Asked.size() == Offered.size() && Items.size() == Offered.size() &&
		std::all_of(Items.begin(), Items.end(), [&Offered](uint32_t Item) { return Offered.count(Item) != 0; });
}

RynthActionStatus FAcNativeSessionWorker::RunRynthTrade(const AcCore::RynthLink::FAction& Action)
{
	{
		FScopeLock Lock(&UpdateMutex);
		const AcCore::FShadowTrade& Shown = WorldState.GetTrade();
		// Rynth accepts the trade it saw: one that changed since, or a new one (the server's stamp), is not the one to
		// accept. An acceptance by the partner meanwhile, or another order of the same items, is the same deal.
		if (!Shown.PartnerId || (Action.Type == RynthActionTypes::TradeAccept && (Action.Object != Shown.PartnerId ||
			Action.Stamp != Shown.Stamp ||
			!IsSameTradeSide(Action.Items, Shown.SelfItems) || !IsSameTradeSide(Action.PartnerItems, Shown.PartnerItems))))
		{
			return RynthActionStatus::Refused;
		}
	}
	// A Decal plugin's operations: they do not wait for the server between one item and the next.
	AcDecal::FRequest Request{};
	switch (Action.Type)
	{
	case RynthActionTypes::TradeAdd:
		Request.Action = AcDecal::EAction::TradeAdd;
		Request.First = Action.Object;
		return RynthStatusOf(SendDecalTradeAdd(Request));
	case RynthActionTypes::TradeAccept:
		Request.Action = AcDecal::EAction::TradeAccept;
		break;
	case RynthActionTypes::TradeDecline:
		Request.Action = AcDecal::EAction::TradeDecline;
		break;
	case RynthActionTypes::TradeReset:
		Request.Action = AcDecal::EAction::TradeReset;
		break;
	default:
		Request.Action = AcDecal::EAction::TradeEnd;
		break;
	}
	return RynthStatusOf(SendDecalTradeOperation(Request));
}

void FAcNativeSessionWorker::FinishRynthUse()
{
	if (!bRynthAwaitsUseDone)
	{
		return;
	}
	bRynthAwaitsUseDone = false;
	if (RynthLink)
	{
		// No error: the server's own messages already said how the move went.
		const uint32 UseDone[] = {AcCore::GameEventMessageType, PlayerId, 0,
			static_cast<uint32>(AcCore::EInventoryEventType::UseDone), 0};
		RynthLink->SendServerMessage(UiQueue, reinterpret_cast<const uint8*>(UseDone), sizeof(UseDone));
	}
}

RynthActionStatus FAcNativeSessionWorker::RunRynthAttack(const AcCore::RynthLink::FAction& Action, double Now)
{
	FScopeLock Lock(&UpdateMutex);
	Combat.ObserveCombatMode(AcCore::GetPlayerCombatMode(WorldState),
		PlayerState ? AcCore::GetPlayerOptionBits(PlayerState->GetOptions()) : 0);
	const AcCore::ECombatMode Wanted = Action.Type == RynthActionTypes::MeleeAttack ? AcCore::ECombatMode::Melee
		: AcCore::ECombatMode::Missile;
	const AcCore::ECombatMode Requested = Combat.GetRequestedMode();
	const AcCore::ECombatMode Mode = Requested == AcCore::ECombatMode::Unknown ? AcCore::GetPlayerCombatMode(WorldState)
		: Requested;
	// The advanced combat interface attacks on release at the charge reached; Rynth's attack is a whole one at a
	// power, which only the ordinary interface's press and release give.
	if (Mode != Wanted || Combat.IsAdvancedCombat())
	{
		return RynthActionStatus::Refused;
	}
	// The ordinary interface attacks the selection and drops an attack whose target is no longer selected, so the
	// target becomes the shared selection (capability "select": Rynth and the player share a target).
	if (Action.Object != SelectedObjectId)
	{
		if (WorldState.GetObjects().count(Action.Object) == 0)
		{
			return RynthActionStatus::Refused;
		}
		ChangeSelectionLocked(Action.Object);
	}
	const AcCore::FCombatMotionState Motion = PlayerMovement.GetCombatMotion(WorldState);
	// Rynth's power is its own attack's, as a Decal plugin's is: the player's power slider stays put (#8316).
	Combat.RequestPluginAttackPower(Action.Power);
	if (Combat.ApplyInput({EAcNativeCombatInputKind::Press, Action.Second}, WorldState, Motion, SelectedObjectId, Now))
	{
		return Combat.IsAwaitingAttackReply() || Combat.IsAttacking() ? RynthActionStatus::Busy : RynthActionStatus::Refused;
	}
	// A press and release: the attack builds to the requested power and goes, as a tapped attack key's does.
	Combat.ApplyInput({EAcNativeCombatInputKind::Release}, WorldState, Motion, SelectedObjectId, Now);
	PublishedRequestedCombatMode = Combat.GetRequestedMode();
	return RynthActionStatus::Accepted;
}

RynthActionStatus FAcNativeSessionWorker::SendRynthCombat(uint32 ActionType, double Now)
{
	// The combat bar's step now, inside Rynth's action, so what can go goes at once.
	PumpCombat(Now);
	if (RynthSend.SentTypes.Contains(ActionType))
	{
		return RynthActionStatus::Accepted;
	}
	FScopeLock Lock(&UpdateMutex);
	const bool bWaiting = ActionType == RynthActionTypes::ChangeCombatMode ? Combat.GetRequestedMode() != AcCore::ECombatMode::Unknown
		: ActionType != RynthActionTypes::CancelAttack && Combat.IsAttackPending();
	if (bWaiting)
	{
		RynthSend.WaitingType = ActionType;
	}
	// Not waiting and not sent: the stance was already the one asked for, or there was nothing to cancel.
	return RynthActionStatus::Refused;
}

void FAcNativeSessionWorker::ExpireRynthCombatResults(double Now)
{
	if (RynthCombatResults.IsEmpty())
	{
		return;
	}
	bool bModeWaiting = false;
	bool bAttackWaiting = false;
	{
		FScopeLock Lock(&UpdateMutex);
		bModeWaiting = Combat.GetRequestedMode() != AcCore::ECombatMode::Unknown;
		bAttackWaiting = Combat.IsAttackPending();
	}
	for (int32 Index = RynthCombatResults.Num() - 1; Index >= 0; --Index)
	{
		const FRynthCombatResult& Result = RynthCombatResults[Index];
		const bool bStillWaiting = Result.ActionType == RynthActionTypes::ChangeCombatMode ? bModeWaiting : bAttackWaiting;
		if (bStillWaiting && Now < Result.Deadline)
		{
			continue;
		}
		// The combat bar dropped it unsent (the stance was not confirmed, the target or stance changed).
		if (RynthLink)
		{
			RynthLink->SendActionResult(Result.Id, RynthActionStatus::Refused, 0);
		}
		RynthCombatResults.RemoveAt(Index);
	}
}

RynthActionStatus FAcNativeSessionWorker::RunRynthChat(const AcCore::RynthLink::FAction& Action)
{
	if (Action.Type == RynthActionTypes::Talk && !Action.Text.empty() && Action.Text[0] == '@')
	{
		// RynthHost sends a plugin's "/command" as a Talk of "@command" (#9569). Retail's own commands (a recall, a
		// ping) are the client's to run, as for a typed line; any other goes on to the server as this Talk.
		const FString CommandText = AcDecodeNativeWireText(Action.Text);
		UE_LOG(LogAcNativeRynthActions, Log, TEXT("A RynthCore plugin sent the command %s."),
			*GetCommandWord(CommandText));
		FScopeLock Lock(&UpdateMutex);
		// The player's /retell stays with the player's own last tell, as it does for Rynth's Tell action.
		const FString PlayerTellRecipient = LastNamedTellRecipient;
		const EAcNativeGameplayResult Result = bCharacterLogoffRequested.load() ? EAcNativeGameplayResult::Unavailable
			: SubmitChatCommand(CommandText, 0, true);
		LastNamedTellRecipient = PlayerTellRecipient;
		if (Result == EAcNativeGameplayResult::Queued && FAcNativeQuestListFilter::IsRequest(CommandText))
		{
			QuestList.NotePluginRequest(FPlatformTime::Seconds());
		}
		// A typed line takes printable characters only; Rynth's text may be any bytes.
		if (Result != EAcNativeGameplayResult::InvalidText)
		{
			return RynthStatusOf(Result);
		}
	}
	FAcNativeChatCommand Command;
	Command.Text = AcDecodeNativeWireText(Action.Text);
	Command.bFromPlugin = true;
	if (Action.Type == RynthActionTypes::Tell)
	{
		Command.Recipient = AcDecodeNativeWireText(Action.Name);
	}
	else if (Action.Type == RynthActionTypes::Emote)
	{
		Command.Emote = EAcNativeEmote::Text;
	}
	else if (Action.Type == RynthActionTypes::SoulEmote)
	{
		Command.Emote = EAcNativeEmote::Soul;
	}
	// Straight to the gameplay queue: Rynth's line is not parsed as a typed one, nor offered to Rynth or Decal again,
	// and a tell does not become the player's retell target.
	FScopeLock Lock(&UpdateMutex);
	return RynthStatusOf(GameplayCommands.Enqueue(MoveTemp(Command)));
}

bool FAcNativeSessionWorker::TakeRynthEcho(const std::vector<uint8_t>& Message)
{
	uint32 ActionType = 0;
	const uint8_t* Payload = nullptr;
	size_t PayloadSize = 0;
	if (!AcCore::RynthLink::SplitGameAction(Message.data(), Message.size(), ActionType, Payload, PayloadSize))
	{
		return false;
	}
	// A combat action of Rynth's that waited for the combat bar went now.
	const int32 Waiting = RynthCombatResults.IndexOfByPredicate(
		[ActionType](const FRynthCombatResult& Result) { return Result.ActionType == ActionType; });
	if (Waiting != INDEX_NONE)
	{
		// The bar holds one stance change and one attack: this send is that one, as Rynth asked for it or changed.
		const FRynthCombatResult& Result = RynthCombatResults[Waiting];
		const bool bAsAsked = IsRynthCombatSend(Result.ActionType, Result.Object, Result.Second, Result.Power, Payload,
			PayloadSize);
		if (RynthLink)
		{
			RynthLink->SendActionResult(Result.Id, bAsAsked ? RynthActionStatus::Accepted : RynthActionStatus::Refused, 0);
		}
		RynthCombatResults.RemoveAt(Waiting);
	}
	if (!RynthSend.bActive)
	{
		return false;
	}
	RynthSend.bSent = true;
	RynthSend.SentTypes.Add(ActionType);
	// Rynth counts its own uses and casts busy already; its other actions are reported as the player's are.
	return IsRynthUse(ActionType) || IsRynthCast(ActionType);
}
