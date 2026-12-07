#pragma once

#include "CoreMinimal.h"
#include "AcUiInventoryModel.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/UserWidget.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcInventoryDragOperation.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiRichTooltip.h"
#include "AcInventoryItemWidget.generated.h"

class UAcExternalContainerWidget;
class UAcInventoryDomain;
class UAcTargetedUseDomain;
class UAcInventoryWidget;
class UButton;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USizeBox;
class UTexture2D;
class UWidget;

/**
 * One structural item, drawn on the kit's item slot (ADR 0046 P3-20): its art in retail's layers
 * (ADR 0017 s8), its count, its favourite and protected marks, and every state inside the tile
 * (selected, selection mode's mark, a request running, a drag's verdict). The same look wherever an
 * item shows: the Inventory's grid, the loot window, a vendor's rows, crafting, the item shortcuts
 * and a drag's picture. Tooling reaches the tile as `<Name>/Slot` (InventoryItem3/Slot).
 */
UCLASS()
class ACBRIDGE_API UAcInventoryItemWidget : public UUserWidget, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	void InitializeItem(class UAcInventoryWidget* InOwner,
		const FAcUiInventoryItem& InItem, bool bInListStyle, int32 InIconSize,
		bool bInReadOnly = false);
	void InitializeReadOnlyItem(UAcInventoryDomain* InDomain,
		const FAcUiInventoryItem& InItem, bool bInListStyle, int32 InIconSize);
	/**
	 * #2009: a read-only item's own drag (a staged item leaving Salvage's or Housing's list); unbound for none.
	 * Every Initialize call clears it, so a pooled slot shown for another item starts without one.
	 */
	void SetReadOnlyDragProvider(FAcUiItemSlotDragProvider InProvider);
	void InitializeExternalItem(UAcInventoryDomain* InDomain,
		class UAcExternalContainerWidget* InExternalOwner,
		const FAcUiInventoryItem& InItem, bool bInListStyle, int32 InIconSize);
	/**
	 * #3019: an item on either list of the open trade: read-only, its rich tooltip the Inventory's item tooltip,
	 * appraised on hover as a loot slot's (a partner's item is in no pack the player can open).
	 */
	void InitializeTradeItem(UAcInventoryDomain* InDomain, const FAcUiInventoryItem& InItem, int32 InIconSize);
	/**
	 * ADR 0046 P3-20c: a place on the Inventory's paper doll (AcInventoryHelpers::DollSlots()[InDollIndex]):
	 * the item worn there (a drag unequips it, a double-click uses it, its tooltip is the item's), or none
	 * (InItem.Iid 0: an empty place, EmptyTooltip naming it). A drop on it is the doll's (the Inventory's
	 * DropOnDollSlot). bInLocked: a sigil place not open to items (dimmed when empty, a warning when not).
	 */
	void InitializeDollSlot(UAcInventoryWidget* InOwner, int32 InDollIndex, const FAcUiInventoryItem& InItem,
		const FText& EmptyTooltip, bool bInLocked);
	/** The doll place this widget shows (-1: an item elsewhere). */
	int32 GetDollIndex() const { return DollIndex; }
	void SetSelected(bool bSelected);
	/** Selection mode's corner mark: none, hollow (selection mode), or checked (chosen). */
	void SetCheckMark(EAcUiItemSlotCheck Check);
	/** The window's request for this item is under way: its art fades until it lands. */
	void SetPending(bool bPending);
	/** The open salvage window sets this item apart (another material, or it can't be salvaged). */
	void SetDimmed(bool bInDimmed);
	/** #4010: the tile's changes repaint Target (the grid), so a slot the grid's scroll box culls stays unpainted. */
	void SetRepaintThrough(UWidget* Target);
	void RefreshIcon() { ApplyItem(); }
	/** One of IconDids is among the layers this slot's art draws (a doll place counts as drawing any). */
	bool DrawsAnyIcon(const TSet<uint32>& IconDids) const;
	int64 GetItemIid() const { return Item.Iid; }
	/** The kit tile the item is drawn on. */
	UAcUiItemSlot* GetTile() const { return Tile; }
	UDragDropOperation* CreateOwnedDragOperation();
	/**
	 * A drop on this slot, the pointer on its trailing half or not: into a pack, onto a stack it
	 * joins, or before or after this item (UAcInventoryWidget::DropOntoItem). False leaves it to
	 * the window's ground.
	 */
	bool HandleItemDrop(UDragDropOperation* Operation, bool bTrailingHalf);
	/** As HandleItemDrop, for a drop at ScreenPosition on a slot laid out as Geometry. */
	bool HandleItemDropAt(UDragDropOperation* Operation, const FGeometry& Geometry, const FVector2D& ScreenPosition);
	/** Show what a drop here would do (the Inventory decides): an insertion bar, a combine, or nothing. */
	void SetDropPreview(EAcInventoryItemDrop Preview);
	EAcInventoryItemDrop GetDropPreview() const { return DropPreview; }
	/**
	 * Whether ScreenPosition is on this slot's trailing half, laid out as Geometry: its right half in
	 * the grid (its left right to left), its lower half as a list's row.
	 */
	bool IsTrailingPoint(const FGeometry& Geometry, const FVector2D& ScreenPosition) const;
	// Read-only C1d-B fixture discovery: returns the screen-space center of a
	// visible, owned item whose production button can start an inventory drag.
	bool GetCursorCertDragFixture(FVector2D& OutScreenPosition) const;
	bool GetCursorCertExternalDragFixture(FVector2D& OutScreenPosition) const;

	//~ IAcUiKitChrome: the tile, `Slot`.
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;

