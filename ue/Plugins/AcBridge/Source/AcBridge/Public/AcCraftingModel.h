#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcCraftingModel.generated.h"

class UAcCraftingDomain;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcCraftingChanged);

/** Immutable mod-facing view of the ADR 0040 UST session and local staging. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcCraftingModel : public UObject
{
	GENERATED_BODY()
public:
	/**
	 * v4 adds bounded result history for the current player/bridge session; v5 drops the
	 * use-on proposal (an item used on a target goes through target mode, ADR 0040).
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") int32 GetCraftingModelVersion() const { return 5; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") bool IsSessionOpen() const { return bSessionOpen; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") bool IsStagingOnly() const { return bStagingOnly; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") int64 GetPlayerIid() const { return PlayerIid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") int64 GetToolIid() const { return ToolIid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") int64 GetSessionGeneration() const { return SessionGeneration; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") TArray<int64> GetStagedIids() const { return StagedIids; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") FString GetStatusMessage() const { return StatusMessage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Crafting") TArray<FString> GetResultHistory() const { return ResultHistory; }

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Crafting")
	FOnAcCraftingChanged OnCraftingChanged;

private:
	friend class UAcCraftingDomain;
	/** Automation tests populate the model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	friend class FAcCraftingResultHistoryTest;
	static constexpr int32 MaxResultHistoryEntries = 8;
	void ReplaceSession(uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid,
		uint32 InSessionGeneration, uint32 InToolIid, bool bInOpen, bool bInStagingOnly);
	void ReplaceStaging(const TArray<int64>& InStagedIids, const FString& InStatus);
	void AppendResultHistory(const FString& Summary);
	void ReplaceLatestResultHistory(const FString& Summary);
	void SetPresentedOpen(bool bOpen);
	void SetUnavailable();

	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bSessionOpen = false;
	UPROPERTY(Transient) bool bStagingOnly = true;
	UPROPERTY(Transient) int64 ToolIid = 0;
	UPROPERTY(Transient) int64 SessionGeneration = 0;
	UPROPERTY(Transient) TArray<int64> StagedIids;
	UPROPERTY(Transient) FString StatusMessage;
	UPROPERTY(Transient) TArray<FString> ResultHistory;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
};
