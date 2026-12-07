#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcJournalModel.generated.h"

UENUM(BlueprintType)
enum class EAcContractStage : uint8
{
	Unknown = 0,
	Available = 1,
	InProgress = 2,
	DoneOrPendingRepeat = 3,
	ProgressCounter = 4,
};

UENUM(BlueprintType)
enum class EAcContractOperationStatus : uint8
{
	Idle = 0,
	Pending = 1,
	Succeeded = 2,
	Failed = 3,
	Indeterminate = 4,
};

USTRUCT(BlueprintType)
struct FAcContractValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") int64 ContractId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") int32 RawStage = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") EAcContractStage Stage = EAcContractStage::Unknown;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") int32 ProgressCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") bool bMetadataAvailable = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") bool bTimed = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") bool bTimerFinished = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") double TimerRemainingSeconds = 0.0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString Status;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString ContactName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString ContactLocation;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString QuestLocation;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString Detail;
	bool bRepeatable = false;
	bool bHasRepeatCountdown = false;
	double RepeatRemainingSeconds = 0.0;
};

USTRUCT(BlueprintType)
struct FAcJournalPageValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") int32 PageNumber = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString Label;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString Title;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") FString Notes;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") bool bTimerRunning = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") int64 TimerEndUtc = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") int32 Days = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") int32 Hours = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") int32 Minutes = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") bool bLocationSet = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") double EastWest = 0.0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Journal") double NorthSouth = 0.0;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FAcOnJournalChanged);

/** ADR 0037 Blueprint-facing, client-authoritative Contracts model. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcJournalModel final : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int32 GetJournalModelVersion() const { return 1; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") bool IsConnected() const { return bConnected; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") bool IsComplete() const { return bComplete; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") bool IsOverflowed() const { return bOverflow; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int64 GetPlayerObjectId() const { return PlayerObjectId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int64 GetGeneration() const { return Generation; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int64 GetActionBridgeEpoch() const { return ActionBridgeEpoch; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int64 GetActionPlayerEpoch() const { return ActionPlayerEpoch; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") TArray<FAcContractValue> GetContracts() const;
	const TArray<FAcContractValue>& GetContractValues() const { return Contracts; }
	/** A row's displayed status, with its repeat countdown aged from the snapshot's clock basis. */
	FString GetContractStatus(const FAcContractValue& Contract) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") FString GetStatusMessage() const { return StatusMessage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") TArray<FAcJournalPageValue> GetPages() const { return Pages; }
	const TArray<FAcJournalPageValue>& GetPageValues() const { return Pages; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int32 GetCurrentPageNumber() const { return CurrentPageNumber; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") bool ArePagesWritable() const { return bPagesWritable; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") FString GetPageStatusMessage() const { return PageStatusMessage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") EAcContractOperationStatus GetContractOperationStatus() const { return ContractOperationStatus; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") FString GetContractOperationMessage() const { return ContractOperationMessage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int64 GetPendingContractId() const { return PendingContractId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int64 GetPageRevision() const { return PageRevision; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Journal") int64 GetPageOwnerObjectId() const { return PageOwnerObjectId; }
	/**
	 * Platform seconds at which the client took the current contracts' TimerRemainingSeconds: their
	 * basis. The snapshot's arrival less its age (#2384), so a reader that starts after the journal
	 * was published (a PIE restart) does not show the full time left again.
	 */
	double GetObservedSeconds() const { return ObservedSeconds; }

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Journal") FAcOnJournalChanged OnJournalChanged;

private:
	friend class UAcJournalDomain;
	/** Automation tests populate the model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	/** AgeSeconds: how long before now the client took the contracts' TimerRemainingSeconds (#2384). */
	void ReplaceContracts(uint32 InPlayerIid, uint32 InActionBridgeEpoch,
		uint32 InActionPlayerEpoch, uint64 InGeneration, bool bInComplete,
		bool bInOverflow, TArray<FAcContractValue>&& InContracts, double AgeSeconds);
	/** The contracts' timers were taken AgeSeconds before now (#2384): no other change, no broadcast. */
	void RebaseContractTimers(double AgeSeconds);
	void SetUnavailable(const FString& Message);
	void SetContractOperation(EAcContractOperationStatus InStatus,
		int64 InContractId, const FString& InMessage);
	void ReplacePages(uint32 InPlayerIid, TArray<FAcJournalPageValue>&& InPages, int32 InCurrentPage,
		bool bInWritable, const FString& InStatus);
	void ClearPages();

	UPROPERTY(Transient) bool bConnected = false;
	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bComplete = false;
	UPROPERTY(Transient) bool bOverflow = false;
	UPROPERTY(Transient) int64 PlayerObjectId = 0;
	UPROPERTY(Transient) int64 Generation = 0;
	UPROPERTY(Transient) int64 ActionBridgeEpoch = 0;
	UPROPERTY(Transient) int64 ActionPlayerEpoch = 0;
	UPROPERTY(Transient) FString StatusMessage;
	UPROPERTY(Transient) TArray<FAcContractValue> Contracts;
	UPROPERTY(Transient) TArray<FAcJournalPageValue> Pages;
	UPROPERTY(Transient) int32 CurrentPageNumber = 1;
	UPROPERTY(Transient) bool bPagesWritable = false;
	UPROPERTY(Transient) FString PageStatusMessage;
	UPROPERTY(Transient) EAcContractOperationStatus ContractOperationStatus =
		EAcContractOperationStatus::Idle;
	UPROPERTY(Transient) int64 PendingContractId = 0;
	UPROPERTY(Transient) FString ContractOperationMessage;
	UPROPERTY(Transient) int64 PageRevision = 0;
	UPROPERTY(Transient) int64 PageOwnerObjectId = 0;
	double ObservedSeconds = 0.0;
};
