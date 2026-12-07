#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcUiInventoryModel.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/UserWidget.h"
#include "Kit/AcUiItemSlot.h"
#include "AcItemShortcutSlotWidget.generated.h"

class UAcItemShortcutDomain;
class UMaterialInstanceDynamic;
class UTexture2D;

/**
 * What dropping Operation on item shortcut slot SlotIndex (holding Target) would do (#1951): Accept for one
 * inventory item, or another shortcut moved here; Reject for several items, a loot item, a retail spell
 * slot (read-only), an item no longer the player's (HasItem false), or while a shortcut edit is under way
 * (bEditPending); None for anything else (the slot's own shortcut, a drag that is not an item's). Retail's
 * toolbar only ever shows Accept (gmToolbarUI); the Reject is ours, for the drops it refuses.
 */
ACBRIDGE_API EAcUiItemSlotDrop AcItemShortcutDropVerdict(const FAcItemShortcutSlotState& Target, int32 SlotIndex,
	const UDragDropOperation* Operation, bool bEditPending, TFunctionRef<bool(uint32 Iid)> HasItem);

/**
 * One retail-authored item shortcut slot: a kit item slot (UAcUiItemSlot) built in this widget's own
 * tree, so a drag from it belongs to this widget and its cancellation reaches NativeOnDragCancelled (a
 * shortcut dragged away is removed). The wrapper keeps the right-press removal and the drop verdicts.
 */
UCLASS()
class ACBRIDGE_API UAcItemShortcutSlotWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void InitializeSlot(UAcItemShortcutDomain* InDomain, int32 InSlotIndex);
	void ApplySlot(const FAcItemShortcutSlotState& InSlot,
		const FAcUiInventoryItem* InItem);
	/** The key that uses this slot ("Ctrl+1"; empty when unbound), in the tile's corner. */
	void SetHotkeyLabel(const FText& Label);
	/** Tooling (ac.ItemShortcuts.Preview): show Verdict and the pending fade without a drag or an edit. */
	void PreviewForTooling(EAcUiItemSlotDrop Verdict, bool bPending);
	int32 GetSlotIndex() const { return SlotIndex; }
	/** The slot's tile (null until built). */
	const UAcUiItemSlot* GetTile() const { return Tile; }
	bool GetCursorCertDragFixture(FVector2D& OutScreenPosition,
		int32& OutSlotIndex, uint32& OutObjectIid) const;
	bool RestoreCursorCertItem(int32 ExpectedSlotIndex, uint32 ObjectIid);
	bool ClearCursorCertSlot(int32 ExpectedSlotIndex);
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual FReply NativeOnPreviewMouseButtonDown(const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent) override;
	virtual void NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry,
		const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	/** A drag over the slot shows what a drop would do (retail's green plus, or the reject slash). */
	virtual bool NativeOnDragOver(const FGeometry& InGeometry,
		const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	virtual void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	void HandleTileClicked(UAcUiItemSlot& ClickedTile, const FAcUiPayload& Payload);
	UDragDropOperation* HandleTileDrag(UAcUiItemSlot& DraggedTile, const FPointerEvent& Event);
	void ApplyPresentation();
	void ShowDropVerdict(EAcUiItemSlotDrop Verdict);
	bool HasShownItem() const;

	UPROPERTY(Transient) TObjectPtr<UAcItemShortcutDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiItemSlot> Tile = nullptr;
	/** The item's magical effect rim (AcInventoryHelpers::ApplyEffectRim), made on first use. */
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> EffectRim = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> ShownDropArt = nullptr;
	EAcUiItemSlotDrop ShownDropVerdict = EAcUiItemSlotDrop::None;

	FAcItemShortcutSlotState ShortcutState;
	FAcUiInventoryItem Item;
	FText HotkeyLabel;
	int32 SlotIndex = INDEX_NONE;
	bool bHaveItem = false;
	bool bPreviewPending = false;
};
