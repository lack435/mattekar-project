#include "AcNativeContracts.h"
#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"

#include "AcCore/AcContractTable.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

// #5403: the player's contract trackers for retail's Contracts tab, and its Abandon (CM_Social::Event_AbandonContract).
// The shadow state keeps the trackers; the worker stamps each row's receipt, as retail's tracker table does.

bool FAcNativeSession::CopyContracts(uint32& InOutRevision, FAcNativeContracts& Out) const
{
	return Worker && Worker->CopyContracts(InOutRevision, Out);
}

EAcNativeGameplayResult FAcNativeSession::RequestAbandonContract(uint32 ContractId)
{
	return Worker ? Worker->RequestAbandonContract(ContractId) : EAcNativeGameplayResult::Unavailable;
}

bool FAcNativeSessionWorker::CopyContracts(uint32& InOutRevision, FAcNativeContracts& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	const uint32 Player = WorldState.GetPlayerId();
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !Player || ContractRevision == InOutRevision)
	{
		return false;
	}
	// The receipts are on the platform clock; the game clock is it plus the server's offset, as the frame's game time.
	const double Offset = ServerClockOffset.value_or(0.0);
	Out = {};
	Out.PlayerId = Player;
	Out.ClientTime = FPlatformTime::Seconds() + Offset;
	Out.bHasTable = WorldState.GetContracts().HasTable();
	for (const auto& [Id, Tracker] : WorldState.GetContracts().GetTrackers())
	{
		FAcNativeContractRow& Row = Out.Rows.AddDefaulted_GetRef();
		Row.ContractId = Id;
		Row.Stage = Tracker.Stage;
		Row.TimeWhenDone = Tracker.TimeWhenDone;
		Row.TimeWhenRepeats = Tracker.TimeWhenRepeats;
		Row.TimeOfServerUpdate = ContractReceipts.FindRef(Id) + Offset;
	}
	InOutRevision = ContractRevision;
	return true;
}

void FAcNativeSessionWorker::ObserveContractsLocked(const AcCore::FInboundMessage& Message, double Now)
{
	const bool bTable = std::holds_alternative<AcCore::FContractTrackerTable>(Message.Payload);
	const AcCore::FContractTrackerUpdate* Changed = std::get_if<AcCore::FContractTrackerUpdate>(&Message.Payload);
	if (!bTable && !Changed)
	{
		return;
	}
	// A table replaces every row; an update adds, changes or removes one. Each row it brings arrived now.
	const AcCore::FContractTrackerState& Contracts = WorldState.GetContracts();
	if (bTable)
	{
		ContractReceipts.Reset();
		for (const auto& [Id, Tracker] : Contracts.GetTrackers())
		{
			ContractReceipts.Add(Id, Now);
		}
	}
	else if (Contracts.GetTrackers().count(Changed->Tracker.ContractId) != 0)
	{
		ContractReceipts.Add(Changed->Tracker.ContractId, Now);
	}
	else
	{
		ContractReceipts.Remove(Changed->Tracker.ContractId);
	}
	if (++ContractRevision == 0)
	{
		++ContractRevision;
	}
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestAbandonContract(uint32 ContractId)
{
	FScopeLock Lock(&UpdateMutex);
	return ContractId && !bCloseRequested.load() && Update.Phase == EAcNativeSessionPhase::InWorld
		? GameplayCommands.Enqueue(FAcNativeAbandonContractCommand{ContractId}) : EAcNativeGameplayResult::Unavailable;
}

bool FAcNativeSessionWorker::SendAbandonContract(uint32 ContractId)
{
	// No confirmation and no local removal: the server's 0x0315 delete removes the row.
	const uint32 Sequence = LastActionSequence.load() + 1u;
	const std::array<uint8, 16> Message = AcCore::EncodeAbandonContract(Sequence, ContractId);
	return SendGameAction(Sequence, {Message.begin(), Message.end()});
}
