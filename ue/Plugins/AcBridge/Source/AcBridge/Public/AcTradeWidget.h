#pragma once

#include "AcHudPanel.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "AcTradeWidget.generated.h"

class UAcInventoryDomain;
class UAcInventoryItemWidget;
class UAcTradeDomain;
class UAcUiButton;
class UAcUiWindowFrame;
class UBorder;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UWrapBox;
struct FAcUiInventoryItem;

/**
 * #3019: the Trade window on the kit (ADR 0046), docked beside the Inventory as the Vendor and the loot window are.
 * The frame's title ("Trade") and close (the window hook: it hides, ending an open trade); two sections, "Your offer" and "{Name}'s
 * offer", each its heading over a grid of item slots that fills its view with empty slots (the Inventory grid's rule)
 * and scrolls past it. Your empty slots take a drop (retail's accept ring or reject slash shows on the first, where the
 * item lands); the partner's are wells. A side that has accepted is set apart as the offer on the table: its whole
 * section on a positive plate with a positive edge and "Accepted" in its heading (the user's call, 12 October: the
 * acceptance keeps trades honest, so it must be unmistakable). The footer holds Clear (both lists; retail has no way to
 * take one item back) and Accept, which reads "Withdraw acceptance" once you have. A drop of your items anywhere on the
 * window, or an Inventory double-click while it is open, adds them. Every slot's tooltip is the Inventory's item
 * tooltip, the partner's items appraised on hover. When the other side or the server ends the trade the window stays
 * up, empty and saying so, until the player closes it, and a drop on it is refused and kept (retail's rule: an item
 * dragged at a window that vanished would land on the ground for the other player to take).
 *
 * It holds no authority: everything goes to the trade domain (UAcTradeDomain), which owns it and refreshes it.
 */
UCLASS()
class ACBRIDGE_API UAcTradeWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcTradeWidget(const FObjectInitializer& ObjectInitializer);

	/** Send the window's requests to Domain (null detaches). */
	void SetTradeDomain(UAcTradeDomain* InDomain) { Domain = InDomain; }
	/** Show the trade (an ended one empty), or collapse while the domain hides the window. */
	void Refresh();

	/** While the window shows, an Inventory double-click adds the item (or says why not, in the footer). */
	bool TakeDoubleClickedItem(int64 Iid) override;
	TOptional<FText> GetDoubleClickedItemLabel() const override;
	void DescribeForGamepad(FAcGamepadWindow& Out) override;
	/** A dropped selection is added whole. */
	bool TakesDroppedSelectionAt(const FVector2D& ScreenPosition) const override { return IsPointerOverShownFrame(ScreenPosition); }
	/** Tooling and tests: Iids dropped on the window as a drag of them would. */
	bool DropOwnedItemsForTooling(const TArray<int64>& Iids);

	UAcUiButton* GetAcceptButton() const { return AcceptButton; }
	UAcUiButton* GetClearButton() const { return ClearButton; }
	/** The items each side shows now, in order (tests, tooling). */
	TArray<int64> GetShownSelfIids() const;
	TArray<int64> GetShownPartnerIids() const;
	/** The empty slots a side shows after its items. */
	int32 GetEmptySlotCount(bool bSelf) const { return bSelf ? SelfEmptyShown : PartnerEmptyShown; }
	/** A side's section is set apart as accepted. */
	bool IsSectionAccepted(bool bSelf) const { return bSelf ? bSelfPlateAccepted : bPartnerPlateAccepted; }
	/** Tests: the item view's size in layout units, as a paint would lay it out (the empty slots follow it). */
	void SetViewSizeForTesting(const FVector2D& Self, const FVector2D& Partner);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	/** The empty slots follow each item view's size as this paint lays it out (a resize refills them). */
	bool NativeSettleMeasure() override;
	bool NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	bool NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	friend struct FAcTradeWidgetTestAccess;
	/** One side: its plate, heading and grid; returns the section (the plate). */
	UWidget* BuildSection(const TCHAR* Prefix, TObjectPtr<UBorder>& OutPlate, TObjectPtr<UTextBlock>& OutTitle,
		TObjectPtr<UTextBlock>& OutAccepted, TObjectPtr<UScrollBox>& OutScroll, TObjectPtr<UWrapBox>& OutGrid);
	/**
	 * Show Items in Grid on the pooled item slots ItemPool (named Prefix + "Item0", ...), then the empty slots the view
	 * of ViewSize wants (EmptyPool, Prefix + "SlotEmpty0", ...; drop targets when bDropTarget). Returns how many empty
	 * slots show.
	 */
	int32 ApplyGrid(UWrapBox& Grid, TArray<TObjectPtr<UAcInventoryItemWidget>>& ItemPool,
		TArray<TObjectPtr<UAcUiItemSlot>>& EmptyPool, const TCHAR* Prefix, const TArray<FAcUiInventoryItem>& Items,
		const FVector2D& ViewSize, bool bDropTarget);
	/** A section's plate: the positive plate and edge while its side has accepted, else none. */
	void ApplyPlate(UBorder& Plate, bool bAccepted) const;
	void ApplyFooter();
	/** The drag's verdict: Accept when any of its items can go on your list. */
	EAcUiItemSlotDrop DropVerdict(const UDragDropOperation* Operation) const;
	/** The owned items a drag adds (a pack: what it holds; none for another kind of drag). */
	TArray<int64> DraggedIids(const UDragDropOperation* Operation) const;
	void ClearDropPreview();
	bool HandleDropCellDrop(UAcUiItemSlot& Cell, UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	void HandleAcceptClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleItemIconSizeChanged();
	int32 GetSlotIconSize() const;

	UPROPERTY(Transient) TObjectPtr<UAcTradeDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> InventoryDomain = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> SelfPlate = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> PartnerPlate = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SelfTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SelfAccepted = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PartnerTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PartnerAccepted = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> SelfScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWrapBox> SelfGrid = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PartnerScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWrapBox> PartnerGrid = nullptr;
	/** Every slot made so far for each side (TradeSelfItem0, TradeSelfSlotEmpty0, ...): pooled, never shrunk. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> SelfPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> PartnerPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> SelfEmptyPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> PartnerEmptyPool;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ClearButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AcceptButton = nullptr;
	/** Each item view's size in layout units, as the last settle pass laid it out (zero until then). */
	FVector2D SelfViewSize = FVector2D::ZeroVector;
	FVector2D PartnerViewSize = FVector2D::ZeroVector;
	int32 SelfEmptyShown = 0;
	int32 PartnerEmptyShown = 0;
	int32 ShownSlotSize = 0;
	bool bSelfPlateAccepted = false;
	bool bPartnerPlateAccepted = false;
	/** What the last refresh showed, so a change lays the window out again on its next paint. */
	TArray<int64> ShownSelf;
	TArray<int64> ShownPartner;
	bool bShownOpen = false;
};
