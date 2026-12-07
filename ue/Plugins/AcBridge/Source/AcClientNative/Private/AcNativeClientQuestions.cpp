#include "AcNativeSessionWorker.h"

#include "AcCore/AcHousingActions.h"
#include "AcCore/AcPlayerStateActions.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "ac_bridge_protocol.h"
#include "ac_server_dialog_policy.h"

static constexpr uint32 SuicideAction = 0x0279;
static constexpr uint32 PlayerKillerAltarFlag = 0x0400;
static constexpr uint32 NonPlayerKillerAltarFlag = 0x0800;
static constexpr uint32 VolatileRareFlag = 0x10000000;
static constexpr size_t InstanceTimestamp = 8;
static constexpr double HouseQuerySeconds = 8.0;

void FAcNativeSessionWorker::BeginClientQuestion(EAcNativeClientQuestionAction Action, double Now,
	uint64 HousingRequestId)
{
	if (Action == EAcNativeClientQuestionAction::Suicide)
	{
		FClientQuestion Question;
		PublishClientQuestion(Question, "Kill your character? You may drop items and incur a vitae penalty.");
	}
	else if (Action == EAcNativeClientQuestionAction::AbandonHouse)
	{
		bool bCanQuery = false;
		{
			FScopeLock Lock(&UpdateMutex);
			bCanQuery = !AbandonHouseQueryDeadline &&
				(HousingRequestId ? Housing.HasManagementRequest(HousingRequestId) : !Housing.IsBusy());
		}
		if (!bCanQuery)
		{
			SettleAbandonQuestion(HousingRequestId, AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED);
			return;
		}
		const uint32 Sequence = LastActionSequence.load() + 1u;
		const std::array<uint8, 12> Message = AcCore::EncodeQueryHouse(Sequence);
		if (SendGameAction(Sequence, {Message.begin(), Message.end()}))
		{
			AbandonHouseQueryDeadline = Now + HouseQuerySeconds;
			AbandonHouseQueryRequestId = HousingRequestId;
			bAbandonHousePromptPending = true;
		}
		else
		{
			SettleAbandonQuestion(HousingRequestId, AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED);
		}
	}
}

void FAcNativeSessionWorker::SettleAbandonQuestion(uint64 RequestId, uint32 ResultState, uint32 ResultError)
{
	if (RequestId)
	{
		FScopeLock Lock(&UpdateMutex);
		if (Housing.HasManagementRequest(RequestId))
		{
			Housing.FinishManagement(ResultState, ResultError);
		}
	}
}

void FAcNativeSessionWorker::ObserveAbandonHouseQuery(const AcCore::FInboundMessage& Message)
{
	if (!AbandonHouseQueryDeadline || Message.ObjectId != PlayerId ||
		!std::holds_alternative<AcCore::FHousingEvent>(Message.Payload) ||
		(Message.Type.Event != static_cast<uint32>(AcCore::EHousingEventType::HouseData) &&
			Message.Type.Event != static_cast<uint32>(AcCore::EHousingEventType::HouseStatus)))
	{
		return;
	}
	AbandonHouseQueryDeadline = 0.0;
	const uint64 RequestId = AbandonHouseQueryRequestId;
	AbandonHouseQueryRequestId = 0;
	if (!bAbandonHousePromptPending)
	{
		return;
	}
	bAbandonHousePromptPending = false;
	const std::optional<AcCore::FHouseData>& House = WorldState.GetHousing().Data;
	if (!House)
	{
		SettleAbandonQuestion(RequestId, AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_PROFILE_UNAVAILABLE);
		PostGameplayNotice(TEXT("You do not own a house."));
		return;
	}
	FClientQuestion Question;
	Question.Action = EAcNativeClientQuestionAction::AbandonHouse;
	Question.HousingRequestId = RequestId;
	Question.PurchaseTime = House->PurchaseTime;
	Question.HousePosition = House->Position;
	PublishClientQuestion(Question, "Do you really want to abandon your house? Any items in the house (on hooks or in storage) will stay with the house, and you will lose access to them.");
}

