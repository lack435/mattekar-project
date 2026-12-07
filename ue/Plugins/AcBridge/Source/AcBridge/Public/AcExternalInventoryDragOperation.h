#pragma once

#include "AcCursorLeasedDragOperation.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcExternalInventoryDragOperation.generated.h"

class UAcInventoryDomain;
class UAcUiModel;

/** One item dragged out of an open container (the loot window). */
UCLASS()
class ACBRIDGE_API UAcExternalInventoryDragOperation : public UAcCursorLeasedDragOperation
{
	GENERATED_BODY()
public:
	void ArmWorldRelease(UAcInventoryDomain& Inventory, UAcUiModel& UiModel);
	bool HandleWorldRelease(const FVector2D& ScreenPosition);

	int64 SourceIid = 0;
	int64 SourceRootIid = 0;
	int64 SourceSessionGeneration = 0;

private:
	void DragCancelled_Implementation(const FPointerEvent& PointerEvent) override;

	TWeakObjectPtr<UAcInventoryDomain> WorldReleaseInventory;
	TWeakObjectPtr<UAcUiModel> WorldReleaseUiModel;
	bool bWorldReleaseHandled = false;
};
