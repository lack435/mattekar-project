#pragma once

#include "AcEscapeDismissable.h"
#include "AcTargetHud.h"
#include "AcUiInventoryModel.h"
#include "Kit/AcUiDeferredRebuild.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiRichTooltip.h"

#include "AcVendorWidget.generated.h"

class UAcInventoryDomain;
class UAcUiButton;
class UAcUiConfirmation;
class UAcUiCurrency;
class UAcUiDropdown;
class UAcUiItemSlot;
class UAcUiListRow;
class UAcUiStateBlock;
class UAcUiStepper;
class UAcUiWindowFrame;
class UDragDropOperation;
class UHorizontalBox;
class UImage;
class UMaterialInstanceDynamic;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UTexture2D;
class UVerticalBox;
struct FAcUiItemArt;
struct FAcVendorTransactionStatus;

/** One line of the trade list (a staged sale or purchase): a plain row of kit controls, pooled by slot. */
USTRUCT()
struct FAcVendorStagedRow
{
	GENERATED_BODY()

	/** "Selling" or "Buying", over the first line of each. */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Heading = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> Row = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> ItemBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiItemSlot> Item = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Name = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> QuantityBox = nullptr;
	/** A purchase's quantity. */
	UPROPERTY(Transient) TObjectPtr<UAcUiStepper> Stepper = nullptr;
	/** A sale's quantity (a whole stack: fixed). */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Quantity = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PriceBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCurrency> Price = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> RemoveBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Remove = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Rim = nullptr;
	int64 Iid = 0;
	bool bSell = false;
};

