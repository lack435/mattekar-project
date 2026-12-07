#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END
#include "AcHousingModel.generated.h"

class UAcHousingDomain;

USTRUCT(BlueprintType)
struct FAcHousingPaymentValue
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Housing") int32 Wcid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Housing") int64 Required = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Housing") int64 Paid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Housing") FString SingularName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Housing") FString PluralName;

	int64 Remaining() const { return FMath::Max<int64>(0, Required - Paid); }
	FString DisplayName() const { return Required == 1 ? SingularName : PluralName; }
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcHousingChanged);

USTRUCT(BlueprintType)
struct FAcHousingGuestValue
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Housing") int64 Iid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Housing") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Housing") bool bStorage = false;
};

/** Immutable ADR 0038 mod-facing view of client-authoritative housing state. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcHousingModel : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int32 GetHousingModelVersion() const { return 4; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool IsComplete() const { return bComplete; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool HasHouse() const { return bHasHouse; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetGeneration() const { return Generation; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetPurchaseTime() const { return PurchaseTime; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetMaintenanceTime() const { return MaintenanceTime; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int32 GetHouseType() const { return HouseType; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int32 GetMaintenanceStateValue() const { return MaintenanceStateValue; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetCellId() const { return CellId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") FVector GetOriginMeters() const { return OriginMeters; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int32 GetHookVisibility() const { return HookVisibility; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetHookGeneration() const { return HookGeneration; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") TArray<FAcHousingPaymentValue> GetPurchaseRequirements() const { return PurchaseRequirements; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") TArray<FAcHousingPaymentValue> GetMaintenanceRequirements() const { return MaintenanceRequirements; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool IsContextActive() const { return bContextActive; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetProfileGeneration() const { return ProfileGeneration; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetMarkerIid() const { return MarkerIid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetPlayerIid() const { return PlayerIid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetContextOwnerIid() const { return ContextOwnerIid; }
	/** The marker's owner name as the game gave it (v111); empty when it gave none. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") FString GetContextOwnerName() const { return ContextOwnerName; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int32 GetContextHouseType() const { return ContextHouseType; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int32 GetMinimumLevel() const { return MinimumLevel; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") TArray<FAcHousingPaymentValue> GetContextPurchaseRequirements() const { return ContextPurchaseRequirements; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") TArray<FAcHousingPaymentValue> GetContextMaintenanceRequirements() const { return ContextMaintenanceRequirements; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool IsOperationPending() const { return bOperationPending; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") FString GetOperationMessage() const { return OperationMessage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool IsAccessValid() const { return bAccessValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") int64 GetAccessGeneration() const { return AccessGeneration; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool IsOpenHouse() const { return bOpenHouse; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool HasAllegianceGuestAccess() const { return bAllegianceGuest; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") bool HasAllegianceStorageAccess() const { return bAllegianceStorage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Housing") TArray<FAcHousingGuestValue> GetGuests() const { return Guests; }

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Housing")
	FOnAcHousingChanged OnHousingChanged;

private:
	friend class UAcHousingDomain;
	/** Automation tests populate the model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	void ReplaceSnapshot(uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid,
		uint64 InGeneration, bool bInHasHouse, uint32 InPurchaseTime,
		uint32 InMaintenanceTime, uint32 InHouseType, uint32 InMaintenanceFree,
		uint32 InCellId, const FVector& InOriginMeters, uint32 InHookVisibility,
		uint64 InHookGeneration,
		TArray<FAcHousingPaymentValue>&& InPurchase,
		TArray<FAcHousingPaymentValue>&& InMaintenance);
	void SetUnavailable();
	void ReplaceProfile(uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid,
		uint64 InGeneration, bool bInActive, uint32 InMarkerIid, uint32 InHouseId,
		uint32 InOwnerIid, const FString& InOwnerName, uint32 InHouseType, uint32 InMinLevel,
		TArray<FAcHousingPaymentValue>&& InPurchase,
		TArray<FAcHousingPaymentValue>&& InMaintenance);
	void SetProfileUnavailable();
	void SetOperationState(bool bInPending, const FString& InMessage);
	void ReplaceAccess(uint32 InBridgeEpoch, uint32 InPlayerEpoch,
		uint32 InPlayerIid, uint64 InGeneration, bool bInOpenHouse,
		bool bInAllegianceGuest, bool bInAllegianceStorage,
		TArray<FAcHousingGuestValue>&& InGuests);
	void SetAccessUnavailable();

	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bComplete = false;
	UPROPERTY(Transient) bool bHasHouse = false;
	UPROPERTY(Transient) int32 MaintenanceStateValue = 0;
	UPROPERTY(Transient) int64 Generation = 0;
	UPROPERTY(Transient) int64 PurchaseTime = 0;
	UPROPERTY(Transient) int64 MaintenanceTime = 0;
	UPROPERTY(Transient) int32 HouseType = 0;
	UPROPERTY(Transient) int64 CellId = 0;
	UPROPERTY(Transient) FVector OriginMeters = FVector::ZeroVector;
	UPROPERTY(Transient) int32 HookVisibility = AC_HOUSING_HOOK_VISIBILITY_UNKNOWN;
	UPROPERTY(Transient) int64 HookGeneration = 0;
	UPROPERTY(Transient) TArray<FAcHousingPaymentValue> PurchaseRequirements;
	UPROPERTY(Transient) TArray<FAcHousingPaymentValue> MaintenanceRequirements;
	UPROPERTY(Transient) bool bContextActive = false;
	UPROPERTY(Transient) int64 ProfileGeneration = 0;
	UPROPERTY(Transient) int64 MarkerIid = 0;
	UPROPERTY(Transient) int64 ContextOwnerIid = 0;
	UPROPERTY(Transient) FString ContextOwnerName;
	UPROPERTY(Transient) int32 ContextHouseType = 0;
	UPROPERTY(Transient) int32 MinimumLevel = 0;
	UPROPERTY(Transient) TArray<FAcHousingPaymentValue> ContextPurchaseRequirements;
	UPROPERTY(Transient) TArray<FAcHousingPaymentValue> ContextMaintenanceRequirements;
	UPROPERTY(Transient) bool bOperationPending = false;
	UPROPERTY(Transient) FString OperationMessage;
	UPROPERTY(Transient) bool bAccessValid = false;
	UPROPERTY(Transient) int64 AccessGeneration = 0;
	UPROPERTY(Transient) bool bOpenHouse = false;
	UPROPERTY(Transient) bool bAllegianceGuest = false;
	UPROPERTY(Transient) bool bAllegianceStorage = false;
	UPROPERTY(Transient) TArray<FAcHousingGuestValue> Guests;
	uint32 ContextHouseId = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
};
