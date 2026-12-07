#pragma once

#include "CoreMinimal.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcInventoryDragOperation.generated.h"

class UAcInventoryWidget;
class UWidget;

/** What a drag over an owned item would do there, which its slot shows (ADR 0046 P3). */
enum class EAcInventoryItemDrop : uint8
{
	/** Nothing (not one owned item, a sorted view, or it would stay where it is). */
	None,
	/** Combine it into this stack. */
	Merge,
	/** Put it before this item, or after it (Pack order, My order). */
	InsertBefore,
	InsertAfter,
	/** Move it into this item's pack, at its end: a worn item in a view whose order is not the pack's. */
	Into,
	/** It cannot go here. */
	Reject,
};

/** One owned item or the current multi-selection dragged from the backpack. */
UCLASS()
class ACBRIDGE_API UAcInventoryDragOperation : public UAcCursorLeasedDragOperation
{
	GENERATED_BODY()
public:
	int64 PrimaryIid = 0;
	TArray<int64> SourceIids;
	/** The source IDs passed to the salvage and housing staging domains. */
	virtual TConstArrayView<int64> GetStagingSourceIids() const { return SourceIids; }
	/**
	 * The drag's picture (AcInventoryHelpers::MakeDragPicture) follows the pointer: InMultiOnly (a
	 * selection's extra art and badge) hides while it is off InOwner's drop targets, over the world,
	 * where one item is dropped.
	 */
	void ConfigurePreview(UAcInventoryWidget* InOwner, const TArray<UWidget*>& InMultiOnly);
	void SetWorldTargetPreview(bool bWorldTarget);
	virtual void Dragged_Implementation(const FPointerEvent& PointerEvent) override;

private:
	UPROPERTY(Transient) TArray<TObjectPtr<UWidget>> MultiOnlyPreview;
	UPROPERTY(Transient) TWeakObjectPtr<UAcInventoryWidget> PreviewOwner;
};
