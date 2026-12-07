#pragma once

#include "AcCursorLeasedDragOperation.h"
#include "AcUiInventoryModel.h"
#include "Kit/AcUiItemSlot.h"
#include "AcStagedItemDragOperation.generated.h"

class UAcHudPanel;
class UAcInventoryDomain;
class UWidget;

/** Take Iid back out of the list it was staged in. */
DECLARE_DELEGATE_OneParam(FAcStagedItemTakeBack, int64 /*Iid*/);

/**
 * #2009: one staged item dragged out of a staging window's list (Salvage's, Housing's payment). A release
 * anywhere but that window takes it back out (retail's gmSalvageUI / gmSlumlordUI ItemListBeginDrag); a
 * release on the window keeps it, and so does a cancelled drag (Escape). It is not an Inventory drag: no
 * window moves the item, so nothing in the pack changes. Its picture is retail's (the item's art at its
 * tile's size, up-left of the pointer), carrying the accept verdict while a release would take it back.
 */
UCLASS()
class ACBRIDGE_API UAcStagedItemDragOperation final : public UAcCursorLeasedDragOperation
{
	GENERATED_BODY()

public:
	/** Start the drag of Item from Source's list (its tile TileSize); TakeBack runs once when a release takes it back. */
	static UAcStagedItemDragOperation* Begin(UObject& Outer, UWidget& Source, UAcInventoryDomain* Inventory,
		const FAcUiInventoryItem& Item, int32 TileSize, FAcStagedItemTakeBack TakeBack);

	int64 GetIid() const { return Iid; }
	/** The drag came from Window's list. */
	bool IsFrom(const UWidget& Window) const { return SourceWidget.Get() == &Window; }
	/** Its window took the release: the item stays staged. */
	void KeepStaged() { bKept = true; }
	/** What a release at ScreenPosition would do: Accept (it comes back out) or None (over its own window). */
	EAcUiItemSlotDrop VerdictAt(const FVector2D& ScreenPosition) const;
	/** The verdict the picture shows now. */
	EAcUiItemSlotDrop GetShownVerdict() const { return ShownVerdict; }

	void Dragged_Implementation(const FPointerEvent& PointerEvent) override;
	void Drop_Implementation(const FPointerEvent& PointerEvent) override;
	void DragCancelled_Implementation(const FPointerEvent& PointerEvent) override;

private:
	void ShowVerdict(EAcUiItemSlotDrop Verdict);
	void TakeBackOnce();

	UPROPERTY(Transient) TWeakObjectPtr<UWidget> SourceWidget;
	UPROPERTY(Transient) TWeakObjectPtr<UAcInventoryDomain> ArtSource;
	/** The picture's front art, which carries the verdict. */
	UPROPERTY(Transient) TObjectPtr<UAcUiItemSlot> FrontArt = nullptr;
	FAcStagedItemTakeBack OnTakeBack;
	int64 Iid = 0;
	EAcUiItemSlotDrop ShownVerdict = EAcUiItemSlotDrop::None;
	bool bKept = false;
	bool bFinished = false;
};