/**
 * The Vendor window (ADR 0046 P3-18, P3-19), on the kit's window frame (title "Vendor"). The vendor's
 * goods ("For sale": its stock, then what it bought back) are kit list rows in columns (item, name, price
 * with the currency's icon), filtered by retail's categories (VendorCategory, "All" first); a double-click
 * puts one on the trade list. The player's items are sold from
 * the Inventory (#2403): a drop on the window, a double-click there, its selection bar's "Add to sale" or
 * its item menu's "Sell" puts one on the trade list; one stack of more than one asks how many first (#1989:
 * "Sell how many ...?" in the footer's prompt, all of it by default). The trade list is the window's bottom part at a
 * fixed share of its height (the goods 3 : the trade 2, at most GAcVendorTradeMaxHeight), its totals in
 * its header and its lines ("Selling", then "Buying") scrolling under them; a purchase's quantity is a
 * stepper. The footer holds Clear and the commit (Buy, Sell, or Sell and buy), which
 * asks first in place when it gives up something the player wears or marked, pays another currency or
 * spends a lot. It commits through the retail client. It opens when the vendor answers and docks left
 * of the Inventory; its close ends the session through the client (UAcInventoryDomain::RequestVendorClose).
 * Escape answers a pending question first; while a commit runs the close waits: the first Escape says
 * why and a second opens the System Menu.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcVendorWidget : public UAcHudPanel, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcVendorWidget(const FObjectInitializer& ObjectInitializer);
	void SetInventoryDomain(UAcInventoryDomain* InDomain);
	void RefreshItemIcons();
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	/**
	 * Follows the trade's status, which changes outside the model's notifications (a commit or close
	 * the tooling asked for, a refused close, a session's end), and mirrors a question the tooling
	 * asked into the window's prompt.
	 */
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	/** Escape answers a pending commit question no (the lists stay); otherwise it declines. */
	virtual bool DismissForEscape() override;
	/** A running commit (its serial): the session cannot end until it finishes. */
	virtual uint64 GetCloseBlockingOperation(FText& OutReason) const override;
	/** The frame's close while a commit runs: the footer says why nothing happened. */
	void ShowTradeBlocksClose();
	/**
	 * The tooling's drag preview (ac_ui preview_drop "vendor"): show what dropping Operation on the
	 * window would do, as a real drag over it does; the verdict shown.
	 */
	EAcUiItemSlotDrop PreviewDropForTooling(const UDragDropOperation* Operation);
	/** Put away a drag's verdict mark. */
	void ClearDropPreview();
	/** A dropped selection goes on the sell list whole. */
	bool TakesDroppedSelectionAt(const FVector2D& ScreenPosition) const override { return IsPointerOverShownFrame(ScreenPosition); }
	/** While a vendor is open, an Inventory double-click puts the item on the sell list (or says why not). */
	bool TakeDoubleClickedItem(int64 Iid) override;
	TOptional<FText> GetDoubleClickedItemLabel() const override;
	void DescribeForGamepad(FAcGamepadWindow& Out) override;
	/** #1989: the footer's prompt asks how many of a stack to sell (not the commit's question). */
	bool IsAskingSellQuantity() const;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry,
		const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	/** A drag over the window shows whether a drop would put anything on the sell list (the trade area's mark). */
	virtual bool NativeOnDragOver(const FGeometry& InGeometry,
		const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	virtual void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	friend struct FAcVendorWidgetTestAccess;

	UFUNCTION() void HandleVendorChanged();
	UFUNCTION() void HandleOperationResult(const FAcUiInventoryOperationResult& Result);
	void HandleCommitClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleRowDoubleClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	/** #7127: a right press on a goods row examines the item. */
	void HandleRowRightPressed(UAcUiListRow& Row, const FAcUiPayload& Payload);
	/** #2321: the pointer on a list row: its item goes first in the background appraisal. */
	void HandleRowHovered(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleRowUnhovered(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleRemoveClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleQuantityChanged(UAcUiStepper& Stepper, int32 Value);
	/** #2403: the player chose a category: the goods show only its items (remembered while the vendor has some). */
	void HandleCategoryChanged(UAcUiDropdown& Dropdown, FName Key);
	void HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandlePromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);

	/** Build the body (the goods, the trade list) and the footer's actions (AcVendorWidget.cpp). */
	UWidget* BuildGoods();
	UWidget* BuildTrade();
	/**
	 * The trade list's height: its share of the body (the goods 3 : the trade 2), at most its cap, from the paint
	 * that shows a change (#2475 S2, UAcHudPanel::NativeSettleMeasure), so the goods never move a frame late.
	 */
	bool NativeSettleMeasure() override;
	UWidget* BuildFooterActions();
	void ApplyVendor();
	/** The commit's question in the prompt while the trade waits for it; gone when it no longer does. */
	void ApplyPrompt(const FAcVendorTransactionStatus& Transaction);
	/** The footer: only what the game does not say (a refusal, not enough money, why a close waits). */
	void ApplyFooter(const FAcVendorTransactionStatus& Transaction, bool bAffordable, bool bBuying);
	/** Say something in the footer until the player next acts. */
	void SetNote(const FText& Text, EAcUiTone Tone);

	/** The goods' rows (AcVendorWidgetRows.cpp). */
	void ApplyListRows(const FAcUiVendor& Vendor, const TArray<FAcUiVendorItem>& Items);
	/**
	 * #2403: offer the categories ForSale holds and keep the goods of the chosen one: the player's choice
	 * while it is offered, else All (forgotten). A loading list keeps the choice.
	 */
	TArray<FAcUiVendorItem> FilterByCategory(const FAcUiVendor& Vendor, const TArray<FAcUiVendorItem>& ForSale);
	UAcUiListRow* AcquireListRow(int32 SlotIndex);
	/**
	 * #2321: a goods row's rich tooltip, the Inventory's item tooltip for Iid with the row's trade lines;
	 * its name and trade lines alone while no Inventory is up. Empty when the row's item has left the list.
	 */
	FAcUiRichTooltipContent BuildRowTooltip(int64 Iid);
	void ApplyStagedRows(const FAcUiVendor& Vendor, const TArray<FAcUiVendorStageEntry>& Stage);
	FAcVendorStagedRow& AcquireStagedRow(int32 SlotIndex);
	/** The lines' -, + and remove buttons, which a gamepad that steps to a line as one has no use for. */
	void ShowLineButtons(bool bShow);
	/** An item's art for a slot, its effect traced by Rim (made on first use). */
	FAcUiItemArt ResolveArt(const FAcUiVendorItem& Item, TObjectPtr<UMaterialInstanceDynamic>& Rim);
	/**
	 * The icon of the currency Wcid is (null when none is known): a stack of it in the player's pack,
	 * then among the vendor's goods, then one seen earlier this session.
	 */
	UTexture2D* ResolveCurrencyIcon(int64 Wcid);
	/** The art DID ResolveCurrencyIcon draws (0: none known), remembering what it finds. */
	int64 CurrencyIconDid(int64 Wcid);
	/** Show Amount of the vendor's currency (or pyreals: a sale's payment) on a currency control. */
	void ApplyCurrency(UAcUiCurrency& Currency, int64 Amount, bool bPyreals, const FAcUiVendor& Vendor,
		bool bUnitLabel = true);
	/**
	 * Put the player's SourceIids on the sell list, as a drop of them does; the footer says what the vendor refused.
	 * One stack of more than one the vendor would buy asks how many first (#1989, AskSellQuantity) unless bWhole.
	 */
	void StageSellDrop(const TArray<int64>& SourceIids, bool bWhole = false);
	/**
	 * #1989: "Sell how many Throwing Darts?" in the footer's prompt, 1 to the stack's count, starting at all of it.
	 * Its answer stages all of it (StageSellDrop) or splits the part off (UAcInventoryDomain::StageVendorSell).
	 */
	void AskSellQuantity(int64 Iid, int64 Count, const FString& Name);
	/** "Sell how many Throwing Darts?": the stack's plural once known, else the name it was asked with. */
	FText MakeSellQuestion(int64 Iid) const;
	/**
	 * #1989, as Take Some follows its stack (#2320): the stack asked about is gone, no longer sellable, on the
	 * sell list already, or down to one: the question closes, answered no, nothing staged; a lower count
	 * re-clamps the maximum. Its words follow the stack's plural once known.
	 */
	void WatchSellQuestion();
	/** The live count of the player's stack Iid the vendor would buy now; 0 when it cannot be staged. */
	int64 FindSellableCount(int64 Iid) const;
	/** The answer to "Sell how many": all of it whole, else the part split off; the footer says what failed. */
	void StageSellQuantity(int64 Iid, int64 Quantity);
	/** Stage a double-clicked row: one more of the vendor's item, or with a Size up to the next multiple of it. */
	void StageRow(const FAcUiPayload& Payload, int64 Size = 1);
	void StepCategory(int32 Way);
	/** The empty trade list's hint, in the words of the device in use. */
	void ApplyTradeHint();
	/**
	 * What dropping Operation on the window would do: Accept when at least one dragged item would go on
	 * the sell list; Reject when none would (the vendor won't buy it, the trade or another request is
	 * under way) or it is a loot item; None for anything else.
	 */
	EAcUiItemSlotDrop DropVerdictFor(const UDragDropOperation* Operation) const;
	void ShowDropVerdict(EAcUiItemSlotDrop Verdict);

	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> Domain;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> BoundModel;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome;
	/** The vendor's name, a line of the body (the frame's title is the window's own). */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> NameText;
	UPROPERTY(Transient) TObjectPtr<UAcUiCurrency> Purse;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> StockList;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> StockState;
	/** #2403: the goods' category filter, in the "For sale" heading row. */
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> CategoryDropdown = nullptr;
	/** The goods and the trade list: the room the trade list takes its share of. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Body = nullptr;
	/** The trade list's part of the body, its height set by NativeSettleMeasure. */
	UPROPERTY(Transient) TObjectPtr<USizeBox> TradeBox = nullptr;
	/** The trade list's totals in its header, each shown while its list has lines. */
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> SellTotalGroup = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCurrency> SellTotal = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> BuyTotalGroup = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCurrency> BuyTotal = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> TradeScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> TradeList;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> TradeState;
	/** A drag's verdict, centred on the trade area (retail's drop lands on the sell list); collapsed at rest. */
	UPROPERTY(Transient) TObjectPtr<UImage> DropVerdict = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> ShownDropArt = nullptr;
	EAcUiItemSlotDrop ShownDropVerdict = EAcUiItemSlotDrop::None;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ClearButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CommitButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> CommitPrompt;
	UPROPERTY(Transient) TObjectPtr<USizeBox> FooterBox;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> StockRows;
	/** Each pooled goods row's effect rim, by slot. */
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> StockRims;
	UPROPERTY(Transient) TArray<FAcVendorStagedRow> StagedRows;
	/** Currency icons seen this session, by the currency's WCID (its art's DID). */
	TMap<int64, int64> CurrencyIconDids;
	/** The trade list's arrangement last laid out: its sales and purchases. */
	int32 ArrangedSales = -1;
	int32 ArrangedBuys = -1;
	/** The trade list's lines last shown (an item and whether it is a sale): a new one scrolls into view. */
	TSet<TPair<int64, bool>> ShownLines;
	/** The category the player chose (#2403), for this vendor's session only: never saved. */
	FName ChosenCategory = TEXT("All");
	/** The goods row the player picked (its item). */
	int64 SelectedIid = 0;
	/** The list row's item under the pointer (#2321), 0 for none. */
	int64 HoveredIid = 0;
	/** The window's own note in the footer (a drop's outcome, why a row cannot be staged). */
	FText Note;
	EAcUiTone NoteTone = EAcUiTone::Normal;
	/** The prompt is being put away because the trade stopped waiting (not the player's answer). */
	bool bPromptSettling = false;
	/** The trade list's hint speaks of the gamepad's buttons. */
	bool bHintsGamepad = false;
	bool bLineButtonsHidden = false;
	/** #1989: the name "Sell how many" falls back to until the stack's plural is known. */
	FString AskedSellName;
	/** The trade's status the window last showed (NativeTick applies a change). */
	uint8 AppliedState = 0;
	FString AppliedMessage;
	/** An apply asked for inside a click on the trade list (a line's remove) waits for the next tick. */
	FAcUiDeferredRebuild ContentRebuild;
};
