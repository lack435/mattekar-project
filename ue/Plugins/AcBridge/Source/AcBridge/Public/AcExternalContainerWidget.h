#pragma once

#include "CoreMinimal.h"
#include "AcEscapeDismissable.h"
#include "AcHudPanel.h"
#include "AcInventoryItemWidget.h"
#include "AcTargetHud.h"
#include "AcUiInventoryModel.h"
#include "AcExternalInventoryDragOperation.h"
#include "Kit/AcUiDeferredRebuild.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "AcExternalContainerWidget.generated.h"

class UAcInventoryDomain;
class UAcInventoryItemWidget;
class UAcUiButton;
class UAcUiContextMenu;
class UAcUiStateBlock;
class UAcUiWindowFrame;
class UBorder;
class UScrollBox;
class UVerticalBox;
class USizeBox;
class UWrapBox;

/**
 * The loot window (ADR 0046 P3-15): a chest, corpse, housing storage or hook the game opened, on
 * the kit's window frame. The frame's title row holds Loot all (Stop while it runs); the body is the
 * container's icon with retail's fullness bar (its tooltip names it and counts it) beside its items and,
 * after them, empty slots where an item can go (P3-20e, the Inventory grid's rule; a bare hook shows one).
 * An owned item dropped on the window is stored (a hook: placed on it); several are stored one at a time
 * (the Inventory's bulk move, ADR 0017 s20); a worn one is refused. As retail's (gmExternalContainerUI), it
 * shows one container at a time (#1800): the root's packs stand in a strip between its icon and the grid,
 * a click on a pack shows that pack's items (it is ringed; so is the root while it is shown and has packs),
 * a click on the root's icon shows the root again, and a drop stores into the container shown (on a pack
 * cell: into that pack; a pack never goes into a pack). The footer says only what the game
 * does not: a refusal, and Loot All's progress and outcome. Escape stops Loot
 * All first, then closes; a close while a Take is in flight waits for it
 * (UAcInventoryDomain::RequestExternalContainerClose). Visibility follows only committed client
 * state: the window closes when the game says the container closed.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcExternalContainerWidget : public UAcHudPanel, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcExternalContainerWidget(const FObjectInitializer& ObjectInitializer);
	void SetInventoryDomain(UAcInventoryDomain* InDomain);
	void RefreshItemIcons();
	void RefreshLootAllStatus();
	void RefreshStoreAvailability();
	/** The list anew: an item taken with a gamepad leaves it at once (FAcGamepadLoot). */
	void RefreshItems() { ApplyItems(); }
	/** The footer says Action was refused, and why (an AC_INVENTORY_ERROR_*). */
	void SayFailed(uint32 Action, int32 Error);
	bool TakePreferred(int64 Iid);
	bool TakeExactToSelectedBag(int64 Iid);
	/**
	 * #2300: a stack's Take Some: the Inventory opens and asks how many (1 to all but one), as the target
	 * frame's does for a ground stack. False when Iid is not a stack of more than one in the open container.
	 */
	bool AskTakeSome(int64 Iid);
	/** #1800: show Iid's items (the root's own pack; the root, or 0, shows the root). */
	void ShowContainer(int64 Iid);
	/** The container whose items the grid shows: the root, or one of its packs (0 while none is open). */
	int64 GetShownContainerIid() const;
	/**
	 * P3-20d: a loot item's right-click: its menu (ContainerItemMenu: Take, Take to the open pack, and for a
	 * stack of more than one Take Some..., #2300) at ScreenPosition.
	 */
	bool OpenItemMenu(int64 Iid, const FVector2D& ScreenPosition);
	/** A dropped selection is stored whole (P3-20e). */
	bool TakesDroppedSelectionAt(const FVector2D& ScreenPosition) const override { return IsPointerOverShownFrame(ScreenPosition); }
	/** While a container is open, an Inventory double-click stores the item in the container shown (or says why not). */
	bool TakeDoubleClickedItem(int64 Iid) override;
	TOptional<FText> GetDoubleClickedItemLabel() const override;
	void DescribeForGamepad(FAcGamepadWindow& Out) override;
	/** The window shows empty slots now. */
	bool HasEmptySlots() const { return ActiveEmptyCells > 0; }
	/** Tooling: paint what a drop of Operation would do on the first empty slot (nothing is sent). */
	EAcUiItemSlotDrop PreviewDropForTooling(const UDragDropOperation* Operation);
	/** Clear every slot's drag verdict, filled or empty (a drag ended or left). */
	void ClearDropPreview();
	/** Live certification: the owned items Iids dropped on the window as a drag of them would (the first leads). */
	bool DropOwnedItemsForTooling(const TArray<int64>& Iids);
	void TrackExternalDrag(UAcExternalInventoryDragOperation* Operation);
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	/** Escape stops a running Loot All (the window stays open); otherwise the window closes. */
	virtual bool DismissForEscape() override;

	/** The item grid's wrap width in a scroll box this wide: room for its bar, never under one slot. */
	static float WrapSizeForWidth(float ScrollWidth, int32 SlotSize = 48);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	/**
	 * #2475 S2: the slots wrap at the item view's width and the empty slots fill its height, from the paint that
	 * shows a change (UAcHudPanel::NativeSettleMeasure), so the window opens laid out.
	 */
	bool NativeSettleMeasure() override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	virtual bool NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	virtual void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	friend struct FAcExternalContainerWidgetTestAccess;

	UFUNCTION() void HandleExternalContainerChanged();
	UFUNCTION() void HandleOperationResult(const FAcUiInventoryOperationResult& Result);
	void HandleItemIconSizeChanged();
	int32 GetSlotIconSize() const;
	UFUNCTION() void HandleLootAllClicked();
	UFUNCTION() void HandleExternalDragFinished(UDragDropOperation* Operation);
	UWidget* BuildHeaderActions();
	UWidget* BuildIdentity();
	/** The container itself changed: its icon, fullness and item slots (the slots are rebuilt). */
	void ApplyItems();
	/** Loot All, an operation or the selection moved on: the buttons and the footer; no slot is rebuilt. */
	void ApplyStatus();
	void ApplyFullness(const FAcUiExternalContainer& Container);
	void ApplyTheme();
	void SetFooter(const FText& Text, EAcUiTone Tone);
	void CancelActiveExternalDrag();
	void HandleItemMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	/** A drop anywhere on the window: the Inventory stores it in DestinationIid (or says why not, in this footer). */
	bool HandleOwnedDrop(UDragDropOperation* Operation, int64 DestinationIid);
	/** The pack cell under ScreenPosition (its pack's iid), or 0. */
	int64 PackUnderPoint(const FVector2D& ScreenPosition) const;
	/** A pack cell's own look: retail's 36 px pack cell, its fullness bar, the open ring and its tooltip. */
	void DecoratePackCell(UAcInventoryItemWidget& Widget, const FAcUiInventoryItem& Pack, int64 ShownIid) const;
	/** The strip of the root's packs (pooled ContainerPackN), rebuilt with the items. */
	void ApplyPackStrip(const FAcUiExternalContainer& Container, int64 ShownIid);
	void HandleRootClicked(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload);
	/**
	 * #3491: the open container's own icon drags when the container can be picked up (a pack on the ground: a
	 * container, not stuck, no house storage or hook), so a drop on a pack slot picks it up, as retail's does.
	 */
	static bool IsRootPickable(const FAcUiExternalContainer& Container);
	UDragDropOperation* HandleRootDrag(UAcUiItemSlot& TileSlot, const FPointerEvent& Event);
	bool HandleEmptyCellDrop(UAcUiItemSlot& Cell, UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	/** Show the empty slots the view wants after the items (pooled ContainerSlotEmptyN); no item is rebuilt. */
	void UpdateEmptyCells();
	/**
	 * #2426: show the items (ItemWidgets) and then the empty slots (ActiveEmptyCells) in the grid; the rest of
	 * both pools stay in it, collapsed, so no slot's Slate widgets are rebuilt.
	 */
	void ShowGridSlots();
	/** Room left for items directly in the container shown (a large number when it counts none), 0 when full. */
	int32 FreeRoom() const;
	/** How many slots fit across and down the item view now (0 before it is laid out). */
	int32 ViewColumns() const;
	int32 ViewRows() const;
	/** Close the item menu unless its item is still in the container shown. */
	void CloseStaleItemMenu();

	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> Domain;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> BoundModel;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> LootAllButton;
	/** The container's own icon (it owns the name-and-count tooltip) and its fullness bar. */
	UPROPERTY(Transient) TObjectPtr<USizeBox> Identity;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryItemWidget> RootItemWidget;
	UPROPERTY(Transient) TObjectPtr<USizeBox> FullnessBar;
	UPROPERTY(Transient) TObjectPtr<UBorder> FullnessTrack;
	UPROPERTY(Transient) TObjectPtr<USizeBox> FullnessFill;
	UPROPERTY(Transient) TObjectPtr<UBorder> FullnessFillPlate;
	/** The root's packs (retail's container list), between its icon and the grid; collapsed with none. */
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PackScroll;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PackStrip;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> PackWidgets;
	/** Every pack cell made so far (ContainerPack0, ...): pooled, never shrunk. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> PackPool;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ItemScroll;
	UPROPERTY(Transient) TObjectPtr<UWrapBox> ItemGrid;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> EmptyState;
	UPROPERTY(Transient) TObjectPtr<UAcExternalInventoryDragOperation> ActiveDragOperation;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> ItemWidgets;
	/** Every loot item slot made so far (ContainerItem0, ...): pooled, never shrunk, so a name is made once. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> ItemPool;
	/** The loot items' menu (one for the window). */
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> ItemMenu;
	/** The pack the grid shows (0: the root). */
	int64 ShownContainerIid = 0;
	/** The root icon's click is bound once its slot exists. */
	bool bRootClickBound = false;
	/** The root icon's tooltip (its slot shows it too, since the slot takes the click). */
	FText IdentityTooltip;
	/** The item the open menu is for (0: none). */
	int64 ItemMenuIid = 0;
	/** The empty slots after the items (ContainerSlotEmpty0, ...): pooled, never shrunk. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> EmptyCellPool;
	int32 ActiveEmptyCells = 0;
	/** The view's size in slots when the empty slots were last counted. */
	int32 CountedColumns = 0;
	int32 CountedRows = 0;
	int32 CountedSlotSize = 0;
	/** The item view's height as the last settle pass laid it out, in layout units (0 until then). */
	float ItemViewHeight = 0.0f;
	/** #8710: measured non-grid vertical chrome (title bar, rule, body padding, footer) from the last settle pass. */
	float LastMeasuredOverhead = 0.0f;
	/** The fullness bar's fill, as a share of the container's item room (0 when hidden). */
	float FullnessRatio = 0.0f;
	/** The Loot All state the footer last showed, so an outcome shows once. */
	uint8 LastLootState = 0;
	/** The container session the window shows; a new one starts a clean footer. */
	int32 LastSession = 0;
	/** A rebuild asked for inside a click on the pack strip waits for the next tick. */
	FAcUiDeferredRebuild ContentRebuild;
};
