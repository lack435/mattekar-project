#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcTargetHud.h"
#include "AcUiInventoryModel.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/UserWidget.h"
#include "AcItemShortcutDragOperation.h"
#include "AcItemShortcutSlotWidget.h"
#include "AcItemShortcut.generated.h"

class UAcItemShortcutDomain;
class USizeBox;
class UUniformGridPanel;

/**
 * Dedicated item bar mirroring retail's 18 shortcut slots, 0 through 17 (slot 0 is key 1; #2585). #2528: a grid of
 * columns x rows the player resizes in Edit HUD (from its top-right grip, in whole slots; its saved `size` is the slot
 * area), filled across each row with no scrolling, showing up to all 18; 6x1 by default.
 */
UCLASS()
class ACBRIDGE_API UAcItemShortcutWidget : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcItemShortcutWidget(const FObjectInitializer& ObjectInitializer);
	void SetDomain(UAcItemShortcutDomain* InDomain);
	void Refresh();
	/** The keys that use slots 0, 1, ... (index 0 is slot 0, key 1; empty: unbound); a slot past the list has none. */
	void SetHotkeyLabels(const TArray<FText>& Labels);
	/** Tooling (ac.ItemShortcuts.Preview): pose slot SlotIndex with Verdict and the pending fade; INDEX_NONE clears every slot. */
	void PreviewSlotForTooling(int32 SlotIndex, EAcUiItemSlotDrop Verdict, bool bPending);
	/** Tooling (ac.ItemShortcuts.Preview size): the bar at Shape (snapped) for this session, never recorded. */
	void PreviewGridShapeForTooling(const FIntPoint& Shape);
	/** Put back the size the bar had before the first PreviewGridShapeForTooling (nothing without one). */
	void ClearGridShapePreview();
	/** #2528: the bar's columns x rows, from its slot area's size (6x1 by default). */
	FIntPoint GetGridShape() const;
	/** Shortcut SlotIndex's own tile, whether or not the bar's shape shows it; null past the last. */
	const UAcUiItemSlot* GetTile(int32 SlotIndex) const
	{
		return SlotWidgets.IsValidIndex(SlotIndex) ? SlotWidgets[SlotIndex]->GetTile() : nullptr;
	}
	/** The shortcuts the bar can show: all 18 of retail's. */
	static int32 GetMaxItemShortcuts();
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

protected:
	virtual bool PaintsFromCache() const override { return true; }
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual FVector2D SnapResizeSize(const FVector2D& Desired, const FVector2D& Maximum) const override;
	virtual EAcHudResizeCorner GetResizeCorner() const override { return EAcHudResizeCorner::TopRight; }
	virtual bool KeepsScaleWithResize() const override { return true; }
	virtual bool NativeSettleMeasure() override;

private:
	FText HotkeyLabelFor(int32 SlotIndex) const;
	/** Lay the slots out in GetGridShape's cells, the ones past it collapsed; true when the shape changed. */
	bool ApplyGridShape();

	UPROPERTY(Transient) TObjectPtr<UAcItemShortcutDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame = nullptr;
	/** #2528: the resizable root, the cells' area inside the frame's padding. */
	UPROPERTY(Transient) TObjectPtr<USizeBox> SlotArea = nullptr;
	UPROPERTY(Transient) TObjectPtr<UUniformGridPanel> SlotGrid = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcItemShortcutSlotWidget>> SlotWidgets;
	TArray<FText> HotkeyLabels;
	FIntPoint AppliedGridShape = FIntPoint::ZeroValue;
	/** The slot area's size before a tooling preview, put back by ClearGridShapePreview. */
	FVector2D PreviewRestoreSize = FVector2D::ZeroVector;
	bool bHasPreviewRestoreSize = false;
};