void FAcNativeSessionWorker::ExpireAbandonHouseQuery(double Now)
{
	if (AbandonHouseQueryDeadline && Now >= AbandonHouseQueryDeadline)
	{
		AbandonHouseQueryDeadline = 0.0;
		const uint64 RequestId = AbandonHouseQueryRequestId;
		AbandonHouseQueryRequestId = 0;
		if (bAbandonHousePromptPending)
		{
			bAbandonHousePromptPending = false;
			SettleAbandonQuestion(RequestId, AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_TIMEOUT);
			PostGameplayNotice(TEXT("The server did not confirm which house you own."));
		}
	}
}

bool FAcNativeSessionWorker::ConfirmItemUse(const FAcNativeInventoryCommand& Command)
{
	// ItemHolder::UseObject asks before using an altar, and before using a volatile rare when Confirm Volatile Rare
	// Use (player option 45) is on; yes uses it.
	const auto Found = WorldState.GetObjects().find(Command.Intent.ItemId);
	const AcCore::FCreateObject* Object = Found == WorldState.GetObjects().end() ? nullptr : &Found->second.Description;
	const uint32 Flags = Object ? Object->Weenie.DescriptionFlags : 0;
	const bool bIsPlayerKiller = (Flags & PlayerKillerAltarFlag) != 0;
	const bool bIsAltar = bIsPlayerKiller || (Flags & NonPlayerKillerAltarFlag) != 0;
	// Only a use the item answers itself; a rare picked up or wielded by this use is not asked about.
	const bool bIsVolatileRare = !bIsAltar && (Flags & VolatileRareFlag) != 0 &&
		PendingInventory.Type == AcCore::EInventoryActionType::Use;
	if (Command.ConfirmedUseInstance)
	{
		if (Object && (bIsAltar || bIsVolatileRare) &&
			Object->Physics.Timestamps[InstanceTimestamp] == *Command.ConfirmedUseInstance)
		{
			return false;
		}
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0,
			bIsVolatileRare ? TEXT("That item is no longer available.") : TEXT("That altar is no longer available."));
		return true;
	}
	bool bConfirmRare = false;
	if (bIsVolatileRare)
	{
		FScopeLock Lock(&UpdateMutex);
		bConfirmRare = IsPlayerOptionEnabled(AcCore::ConfirmVolatileRareUseOptionId);
	}
	if (!Object || (!bIsAltar && !bConfirmRare))
	{
		return false;
	}
	FClientQuestion Question;
	Question.Action = EAcNativeClientQuestionAction::UseConfirmedItem;
	Question.ObjectId = Command.Intent.ItemId;
	Question.Instance = Object->Physics.Timestamps[InstanceTimestamp];
	PublishClientQuestion(Question, bConfirmRare ? "Are you sure you want to use this rare item?"
		: bIsPlayerKiller
		? "Become a player killer? You will be able to fight other player killers, and they can attack you."
		: "Stop being a player killer? You will lose the ability to fight other player killers.");
	FinishInventory(AC_INVENTORY_OPERATION_CANCELLED, AC_INVENTORY_ERROR_NONE, 0);
	return true;
}

void FAcNativeSessionWorker::PublishClientQuestion(FClientQuestion Question, const char* Prompt)
{
	// The query has no reply token. Drain it before sending another one, even when its prompt was superseded.
	FScopeLock Lock(&UpdateMutex);
	const uint64 PreviousHousingRequest = bAbandonHousePromptPending && AbandonHouseQueryRequestId
		? AbandonHouseQueryRequestId : ClientQuestion ? ClientQuestion->HousingRequestId : 0;
	bAbandonHousePromptPending = false;
	if (PreviousHousingRequest && PreviousHousingRequest != Question.HousingRequestId &&
		Housing.HasManagementRequest(PreviousHousingRequest))
	{
		Housing.FinishManagement(AC_HOUSING_ACTION_STATE_NONE, AC_HOUSING_ACTION_ERROR_NONE);
	}
	AcServerDialog_CloseOfKind(ServerDialogs, AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, 0, 0);
	Question.Serial = AcServerDialog_Append(ServerDialogs, AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, 0, 0,
		Prompt, static_cast<uint32>(strlen(Prompt)));
	ClientQuestion = Question;
	++ServerDialogs.seq;
}

