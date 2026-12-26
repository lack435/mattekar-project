#pragma once

#include "AcHudPanel.h"
#include "Kit/AcUiDeferredRebuild.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "AcCraftingWidget.generated.h"

class UAcCraftingDomain;
class UAcCraftingModel;
class UAcInventoryDomain;
class UAcInventoryItemWidget;
class UAcSettingsModel;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiContextMenu;
class UAcUiConfirmation;
class UAcUiInventoryModel;
class UAcUiStateBlock;
class UAcUiWindowFrame;
class UDragDropOperation;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UWrapBox;

/**
 * ADR 0040 / ADR 0046 P3-23: the Ust's salvage window on the kit. The frame's title ("Salvage"), its
 * close (the window manager's, the domain's CloseForPlayer) and a settings button that opens Salvage
 * Multiple in Settings; the staged items on item slots in staging order, then empty slots a drag lands
 * in (retail's salvage list: a drag shows its verdict on the slot under the pointer, by retail's accept
 * rule); a double-click, or a drag released outside the window (#2009), takes a staged item back out.
 * The footer says only the window's own things (a refusal, "Salvaging...", the result) beside Clear and
 * Salvage; Salvage asks first, in place (the kit
 * confirmation, Destructive, "Keep"). The results of this session show muted, newest first.
 */
UCLASS()
class ACBRIDGE_API UAcCraftingWidget final : public UAcHudPanel
{
	GENERATED_BODY()
public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcCraftingWidget(const FObjectInitializer& ObjectInitializer);
	void SetCraftingDomain(UAcCraftingDomain* InDomain);
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	/** A dropped selection is staged whole. */
	bool TakesDroppedSelectionAt(const FVector2D& ScreenPosition) const override { return IsPointerOverShownFrame(ScreenPosition); }
	/** While a salvage session is open, an Inventory double-click stages the item (or the footer says why not). */
	bool TakeDoubleClickedItem(int64 Iid) override;
	TOptional<FText> GetDoubleClickedItemLabel() const override;
	void DescribeForGamepad(FAcGamepadWindow& Out) override;

	/** Tooling (ac_inventory crafting_stage): drop owned Iids on the window, as a drag of them would. */
	bool DropOwnedItemsForTooling(const TArray<int64>& Iids);
	/** Tooling (ac_inventory crafting_remove): take Iid back out, as a double-click on its slot does. */
	bool RemoveStagedItem(int64 Iid);
	/** Tooling (ac_inventory crafting_clear): the Clear button. */
	void ClearForTooling();
	/** Tooling (ac_inventory crafting_submit): the Salvage button, which only asks (the answer is the player's). */
	void SubmitForTooling();
	/** Salvage is asking its question. */
	bool IsConfirmationPending() const;
	/** Tooling (ac_inventory preview_drop target=crafting): show Operation's verdict on the first empty slot. */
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
	friend struct FAcCraftingWidgetTestAccess;
	UFUNCTION() void HandleCraftingChanged();
	UFUNCTION() void HandleInventoryChanged();
	/** Item art may resolve now that did not when the staged slots were filled (#2525). */
	void HandleItemIconsChanged();
	void HandleItemIconSizeChanged();
	int32 GetSlotIconSize() const;
	UFUNCTION() void HandleSettingsChanged();
	UFUNCTION() void HandleSettingsClicked();
	void HandleSalvageMultipleChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleDimOtherChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleDimUnsalvageableChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	/** The options menu's checks show the options as they are (Salvage Multiple waits while its owner applies). */
	void SyncOptions();
	/** The Inventory's dimming follows this window's session, staging and options. */
	void RefreshInventoryDimming() const;
	/** Build the options menu's content (the settings button opens it). */
	UWidget* BuildOptionsMenu();
	void HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleSubmitClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandlePromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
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
	void ApplyModel();
	void ApplyStaged();
	void ApplyEmptySlots();
	void ApplyFooter();
	void ApplyHistory();
	void ApplyTheme();
	/** A question no longer about what is staged goes without an answer. */
	void SettlePrompt();
	/** Read the committed Salvage Multiple option; true when it changed. */
	bool UpdateObservedSalvagePolicy();
	/**
	 * #2475 S2: the slots wrap at the list's width and the empty slots fill its height, from the paint that shows a
	 * change (UAcHudPanel::NativeSettleMeasure), so the window opens laid out.
	 */
	bool NativeSettleMeasure() override;
	int32 ViewColumns() const;
	int32 ViewRows() const;

	UPROPERTY(Transient) TObjectPtr<UAcCraftingDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCraftingModel> CraftingModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> InventoryDomain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> InventoryModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSettingsModel> SettingsModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SettingsButton = nullptr;
	/** The settings button's menu: Salvage Multiple and the Inventory's dimming (CraftingSettingsMenu). */
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> SettingsMenu = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> SalvageMultipleCheck = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> DimOtherCheck = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> DimUnsalvageableCheck = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HintText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> SlotScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWrapBox> SlotGrid = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> PendingState = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> StagedPool;
	/** The staged items shown, in staging order (the first entries of StagedPool). */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> StagedWidgets;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> EmptySlotPool;
	UPROPERTY(Transient) TObjectPtr<USizeBox> HistoryFrame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> HistoryScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HistoryText = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> FooterBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> Prompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ClearButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SubmitButton = nullptr;
	/** The staging the pending question asks about. */
	TArray<int64> AskedStaging;
	FText Note;
	EAcUiTone NoteTone = EAcUiTone::Normal;
	/** The domain status the note was set against: a new status replaces the note. */
	FString NoteStatus;
	FAcUiDeferredRebuild StagedRebuild;
	int32 ActiveEmptySlots = 0;
	int32 CountedColumns = 0;
	int32 CountedRows = 0;
	int32 CountedSlotSize = 0;
	/** The list's height as the last settle pass laid it out, in layout units (0 until then). */
	float SlotViewHeight = 0.0f;
	bool bStagingDropInProgress = false;
	/** Answering the prompt from the window itself (the staging moved on): no handler acts. */
	bool bPromptSettling = false;
	bool bObservedSalvagePolicy = false;
	bool bObservedSalvagePolicyAvailable = false;
	bool bObservedSalvagePolicyInitialized = false;
};
