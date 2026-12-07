#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "AcInventoryWorldDropTarget.generated.h"

class UAcInventoryWidget;
class UDragDropOperation;

/** Transparent viewport surface enabled only while an owned inventory item is being dragged. */
UCLASS()
class ACBRIDGE_API UAcInventoryWorldDropTarget : public UUserWidget
{
	GENERATED_BODY()
public:
	void SetInventoryOwner(UAcInventoryWidget* InOwner) { Owner = InOwner; }

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry,
		const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	EVisibility GetShowHudVisibility() const;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryWidget> Owner;
};