bool FAcNativeSessionWorker::AnswerClientQuestion(const FClientQuestion& Question, bool bAccepted)
{
	if (!bAccepted)
	{
		SettleAbandonQuestion(Question.HousingRequestId, AC_HOUSING_ACTION_STATE_NONE, AC_HOUSING_ACTION_ERROR_NONE);
		return true;
	}
	switch (Question.Action)
	{
	case EAcNativeClientQuestionAction::Suicide:
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		const uint32 Words[] = {AcCore::GameActionMessageType, Sequence, SuicideAction};
		const uint8* Bytes = reinterpret_cast<const uint8*>(Words);
		return SendGameAction(Sequence, {Bytes, Bytes + sizeof(Words)});
	}
	case EAcNativeClientQuestionAction::UseConfirmedItem:
	{
		const AcCore::FInventoryIntent Intent{AcCore::EInventoryIntent::Use, Question.ObjectId};
		FScopeLock Lock(&UpdateMutex);
		if (IsInventoryBusyLocked() || bCloseRequested.load())
		{
			return false;
		}
		const FAcNativeInventoryCommand Use{Intent, 0, Question.Instance};
		if (GameplayCommands.Enqueue(Use) != EAcNativeGameplayResult::Queued)
		{
			return false;
		}
		HoldInventoryLocked();
		return true;
	}
	case EAcNativeClientQuestionAction::AbandonHouse:
	case EAcNativeClientQuestionAction::ConfirmAbandonHouse:
	{
		const std::optional<AcCore::FHouseData>& House = WorldState.GetHousing().Data;
		const AcCore::FObjectPosition& Position = Question.HousePosition;
		if (!House || House->PurchaseTime != Question.PurchaseTime || House->Position.CellId != Position.CellId ||
			House->Position.Origin.X != Position.Origin.X || House->Position.Origin.Y != Position.Origin.Y ||
			House->Position.Origin.Z != Position.Origin.Z)
		{
			SettleAbandonQuestion(Question.HousingRequestId, AC_HOUSING_ACTION_STATE_FAILED,
				AC_HOUSING_ACTION_ERROR_STALE_PROFILE);
			PostGameplayNotice(TEXT("The house you were confirming is no longer yours."));
			return true;
		}
		{
			FScopeLock Lock(&UpdateMutex);
			if (Question.HousingRequestId ? !Housing.HasManagementRequest(Question.HousingRequestId) : Housing.IsBusy())
			{
				return true;
			}
		}
		if (Question.Action == EAcNativeClientQuestionAction::AbandonHouse)
		{
			FClientQuestion FinalQuestion = Question;
			FinalQuestion.Action = EAcNativeClientQuestionAction::ConfirmAbandonHouse;
			PublishClientQuestion(FinalQuestion, "Are you absolutely certain you wish to abandon your house? Click yes only if you are sure!");
			return true;
		}
		const uint32 Sequence = LastActionSequence.load() + 1u;
		const std::array<uint8, 12> Message = AcCore::EncodeAbandonHouse(Sequence);
		const bool bSent = SendGameAction(Sequence, {Message.begin(), Message.end()});
		if (bSent && Question.HousingRequestId)
		{
			{
				FScopeLock Lock(&UpdateMutex);
				Housing.MarkManagementDispatched(FPlatformTime::Seconds());
			}
			const uint32 QuerySequence = LastActionSequence.load() + 1u;
			const std::array<uint8, 12> Query = AcCore::EncodeQueryHouse(QuerySequence);
			SendGameAction(QuerySequence, {Query.begin(), Query.end()});
		}
		else if (!bSent)
		{
			SettleAbandonQuestion(Question.HousingRequestId, AC_HOUSING_ACTION_STATE_FAILED,
				AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED);
		}
		return bSent;
	}
	}
	return false;
}
