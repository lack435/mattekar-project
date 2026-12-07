#include "AcJournalModel.h"

#include "AcRetailContracts.h"
#include "HAL/PlatformTime.h"

TArray<FAcContractValue> UAcJournalModel::GetContracts() const
{
	TArray<FAcContractValue> Values = Contracts;
	for (FAcContractValue& Value : Values)
	{
		Value.Status = GetContractStatus(Value);
	}
	return Values;
}

FString UAcJournalModel::GetContractStatus(const FAcContractValue& Contract) const
{
	if (Contract.Stage != EAcContractStage::DoneOrPendingRepeat)
	{
		return Contract.Status;
	}
	const double Elapsed = FMath::Max(0.0, FPlatformTime::Seconds() - ObservedSeconds);
	return AcRetailContracts::FormatRepeatStatus(Contract.bRepeatable, Contract.bHasRepeatCountdown
		? TOptional<double>(Contract.RepeatRemainingSeconds - Elapsed) : TOptional<double>());
}

void UAcJournalModel::ReplaceContracts(
	uint32 InPlayerIid, uint32 InActionBridgeEpoch,
	uint32 InActionPlayerEpoch, uint64 InGeneration, bool bInComplete,
	bool bInOverflow, TArray<FAcContractValue>&& InContracts, double AgeSeconds)
{
	const int64 PreviousGeneration = Generation;
	if (ContractOperationStatus != EAcContractOperationStatus::Pending &&
		PreviousGeneration > 0 && static_cast<int64>(InGeneration) > PreviousGeneration)
	{
		ContractOperationStatus = EAcContractOperationStatus::Idle;
		PendingContractId = 0;
		ContractOperationMessage.Reset();
	}
	bConnected = true;
	bValid = true;
	bComplete = bInComplete;
	bOverflow = bInOverflow;
	PlayerObjectId = static_cast<int64>(InPlayerIid);
	ActionBridgeEpoch = static_cast<int64>(InActionBridgeEpoch);
	ActionPlayerEpoch = static_cast<int64>(InActionPlayerEpoch);
	Generation = static_cast<int64>(InGeneration);
	Contracts = MoveTemp(InContracts);
	ObservedSeconds = FPlatformTime::Seconds() - FMath::Max(0.0, AgeSeconds);
	StatusMessage.Reset();
	OnJournalChanged.Broadcast();
}

void UAcJournalModel::RebaseContractTimers(double AgeSeconds)
{
	ObservedSeconds = FPlatformTime::Seconds() - FMath::Max(0.0, AgeSeconds);
}

void UAcJournalModel::SetUnavailable(const FString& Message)
{
	const bool bChanged = bConnected || bValid || bComplete || bOverflow ||
		PlayerObjectId != 0 || ActionBridgeEpoch != 0 || ActionPlayerEpoch != 0 ||
		Generation != 0 || !Contracts.IsEmpty() ||
		StatusMessage != Message;
	bConnected = false;
	bValid = false;
	bComplete = false;
	bOverflow = false;
	PlayerObjectId = 0;
	ActionBridgeEpoch = 0;
	ActionPlayerEpoch = 0;
	Generation = 0;
	Contracts.Reset();
	StatusMessage = Message;
	if (bChanged) OnJournalChanged.Broadcast();
}

void UAcJournalModel::SetContractOperation(
	EAcContractOperationStatus InStatus, int64 InContractId, const FString& InMessage)
{
	ContractOperationStatus = InStatus;
	PendingContractId = InStatus == EAcContractOperationStatus::Pending
		? InContractId : 0;
	ContractOperationMessage = InMessage;
	OnJournalChanged.Broadcast();
}

void UAcJournalModel::ReplacePages(uint32 InPlayerIid, TArray<FAcJournalPageValue>&& InPages,
	int32 InCurrentPage, bool bInWritable, const FString& InStatus)
{
	Pages = MoveTemp(InPages);
	CurrentPageNumber = FMath::Clamp(InCurrentPage, 1, FMath::Max(1, Pages.Num()));
	bPagesWritable = bInWritable;
	PageStatusMessage = InStatus;
	PageOwnerObjectId = static_cast<int64>(InPlayerIid);
	++PageRevision;
	OnJournalChanged.Broadcast();
}

void UAcJournalModel::ClearPages()
{
	const bool bChanged = !Pages.IsEmpty() || CurrentPageNumber != 1 ||
		bPagesWritable || !PageStatusMessage.IsEmpty();
	Pages.Reset();
	CurrentPageNumber = 1;
	bPagesWritable = false;
	PageStatusMessage.Reset();
	PageOwnerObjectId = 0;
	if (bChanged) ++PageRevision;
	if (bChanged) OnJournalChanged.Broadcast();
}
