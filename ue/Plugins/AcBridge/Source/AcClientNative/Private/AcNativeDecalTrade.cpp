#include "AcNativeSessionWorker.h"

#include "AcCore/AcVendorTradeGameplay.h"
#include "Misc/ScopeLock.h"

AcDecal::EResult FAcNativeSessionWorker::SendDecalTradeOperation(const AcDecal::FRequest& Request)
{
	using AcDecal::EAction;
	using AcDecal::EResult;
	if (Request.First || Request.Second || Request.Third || Request.ConfirmationRecord ||
		Request.Quantity || Request.AutoStack)
	{
		return EResult::InvalidArgument;
	}
	AcCore::ETradeIntent Intent = AcCore::ETradeIntent::Accept;
	switch (Request.Action)
	{
	case EAction::TradeAccept: Intent = AcCore::ETradeIntent::Accept; break;
	case EAction::TradeDecline: Intent = AcCore::ETradeIntent::Decline; break;
	case EAction::TradeReset: Intent = AcCore::ETradeIntent::Reset; break;
	case EAction::TradeEnd: Intent = AcCore::ETradeIntent::Close; break;
	default: return EResult::Unsupported;
	}
	AcCore::FTradeDecision Decision{};
	{
		FScopeLock Lock(&UpdateMutex);
		if (Intent != AcCore::ETradeIntent::Close && (Trade.bQueued || Trade.bRequiresClose))
		{
			return EResult::Busy;
		}
		Decision = AcCore::PlanDecalTradeOperation(WorldState, Intent);
	}
	if (Decision.Refusal != AcCore::ETradeRefusal::None)
	{
		return EResult::Refused;
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	if (!SendGameAction(Sequence, AcCore::EncodeInventoryAction(Sequence, Decision.Type, Decision.Payload)))
	{
		return EResult::Unavailable;
	}
	if (Intent == AcCore::ETradeIntent::Accept || Intent == AcCore::ETradeIntent::Decline)
	{
		FScopeLock Lock(&UpdateMutex);
		if (WorldState.SetLocalTradeAccepted(Intent == AcCore::ETradeIntent::Accept))
		{
			++Trade.Revision;
		}
	}
	return EResult::Succeeded;
}

AcDecal::EResult FAcNativeSessionWorker::SendDecalTradeAdd(const AcDecal::FRequest& Request)
{
	using AcDecal::EResult;
	if (!Request.First || Request.Second || Request.Third || Request.ConfirmationRecord ||
		Request.Quantity || Request.AutoStack)
	{
		return EResult::InvalidArgument;
	}
	AcCore::FTradeDecision Decision{};
	{
		FScopeLock Lock(&UpdateMutex);
		if (Trade.bQueued || Trade.bRequiresClose)
		{
			return EResult::Busy;
		}
		Decision = AcCore::PlanDecalTradeAdd(WorldState, Request.First);
	}
	if (Decision.Refusal != AcCore::ETradeRefusal::None)
	{
		return EResult::Refused;
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	// Raw SDK dispatch has no local offer prediction or pending ACK: closed requests receive none.
	return SendGameAction(Sequence, AcCore::EncodeInventoryAction(Sequence, Decision.Type, Decision.Payload))
		? EResult::Succeeded : EResult::Unavailable;
}
