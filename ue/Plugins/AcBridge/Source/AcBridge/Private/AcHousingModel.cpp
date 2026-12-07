#include "AcHousingModel.h"

void UAcHousingModel::ReplaceSnapshot(
	uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid,
	uint64 InGeneration, bool bInHasHouse, uint32 InPurchaseTime,
	uint32 InMaintenanceTime, uint32 InHouseType, uint32 InMaintenanceFree,
	uint32 InCellId, const FVector& InOriginMeters, uint32 InHookVisibility,
	uint64 InHookGeneration,
	TArray<FAcHousingPaymentValue>&& InPurchase,
	TArray<FAcHousingPaymentValue>&& InMaintenance)
{
	const int64 NewGeneration = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	const bool bNotify = !bValid || Generation != NewGeneration ||
		bHasHouse != bInHasHouse || HookVisibility != static_cast<int32>(InHookVisibility);
	bValid = true;
	bComplete = true;
	bHasHouse = bInHasHouse;
	MaintenanceStateValue = static_cast<int32>(InMaintenanceFree);
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerIid = InPlayerIid;
	Generation = NewGeneration;
	PurchaseTime = static_cast<int64>(InPurchaseTime);
	MaintenanceTime = static_cast<int64>(InMaintenanceTime);
	HouseType = static_cast<int32>(InHouseType);
	CellId = static_cast<int64>(InCellId);
	OriginMeters = InOriginMeters;
	HookVisibility = static_cast<int32>(InHookVisibility);
	HookGeneration = InHookGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InHookGeneration) : MAX_int64;
	PurchaseRequirements = MoveTemp(InPurchase);
	MaintenanceRequirements = MoveTemp(InMaintenance);
	if (bNotify) { OnHousingChanged.Broadcast(); }
}

void UAcHousingModel::SetUnavailable()
{
	const bool bChanged = bValid || bComplete || bHasHouse || Generation != 0 ||
		HookVisibility != AC_HOUSING_HOOK_VISIBILITY_UNKNOWN || HookGeneration != 0 ||
		PurchaseRequirements.Num() != 0 ||
		MaintenanceRequirements.Num() != 0;
	bValid = false;
	bComplete = false;
	bHasHouse = false;
	MaintenanceStateValue = 0;
	BridgeEpoch = 0;
	PlayerEpoch = 0;
	PlayerIid = 0;
	Generation = 0;
	PurchaseTime = 0;
	MaintenanceTime = 0;
	HouseType = 0;
	CellId = 0;
	OriginMeters = FVector::ZeroVector;
	HookVisibility = AC_HOUSING_HOOK_VISIBILITY_UNKNOWN;
	HookGeneration = 0;
	PurchaseRequirements.Reset();
	MaintenanceRequirements.Reset();
	SetProfileUnavailable();
	SetAccessUnavailable();
	if (bChanged) { OnHousingChanged.Broadcast(); }
}

void UAcHousingModel::ReplaceProfile(
	uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid,
	uint64 InGeneration, bool bInActive, uint32 InMarkerIid, uint32 InHouseId,
	uint32 InOwnerIid, const FString& InOwnerName, uint32 InHouseType, uint32 InMinLevel,
	TArray<FAcHousingPaymentValue>&& InPurchase,
	TArray<FAcHousingPaymentValue>&& InMaintenance)
{
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerIid = InPlayerIid;
	bContextActive = bInActive;
	ProfileGeneration = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	MarkerIid = static_cast<int64>(InMarkerIid);
	ContextHouseId = InHouseId;
	ContextOwnerIid = static_cast<int64>(InOwnerIid);
	ContextOwnerName = InOwnerName;
	ContextHouseType = static_cast<int32>(InHouseType);
	MinimumLevel = static_cast<int32>(InMinLevel);
	ContextPurchaseRequirements = MoveTemp(InPurchase);
	ContextMaintenanceRequirements = MoveTemp(InMaintenance);
	OnHousingChanged.Broadcast();
}

void UAcHousingModel::SetProfileUnavailable()
{
	const bool bChanged = bContextActive || ProfileGeneration != 0 || MarkerIid != 0 ||
		ContextPurchaseRequirements.Num() != 0 || ContextMaintenanceRequirements.Num() != 0 ||
		bOperationPending || !OperationMessage.IsEmpty();
	bContextActive = false;
	ProfileGeneration = 0;
	MarkerIid = 0;
	ContextHouseId = 0;
	ContextOwnerIid = 0;
	ContextOwnerName.Reset();
	ContextHouseType = 0;
	MinimumLevel = 0;
	ContextPurchaseRequirements.Reset();
	ContextMaintenanceRequirements.Reset();
	bOperationPending = false;
	OperationMessage.Reset();
	if (bChanged) { OnHousingChanged.Broadcast(); }
}

void UAcHousingModel::SetOperationState(bool bInPending, const FString& InMessage)
{
	if (bOperationPending == bInPending && OperationMessage == InMessage) return;
	bOperationPending = bInPending;
	OperationMessage = InMessage;
	OnHousingChanged.Broadcast();
}

void UAcHousingModel::ReplaceAccess(
	uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid,
	uint64 InGeneration, bool bInOpenHouse, bool bInAllegianceGuest,
	bool bInAllegianceStorage, TArray<FAcHousingGuestValue>&& InGuests)
{
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerIid = InPlayerIid;
	bAccessValid = true;
	AccessGeneration = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	bOpenHouse = bInOpenHouse;
	bAllegianceGuest = bInAllegianceGuest;
	bAllegianceStorage = bInAllegianceStorage;
	Guests = MoveTemp(InGuests);
	Guests.Sort([](const FAcHousingGuestValue& A, const FAcHousingGuestValue& B)
	{
		return A.Name < B.Name;
	});
	OnHousingChanged.Broadcast();
}

void UAcHousingModel::SetAccessUnavailable()
{
	const bool bChanged = bAccessValid || AccessGeneration != 0 || bOpenHouse ||
		bAllegianceGuest || bAllegianceStorage || !Guests.IsEmpty();
	bAccessValid = false;
	AccessGeneration = 0;
	bOpenHouse = false;
	bAllegianceGuest = false;
	bAllegianceStorage = false;
	Guests.Reset();
	if (bChanged) OnHousingChanged.Broadcast();
}
