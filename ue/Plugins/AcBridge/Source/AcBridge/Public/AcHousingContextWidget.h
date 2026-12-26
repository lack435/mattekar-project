#pragma once

#include "AcHudPanel.h"
#include "Kit/AcUiDeferredRebuild.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "AcHousingContextWidget.generated.h"

class UAcHousingDomain;
class UAcHousingModel;
class UAcInventoryDomain;
class UAcInventoryItemWidget;
class UAcUiButton;
class UAcUiConfirmation;
class UAcUiInventoryModel;
class UAcUiListRow;
class UAcUiStateBlock;
class UAcUiWindowFrame;
class UDragDropOperation;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UVerticalBox;
class UWrapBox;

/**
 * ADR 0038 / ADR 0046 P3-24: a housing marker's window on the kit. The frame's title ("Housing"), its
 * close (the window manager's: the domain's CloseForPlayer, until the marker is used again); what the
 * house is and asks (a header line, the level and landscape rules muted, a requirement row each with
 * what is paid and still needed); the staged payment on item slots in staging order, then empty slots a
 * drag lands in (retail's slumlord lists: a drag shows its verdict on the slot under the pointer, by
 * retail's accept rule, which the domain owns); a double-click takes a staged item back out. The footer
 * says only the window's own things (a refusal, "Buying..." / "Paying...", a failure) beside Clear and
 * Buy (Pay for maintenance); Buy on a landscape house asks retail's question first, in place.
 */
UCLASS()
class ACBRIDGE_API UAcHousingContextWidget final : public UAcHudPanel
{
	GENERATED_BODY()
public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcHousingContextWidget(const FObjectInitializer& ObjectInitializer);
	void SetHousingDomain(UAcHousingDomain* InDomain);
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	/** A dropped selection is staged whole. */
	bool TakesDroppedSelectionAt(const FVector2D& ScreenPosition) const override { return IsPointerOverShownFrame(ScreenPosition); }
	/** While the window is shown, an Inventory double-click stages the item (or the footer says why not). */
	bool TakeDoubleClickedItem(int64 Iid) override;
	TOptional<FText> GetDoubleClickedItemLabel() const override;
	void DescribeForGamepad(FAcGamepadWindow& Out) override;
	/** Show what the domain holds now (or hide, with no marker's window to show). */
	void RefreshContext();

	/** Tooling (ac_inventory housing_stage): drop owned Iids on the window, as a drag of them would. */
	bool DropOwnedItemsForTooling(const TArray<int64>& Iids);
	/** Tooling (ac_inventory housing_remove): take Iid back out, as a double-click on its slot does. */
	bool RemoveStagedItem(int64 Iid);
	/** Tooling (ac_inventory housing_clear): the Clear button. */
	void ClearForTooling();
	/** Tooling (ac_inventory housing_submit): the Buy / Pay button (a landscape Buy only asks). */
	void SubmitForTooling();
	/** Buy is asking its question. */
	bool IsConfirmationPending() const;
	/** The footer's line as shown (empty while the question has the footer). */
	FText GetFooterText() const;
	/** Tooling (ac_inventory preview_drop target=housing): show Operation's verdict on the first empty slot. */
	EAcUiItemSlotDrop PreviewDropForTooling(const UDragDropOperation* Operation);
	/** Put away every drag verdict the window shows. */
	void ClearDropPreview();

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry,
		const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	virtual bool NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	virtual void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	friend struct FAcHousingContextWidgetTestAccess;
	void HandleContextChanged();
	UFUNCTION() void HandleInventoryChanged();
	/** Item art (the staged payment, the Pyreal) may resolve now that did not when it was shown (#2525). */
	void HandleItemIconsChanged();
	void HandleItemIconSizeChanged();
	int32 GetSlotIconSize() const;
	void HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleSubmitClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandlePromptConfirmed(UAcUiConfirmation& InPrompt, const FAcUiPayload& Payload);
	void HandlePromptDismissed(UAcUiConfirmation& InPrompt, const FAcUiPayload& Payload);
	void HandleStagedDoubleClicked(UAcUiItemSlot& Tile, const FAcUiPayload& Payload);
	/** #2009: a staged tile's drag (none while a request runs); a release outside the window takes it back out. */
	UDragDropOperation* HandleStagedDrag(UAcUiItemSlot& Tile, const FPointerEvent& Event);
	void HandleStagedTakeBack(int64 Iid);
	bool HandleEmptySlotDrop(UAcUiItemSlot& Tile, UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	/** Stage a drag's items (owned only); the footer says what could not go. True: the window took it. */
	bool HandleInventoryDrop(UDragDropOperation* Operation);
	/** What a drop of Operation would do: Accept when any of it would stage; a loot item is refused. */
	EAcUiItemSlotDrop DropVerdictFor(const UDragDropOperation* Operation) const;
	/** The footer's own note (a refusal, the drop's outcome); empty shows the domain's status. */
	void SetNote(const FText& Text, EAcUiTone Tone);
	/** The house's price or maintenance is not all paid. Only while a house is shown. */
	bool IsAnythingOwed() const;
	void ApplyModel();
	void ApplyHeader();
	void ApplyRequirements();
	void ApplyStaged();
	void ApplyEmptySlots();
	void ApplyFooter();
	void ApplyTheme();
	UAcUiListRow* AcquireRequirementRow(int32 SlotIndex);
	UTexture2D* ResolvePyrealIcon() const;
	/** A question no longer about what is staged goes without an answer. */
	void SettlePrompt();
	/**
	 * #2475 S2: the slots wrap at the list's width and the empty slots fill its height, from the paint that shows a
	 * change (UAcHudPanel::NativeSettleMeasure), so the window opens laid out.
	 */
	bool NativeSettleMeasure() override;
	int32 ViewColumns() const;
	int32 ViewRows() const;

	UPROPERTY(Transient) TObjectPtr<UAcHousingDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcHousingModel> HousingModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> InventoryDomain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> InventoryModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HeaderText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> RulesText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PaymentArea = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> RequirementList = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> RequirementRows;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HintText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> SlotScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWrapBox> SlotGrid = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> StateBlock = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> StagedPool;
	/** The staged items shown, in staging order (the first entries of StagedPool). */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> StagedWidgets;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> EmptySlotPool;
	UPROPERTY(Transient) TObjectPtr<USizeBox> FooterBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> Prompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ClearButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SubmitButton = nullptr;
	/** The pooled grid and rows are taken out and put back: never while Slate routes input (#1928). */
	FAcUiDeferredRebuild ContentRebuild;
	/** The staging the pending question asks about. */
	TArray<int64> AskedStaging;
	FText Note;
	EAcUiTone NoteTone = EAcUiTone::Normal;
	/** The domain status the note was set against: a new status replaces the note. */
	FString NoteStatus;
	int32 ActiveEmptySlots = 0;
	int32 CountedColumns = 0;
	int32 CountedRows = 0;
	int32 CountedSlotSize = 0;
	/** The list's height as the last settle pass laid it out, in layout units (0 until then). */
	float SlotViewHeight = 0.0f;
	bool bStagingDropInProgress = false;
	/** Answering the prompt from the window itself (the staging moved on): no handler acts. */
	bool bPromptSettling = false;
};
