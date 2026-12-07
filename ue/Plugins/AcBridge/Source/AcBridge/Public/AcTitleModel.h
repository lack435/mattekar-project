#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcTitleModel.generated.h"

class UAcTitleDomain;

UENUM(BlueprintType)
enum class EAcTitleOperationStatus : uint8
{
	Idle,
	Pending,
	Succeeded,
	Failed,
	Indeterminate,
};

USTRUCT(BlueprintType)
struct FAcTitleValue
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Titles") int32 Id = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Titles") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Titles") bool bCurrent = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcTitlesChanged);

/** Immutable ADR 0036 mod-facing title state; mutations route back through its domain. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcTitleModel : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") int32 GetTitleModelVersion() const { return 1; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") bool IsComplete() const { return bComplete; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") bool HasStaticCatalog() const { return bCatalogValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") int64 GetGeneration() const { return Generation; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") int32 GetCurrentTitleId() const { return CurrentTitleId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") FString GetCurrentTitleName() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") TArray<FAcTitleValue> GetTitles() const { return Titles; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") EAcTitleOperationStatus GetOperationStatus() const { return OperationStatus; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") FString GetOperationMessage() const { return OperationMessage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") bool IsOperationPending() const { return OperationStatus == EAcTitleOperationStatus::Pending; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Titles") bool CanSelectTitle(int32 TitleId, FString& OutReason) const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Titles") bool SelectTitle(int32 TitleId);

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Titles")
	FOnAcTitlesChanged OnTitlesChanged;

private:
	friend class UAcTitleDomain;
	/** Automation tests populate the model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	void ReplaceSnapshot(uint32 InBridgeEpoch, uint32 InPlayerEpoch,
		uint32 InPlayerIid, uint64 InGeneration, uint32 InCurrentTitleId,
		TArray<FAcTitleValue>&& InTitles, bool bInCatalogValid);
	void SetUnavailable(bool bInCatalogValid);
	void SetOperation(EAcTitleOperationStatus InStatus, const FString& InMessage);

	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bComplete = false;
	UPROPERTY(Transient) bool bCatalogValid = false;
	UPROPERTY(Transient) int64 Generation = 0;
	UPROPERTY(Transient) int32 CurrentTitleId = 0;
	UPROPERTY(Transient) TArray<FAcTitleValue> Titles;
	UPROPERTY(Transient) EAcTitleOperationStatus OperationStatus = EAcTitleOperationStatus::Idle;
	UPROPERTY(Transient) FString OperationMessage;
	TWeakObjectPtr<UAcTitleDomain> OwnerDomain;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
};