private:
	/** Target mode's owner, through the Inventory (or, for a loot slot, its domain); null without one. */
	UAcTargetedUseDomain* GetTargetedUse() const;
	void HandleTileClicked(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload);
	void HandleTileDoubleClicked(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload);
	/** ADR 0046 P3-14b: tell the Inventory which owned item is under the pointer. */
	void HandleTileHovered(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload);
	void HandleTileUnhovered(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload);
	/** P3-20d: a right-click opens the window's menu for the item (the Inventory's, or the loot window's). */
	void HandleTileRightPressed(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload, const FVector2D& ScreenPosition);
	UDragDropOperation* HandleTileDrag(UAcUiItemSlot& TileSlot, const FPointerEvent& Event);
	bool HandleTileDrop(UAcUiItemSlot& TileSlot, UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	/** A drop on a doll place: the Inventory's doll decides (it never falls through to the window's ground). */
	bool HandleDollDrop(UAcUiItemSlot& TileSlot, UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	/** The doll place's tile: an empty place, or its worn item. */
	void ApplyDollSlot();
	/** A loot item's drag: the item, its container's session, and its picture. */
	UDragDropOperation* CreateExternalDragOperation();
	void ApplyItem();
	/**
	 * #2325: a loot slot's rich tooltip, the Inventory's item tooltip for the item shown now; its name and
	 * how to take it while no Inventory can build it.
	 */
	FAcUiRichTooltipContent BuildExternalTooltip() const;
	/** #3019: a trade slot's rich tooltip, the Inventory's item tooltip; its name while no Inventory can build it. */
	FAcUiRichTooltipContent BuildTradeTooltip() const;
	/** Retail's units meter on the tile (Tile must be set). */
	void ApplyStructureMeter();
	/** #2679: the domain whose item cooldowns this tile shows (the Inventory's, else the one it was given). */
	UAcInventoryDomain* GetCooldownDomain() const;
	/** Paint the item's running cooldown from the domain's item cooldowns, and follow them (Tile must be set). */
	void ApplyCooldown();
	void HandleItemCooldownsChanged();
	/** The item's art for the tile: its layers, with the magical effect traced round the base art. */
	FAcUiItemArt ResolveArt();
	UTexture2D* ResolveIcon(int64 Did, bool bRequired) const;

	UPROPERTY(Transient) TObjectPtr<class UAcInventoryWidget> Owner;
	UPROPERTY(Transient) TObjectPtr<class UAcExternalContainerWidget> ExternalOwner;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> IconDomain;
	UPROPERTY(Transient) TObjectPtr<USizeBox> ItemSize;
	UPROPERTY(Transient) TObjectPtr<UAcUiItemSlot> Tile;
	/** SetRepaintThrough's target, kept for a tile made later (RebuildWidget). */
	TWeakObjectPtr<UWidget> RepaintThrough;
	// ADR 0027 P3: rim material that traces the magical/elemental effect gradient around
	// the base-art silhouette (loaded lazily; null falls back to the flat effect layer).
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> EffectRimMid;
	EAcInventoryItemDrop DropPreview = EAcInventoryItemDrop::None;
	FAcUiInventoryItem Item;
	bool bListStyle = false;
	int32 IconSize = 48;
	bool bReadOnly = false;
	bool bExternalTakeSource = false;
	/** #3019: an item in the open trade (InitializeTradeItem). */
	bool bTradeItem = false;
	/** The item this slot last reported hovered (the slot is pooled, so Item may change under it). */
	int64 HoveredIid = 0;
	/** HoveredIid was reported as an item with no Inspect (a loot slot's, #2325). */
	bool bHoveredWithoutInspect = false;
	/** The doll place shown (-1: none), its empty tooltip, and whether it is locked. */
	int32 DollIndex = -1;
	FText DollEmptyTooltip;
	bool bDollLocked = false;
	/** SetReadOnlyDragProvider's drag, kept for a tile made after it (ApplyItem). */
	FAcUiItemSlotDragProvider ReadOnlyDragProvider;
	/** SetDimmed's state, kept for a tile made after it (ApplyItem). */
	bool bDimmed = false;
	/** #2679: the domain this slot follows for item cooldowns (OnItemCooldownsChanged), so it subscribes once. */
	TWeakObjectPtr<UAcInventoryDomain> WatchedCooldownDomain;
};
