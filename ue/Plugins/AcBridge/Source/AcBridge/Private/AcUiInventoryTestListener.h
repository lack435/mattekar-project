#pragma once

#include "AcUiInventoryTypes.h"
#include "Containers/Array.h"
#include "UObject/Object.h"
#include "AcUiInventoryTestListener.generated.h"

class UAcUiInventory;

/** Minimal UObject receiver for UAcUiInventory dynamic multicast delegate automation tests (#10610). */
UCLASS(Transient, NotBlueprintType)
class UAcUiInventoryTestListener final : public UObject
{
	GENERATED_BODY()

public:
	TArray<FAcUiOpenContainer> Opened;
	TArray<FAcUiOpenContainer> Changed;
	TArray<FAcUiContainerClosedEvent> Closed;
	TArray<FAcUiItemActionResult> Finished;

	UFUNCTION() void OnOpened(const FAcUiOpenContainer& Container);
	UFUNCTION() void OnChanged(const FAcUiOpenContainer& Container);
	UFUNCTION() void OnClosed(const FAcUiContainerClosedEvent& Event);
	UFUNCTION() void OnFinished(const FAcUiItemActionResult& Result);

	void Bind(UAcUiInventory& Inventory);
};
