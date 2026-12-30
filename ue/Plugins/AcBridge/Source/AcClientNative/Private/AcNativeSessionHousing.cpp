#include "AcNativeSessionWorker.h"

#include "AcCore/AcHousingActions.h"
#include "AcNativeSession.h"
#include "AcNativeWireText.h"
#include "Containers/StringConv.h"
#include "Misc/ScopeLock.h"

bool FAcNativeSessionWorker::CopyHousingProfile(uint32& InOutRevision, FAcNativeHousingProfile& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && Housing.CopyProfile(WorldState, InOutRevision, Out);
}

bool FAcNativeSessionWorker::CopyHousingState(uint32& InOutRevision, FAcNativeHousingState& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && Housing.CopyState(WorldState, InOutRevision, Out);
}

bool FAcNativeSessionWorker::CopyHousingAccess(uint32& InOutRevision, FAcNativeHousingAccess& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld &&
		Housing.CopyAccess(WorldState.GetPlayerId(), InOutRevision, Out);
}

void FAcNativeSessionWorker::DismissHousing(uint32 MarkerId)
{
	FScopeLock Lock(&UpdateMutex);
	Housing.Dismiss(MarkerId);
}

bool FAcNativeSessionWorker::RequestHousingPayment(const FAcNativeHousingPayment& Payment)
{
	FScopeLock Lock(&UpdateMutex);
	if (!Payment.RequestId || bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld ||
		Housing.IsBusy() || GameplayCommands.Enqueue(Payment) != EAcNativeGameplayResult::Queued)
	{
		return false;
	}
	Housing.SetQueued(true);
	return true;
}

bool FAcNativeSessionWorker::TakeHousingResult(uint64 RequestId, FAcNativeHousingResult& Out)
{
	FScopeLock Lock(&UpdateMutex);
	return Housing.TakeResult(RequestId, Out);
}

bool FAcNativeSessionWorker::RequestHousingManagement(const FAcNativeHousingManagement& Request)
{
	FScopeLock Lock(&UpdateMutex);
	if (!Request.RequestId || bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld ||
		Housing.IsBusy() || GameplayCommands.Enqueue(Request) != EAcNativeGameplayResult::Queued)
	{
		return false;
	}
	Housing.SetQueued(true);
	return true;
}

void FAcNativeSessionWorker::TickHousing(double Now)
{
	uint32 RefreshMarker = 0;
	bool bRefreshAccess = false;
	bool bQueryOwnership = false;
	{
		FScopeLock Lock(&UpdateMutex);
		RefreshMarker = Housing.Tick(WorldState, PlayerMovement, MovementSnapshot, Now);
		bQueryOwnership = Housing.TakeInitialOwnershipQuery();
		bRefreshAccess = Housing.TakeAccessRefresh(Now);
	}
	if (bQueryOwnership && !bCloseRequested.load())
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		const std::array<uint8, 12> Query = AcCore::EncodeQueryHouse(Sequence);
		SendGameAction(Sequence, {Query.begin(), Query.end()});
	}
	if (RefreshMarker)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		const std::array<uint8, 16> Query = AcCore::EncodeQueryLord(Sequence, RefreshMarker);
		SendGameAction(Sequence, std::vector<uint8>(Query.begin(), Query.end()));
	}
	if (bRefreshAccess && !bCloseRequested.load())
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		const std::array<uint8, 12> Query = AcCore::EncodeRequestFullGuestList(Sequence);
		SendGameAction(Sequence, {Query.begin(), Query.end()});
	}
}

void FAcNativeSessionWorker::ObserveAvailableHousesLocked(const AcCore::FInboundMessage& Message)
{
	const AcCore::FHousingEvent* Event = std::get_if<AcCore::FHousingEvent>(&Message.Payload);
	const std::optional<AcCore::FAvailableHouses>& Houses = WorldState.GetHousing().Available;
	if (Phase != EAcNativeSessionPhase::InWorld || !PlayerId || Message.ObjectId != PlayerId ||
		!Event || Event->Type != AcCore::EHousingEventType::AvailableHouses || !Houses)
	{
		return;
	}

	const std::string Text = AcCore::FormatAvailableHouses(*Houses);
	FAcNativeGameplayText Line;
	Line.Text = AcDecodeNativeWireText(Text);
	Line.ChatType = 0;
	// Keep the reply together across the bounded UI event queue.
	AppendUiEvent({MoveTemp(Line)});
}

void FAcNativeSessionWorker::SendHousingPayment(const FAcNativeHousingPayment& Payment, double Now)
{
	{
		FScopeLock Lock(&UpdateMutex);
		if (!Housing.BeginPayment(WorldState, Payment, Now))
		{
			return;
		}
	}
	const AcCore::EHousingActionType Type = Payment.Action == AC_HOUSING_ACTION_BUY
		? AcCore::EHousingActionType::BuyHouse : AcCore::EHousingActionType::RentHouse;
	const uint32 Sequence = LastActionSequence.load() + 1u;
	if (!SendGameAction(Sequence, AcCore::EncodeHousePayment(Sequence, Type, Payment.MarkerId,
		Payment.Items.GetData(), static_cast<uint32>(Payment.Items.Num()))))
	{
		FScopeLock Lock(&UpdateMutex);
		Housing.FinishPayment(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED);
	}
}

void FAcNativeSessionWorker::SendHousingManagement(const FAcNativeHousingManagement& Request, double Now)
{
	TArray<FAcNativeHousingManagement> Steps;
	{
		FScopeLock Lock(&UpdateMutex);
		if (!Housing.BeginManagement(Request, PlayerId))
		{
			return;
		}
		Steps = Housing.GetManagementSteps();
	}
	if (Request.Action == AcCore::EHousingActionType::AbandonHouse)
	{
		BeginClientQuestion(EAcNativeClientQuestionAction::AbandonHouse, Now, Request.RequestId);
		return;
	}
	bool bSent = true;
	for (const FAcNativeHousingManagement& Step : Steps)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		bSent = bSent && SendGameAction(Sequence,
			AcCore::EncodeHousingManagement(Sequence, Step.Action, Step.bValue ? 1 : 0, Step.Name));
	}
	FScopeLock Lock(&UpdateMutex);
	if (bSent)
	{
		Housing.MarkManagementDispatched(Now);
	}
	else
	{
		Housing.FinishManagement(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED);
	}
}

bool FAcNativeSession::CopyHousingProfile(uint32& InOutRevision, FAcNativeHousingProfile& Out) const
{
	return Worker && Worker->CopyHousingProfile(InOutRevision, Out);
}

bool FAcNativeSession::CopyHousingState(uint32& InOutRevision, FAcNativeHousingState& Out) const
{
	return Worker && Worker->CopyHousingState(InOutRevision, Out);
}

bool FAcNativeSession::CopyHousingAccess(uint32& InOutRevision, FAcNativeHousingAccess& Out) const
{
	return Worker && Worker->CopyHousingAccess(InOutRevision, Out);
}

void FAcNativeSession::DismissHousing(uint32 MarkerId)
{
	if (Worker)
	{
		Worker->DismissHousing(MarkerId);
	}
}

bool FAcNativeSession::RequestHousingPayment(const FAcNativeHousingPayment& Payment)
{
	return Worker && Worker->RequestHousingPayment(Payment);
}

bool FAcNativeSession::RequestHousingManagement(const FAcNativeHousingManagement& Request)
{
	return Worker && Worker->RequestHousingManagement(Request);
}

bool FAcNativeSession::TakeHousingResult(uint64 RequestId, FAcNativeHousingResult& Out)
{
	return Worker && Worker->TakeHousingResult(RequestId, Out);
}
