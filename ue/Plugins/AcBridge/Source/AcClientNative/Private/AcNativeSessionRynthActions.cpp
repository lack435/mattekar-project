#include "AcNativeSessionWorker.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcCrafting.h"
#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcRynthLink.h"
#include "AcNativeCombat.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeGameplay.h"
#include "AcNativeRynthLink.h"
#include "Misc/ScopeLock.h"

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

// The game's strings are Latin-1: each byte is its own code point.
static FString RynthLatin1(const std::string& Text)
{
	FString Out;
	Out.Reserve(static_cast<int32>(Text.size()));
	for (const char Character : Text)
	{
		Out.AppendChar(static_cast<TCHAR>(static_cast<uint8>(Character)));
	}
	return Out;
}

static bool IsRynthUse(uint32 Type)
{
	return Type == RynthActionTypes::Use || Type == RynthActionTypes::UseWithTarget;
}

static bool IsRynthCast(uint32 Type)
{
	return Type == RynthActionTypes::CastUntargeted || Type == RynthActionTypes::CastTargeted;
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

void FAcNativeSessionWorker::RunRynthActions(const TArray<FAcRynthLinkAction>& Actions, double Now)
{
	for (const FAcRynthLinkAction& Request : Actions)
	{
		RynthActionStatus Status = RynthActionStatus::Refused;
		if (Request.bValid)
		{
			// The action's game actions go out now, inside this call: what it sends is Rynth's, not the player's.
			RynthSend = {};
			RynthSend.bActive = true;
			Status = RunRynthAction(Request.Action, Now);
			const uint32 WaitingType = RynthSend.WaitingType;
			RynthSend = {};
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
		else if (!bRynthInvalidActionLogged)
		{
			// A type Rynth's spec does not list, or a payload that does not fit it: a newer or broken Rynth.
			bRynthInvalidActionLogged = true;
			UE_LOG(LogAcNativeRynthActions, Warning, TEXT("RynthLink: refused action 0x%04x: not a type Rynth sends, or its payload does not fit."),
				Request.Action.Type);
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
		return RynthStatusOf(SendSpellCast(Action.Second, Action.Object));
	case RynthActionTypes::Identify:
		return Action.Object && SendAppraise(Action.Object) ? RynthActionStatus::Accepted : RynthActionStatus::Refused;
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
	case RynthActionTypes::Use:
		Intent = {AcCore::EInventoryIntent::Use, Action.Object};
		break;
	case RynthActionTypes::UseWithTarget:
		Intent = {AcCore::EInventoryIntent::UseOnTarget, Action.Object, Action.Second};
		break;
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
	{
		FScopeLock Lock(&UpdateMutex);
		if (IsInventoryBusyLocked())
		{
			return RynthActionStatus::Busy;
		}
		HoldInventoryLocked();
	}
	SendInventory(FAcNativeInventoryCommand{Intent, 0}, Now);
	if (RynthSend.bSent)
	{
		return RynthActionStatus::Accepted;
	}
	// Not sent: refused by the plan, completed locally, or not ready (attacking, or the use pacing).
	return RynthSend.InventoryError == AC_INVENTORY_ERROR_NATIVE_NOT_READY ? RynthActionStatus::Busy
		: RynthActionStatus::Refused;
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
	// Rynth's power stands as the requested power, as a Decal plugin's does.
	Combat.ApplyInput({EAcNativeCombatInputKind::Power, 0, Action.Power}, WorldState, Motion, SelectedObjectId, Now);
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
	FAcNativeChatCommand Command;
	Command.Text = RynthLatin1(Action.Text);
	if (Action.Type == RynthActionTypes::Tell)
	{
		Command.Recipient = RynthLatin1(Action.Name);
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

RynthActionStatus FAcNativeSessionWorker::RunRynthSalvage(const AcCore::RynthLink::FAction& Action, double Now)
{
	FAcNativeSalvageCommand Command;
	{
		FScopeLock Lock(&UpdateMutex);
		// Rynth salvages with the tool whose salvage panel is open (it uses the tool first, as a player does).
		if (!SalvageTool || SalvageTool != Action.Object || !WorldState.IsItemOwned(SalvageTool))
		{
			return RynthActionStatus::Refused;
		}
		if (SalvageRequest.IsSet() || IsInventoryBusyLocked())
		{
			return RynthActionStatus::Busy;
		}
		// Items the player staged are the player's: Rynth's salvage does not replace them. Nothing changes if any of
		// Rynth's items cannot be staged.
		if (!Salvage.GetStagedItems().empty())
		{
			return RynthActionStatus::Refused;
		}
		const AcCore::FSalvagePanel Previous = Salvage;
		for (const uint32 ItemId : Action.Items)
		{
			FString Reason;
			if (!StageSalvageItemLocked(ItemId, false, false, Reason))
			{
				Salvage = Previous;
				return RynthActionStatus::Refused;
			}
		}
		// Held as QueueSalvageLocked holds the player's, then sent at once.
		SalvageRequest = 0;
		Command.PanelGeneration = SalvageGeneration;
	}
	SendSalvage(Command, Now);
	if (RynthSend.bSent)
	{
		return RynthActionStatus::Accepted;
	}
	// Unsent: the panel is left as it was, empty.
	FScopeLock Lock(&UpdateMutex);
	const std::vector<uint32> Staged = Salvage.GetStagedItems();
	for (const uint32 ItemId : Staged)
	{
		Salvage.Remove(ItemId);
	}
	return RynthActionStatus::Refused;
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
