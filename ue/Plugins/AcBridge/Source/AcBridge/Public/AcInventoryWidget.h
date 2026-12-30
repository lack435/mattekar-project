#pragma once

#include "CoreMinimal.h"
#include "AcGamepadWindow.h"
#include "AcEscapeDismissable.h"
#include "AcTargetHud.h"
#include "AcUiInventoryModel.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "AcInventoryWorldDropTarget.h"
#include "AcInventoryItemAction.h"
#include "AcInventoryDragOperation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiDeferredRebuild.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiRichTooltip.h"
#include "Templates/Function.h"
#include "AcInventoryWidget.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcCraftingWidget;
class UAcExternalInventoryDragOperation;
class UAcInventoryRetailSurface;
class UAcRetailUiDomain;
class UAcHousingContextWidget;
class UAcInventoryDragOperation;
class UAcInventoryPackDragOperation;
class UAcWorldObjectDragOperation;
class UAcInventoryDomain;
class UAcInventoryItemWidget;
class UAcInventoryWidget;
class UAcPaperDollFigureWidget;
class UAcPaperDollPortraitDomain;
class UAcUiButton;
class UAcUiCheckBox;
class UAcSettingsModel;
class UAcUiConfirmation;
class UAcUiContextMenu;
class UAcUiSection;
class UAcUiDropdown;
class UAcUiStateBlock;
class UTexture2D;
class UTextureRenderTarget2D;
class UAcUiTabStrip;
class UAcUiTextField;
class UAcUiWindowFrame;
class UBorder;
class UDragDropOperation;
class UGridSlot;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UTexture2D;
class UImage;
class UMaterialInterface;
class UCanvasPanel;
class UUniformGridPanel;
class UVerticalBox;
class UWidget;
class UWrapBox;

namespace AcCore
{
	struct FUiLayoutDat;
	struct FWorldDropDecision;
}

/**
 * ADR 0017 backpack and equipment, and the serialized P2 operation surface, on the ADR 0046 kit
 * (P3-14): a window frame (settings in the title row), a search field and sort and filter dropdowns,
 * the item grid, and the retail pack column (burden, the main pack, a frame per unlocked side-pack
 * slot). Item details live in each slot's rich tooltip. Give, drop,
 * compaction and moving a selection ask through one kit confirmation under the body; the frame's
 * footer says what the game does not (a refusal, a move's progress).
 *
 * P3-20b: every item is a kit item slot (UAcUiItemSlot) on a zero-gap grid, the pack column's packs
 * are bare slots (fullness over the art, the open pack ringed), and empty slots fill the grid's view
 * while the open pack has room: drop targets that take an item at the pack's end.
 *
 * P3-20c: the paper doll is a collapsible band above the grid (it replaced the Equipment tab): retail's
 * places where retail's doll puts them, each a kit item slot holding what is worn there (a multi-region
 * item in every place it covers) or, empty, retail's slot-type underlay. A drop on a place equips the
 * item there (retail's doll drop); a sigil place shows only once its aetheria bit is set.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcInventoryWidget : public UAcHudPanel, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcInventoryWidget(const FObjectInitializer& ObjectInitializer);
	void SetInventoryDomain(UAcInventoryDomain* InDomain);
	UAcInventoryDomain* GetInventoryDomain() const { return Domain; }
	void SetInventoryOpen(bool bOpen);
	/**
	 * #2290: ask, under the body, how many of the stack Iid (StackCount of it, called Name; on the ground or,
	 * #2300, in the open container) to take into a pack: 1 to all but one, starting at half. Take sends
	 * UAcInventoryDomain::TakePartOfStack.
	 */
	void AskTakePartOfStack(int64 Iid, int32 StackCount, const FString& Name);
	bool IsInventoryOpen() const { return bInventoryOpen; }
	/**
	 * A pending question, then selection mode, then a running move; else false (the window closes). Its
	 * menus close before any of this (Escape's DismissMenus step).
	 */
	virtual bool DismissForEscape() override;
	void SelectContainer(int64 ContainerIid);
	void SelectItem(int64 Iid);
	/** A click chose Iid: true when it made a single selection (no selection mode), one the game selects too (#7487). */
	bool SelectItemFromInput(int64 Iid, bool bCtrlDown, bool bShiftDown);
	/** The items a drag from Iid carries: the selection when Iid is in it, else Iid alone (selection mode stays as it was). */
	TArray<int64> PrepareOwnedItemDrag(int64 Iid);
	/**
	 * Drop Operation on the owned item TargetIid, the pointer on its trailing half or not: combine
	 * the stacks (in any view, as retail merges first), put it before or after the item (Pack order:
	 * a real move; My order: the player's own order), or nothing (a sorted view). False leaves it to
	 * the window's ground. The window previews the same (PreviewDropAt) while a drag is over it.
	 */
	bool DropOntoItem(UDragDropOperation* Operation, int64 TargetIid, bool bTrailingHalf);
	bool FindOwnedItem(int64 Iid, FAcUiInventoryItem& OutItem) const;
	bool DropInventoryOperation(UDragDropOperation* Operation, int64 ContainerIid);
	/** While Operation is dragged, the world under the windows takes its drop (DropInventoryOperationToWorld). */
	void TrackWorldDrag(UDragDropOperation* Operation);
	/**
	 * #3490: start a drag of Object, lying on the ground (its iid, item type and icon as the bridge named them), from
	 * the world press Event moved past the orbit threshold: retail's drag from the world into a pack or onto the
	 * player. False when nothing started (no ground object, no window under the pointer, or a drag already running).
	 */
	bool BeginWorldObjectDrag(const FAcUiInventoryItem& Object, const FPointerEvent& Event);
	bool DropInventoryOperationToWorld(
		UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	/** Some presented window would keep a whole selection dropped at ScreenPosition (TakesDroppedSelectionAt). */
	bool IsPointerOverMultiItemDropTarget(const FVector2D& ScreenPosition) const;
	/** A selection dropped on the open Inventory stays whole. */
	bool TakesDroppedSelectionAt(const FVector2D& ScreenPosition) const override;
	void DescribeForGamepad(FAcGamepadWindow& Out) override;
	void SetGamepadPane(int32 Pane) override;
	/**
	 * An owned item's drag lifted from Source (its slot, or the paper doll's figure): the selection when Item is in
	 * it, and its picture at TileSize (the tile it came from).
	 */
	UDragDropOperation* CreateOwnedDrag(UUserWidget& Source, const FAcUiInventoryItem& Item, int32 TileSize);
	/**
	 * P3-20e, a drop on the loot window (its item slots, its empty slots, its ground): one owned, unworn
	 * item is stored (a hook: placed on it); several are stored one at a time (Protected ones stay; a hook
	 * refuses them); a worn item, a pack on a hook, or a drop while a request runs is refused and the loot
	 * window's footer says why (OutRefusal). True when a request (or the bulk store) started.
	 */
	bool DropOnExternalContainer(UDragDropOperation* Operation, FText& OutRefusal, int64 DestinationIid = 0);
	/**
	 * What a drag of Operation would do dropped on the loot window: accept, or reject (none: not an owned drag).
	 * DestinationIid is the container shown or a pack in it (#1800; 0: the container).
	 */
	EAcUiItemSlotDrop ExternalDropFeedback(const UDragDropOperation* Operation, int64 DestinationIid = 0) const;
	/**
	 * A drop on one of the grid's empty slots: at the end of the pack (Pack order), of My order, or, for
	 * an item coming in (a loot item, a worn one), of the open pack (every pack as one: the first pack
	 * with room). A pack is refused (packs go in the pack column). True: the drop is the grid's.
	 */
	bool DropOnEmptyCell(UDragDropOperation* Operation);
	bool TakeExternalItemToContainer(int64 Iid, int64 ContainerIid, int32 Ordinal = INDEX_NONE);
	/**
	 * P3-20c, a drop on the paper doll's place DollIndex (AcInventoryHelpers::DollSlots()): one owned item
	 * the place takes is equipped there (one EQUIP_SLOT; an occupied weapon or jewellery place swaps);
	 * anything else is refused without asking the game, and the footer says why (several items, a loot
	 * item, a place it does not go, a locked sigil, the armour in the way). True: the drop is the doll's.
	 */
	bool DropOnDollSlot(int32 DollIndex, UDragDropOperation* Operation);
	/** As DropOnDollSlot, on the place whose drop asks for Location (0x200 the chest; ac.Inventory.DropOn slot=). */
	bool DropOnDollLocation(UDragDropOperation* Operation, int64 Location);
	/** A worn item's tooltip on the doll: the item's, and a warning when its sigil place is locked. */
	FAcUiRichTooltipContent BuildDollTooltip(int32 DollIndex, int64 Iid) const;
	/** The paper-doll band is open (not collapsed). */
	bool IsEquipmentOpen() const;
	int64 GetSelectedContainerIid() const { return SelectedContainerIid; }
	// ADR 0017 P9b2: the currently-selected item (0 if none). Exposed so the ADR 0011 mirror can
	// sample GetComparisonSummary against the REAL selection instead of a hard-coded fixture iid.
	int64 GetSelectedItemIid() const { return SelectedItemIid; }
	// ADR 0017 P9a: advances once per actual tab/grid rebuild, not once per applied
	// snapshot. The harness asserts it stays flat while the inventory is idle, which
	// is what makes the "no hover-latency regression" gate falsifiable.
	uint64 GetContentRebuildCount() const { return ContentRebuildCount; }
	// ADR 0017 P9a: ApplyModel invocations that got as far as the content gate. The
	// gate's value is calls > rebuilds -- ApplyModel runs from window toggles, widget
	// construction, palette refreshes and local annotation edits, not only from new
	// snapshots. Counting snapshot applies instead measured the wrong thing: the live
	// bridge skips publishing an unchanged inventory snapshot entirely
	// (PublishInventoryV41 memcmps and returns), so "applies without a rebuild" is not
	// an event that occurs in production.
	uint64 GetContentApplyCount() const { return ContentApplyCount; }
	void ExecuteItemAction(int64 Iid, EAcInventoryItemAction Action);
	/** Give Iid to TargetIid as the item menu's Give does, with its questions (#9506). */
	void GiveItemTo(int64 Iid, int64 TargetIid);
	/** Equip Iid in the doll's place at Location (the item menu's slot choice: a wrist, a ring, the shield slot). */
	void ExecuteEquipToSlot(int64 Iid, int64 Location);
	/**
	 * P3-20d: the item menu (InventoryItemMenu) for the owned item Iid, a grid or doll slot's right-click:
	 * the item is selected and its menu opens at ScreenPosition. False when there is no such item.
	 */
	bool OpenItemMenu(int64 Iid, const FVector2D& ScreenPosition);
	/** The entries the item menu shows for Iid now, in order (what OpenItemMenu shows). */
	TArray<FAcUiMenuItem> BuildItemMenuEntries(int64 Iid) const;
	/**
	 * A double-click on an owned item: while a context window is open (Salvage, a chest, the Vendor) a pack
	 * item goes to the topmost one (UAcHudPanel::TakeDoubleClickedItem, review S1); otherwise the client's
	 * Use (wields it from a pack, stows it when worn, uses it otherwise).
	 */
	void UseItemFromDoubleClick(int64 Iid);
	void RefreshCompactionStatus() { ApplyOperationStatus(); }
	void RefreshBulkMoveStatus() { ApplyOperationStatus(); }
	void HandleBulkMoveStopped(bool bCompleted);
	bool IsItemActionEnabled(int64 Iid, EAcInventoryItemAction Action) const;
	FText ItemActionLabel(int64 Iid, EAcInventoryItemAction Action) const;
	/** Re-resolve the slots' art; with ChangedIcons, only the item slots that draw one of those icons (#3560). */
	void RefreshItemIcons(const TSet<uint32>* ChangedIcons = nullptr);
	void RefreshPresentationPreferences();
	// Tooling for the UI gallery and live checks (ac_inventory select_item, preview_drop, preview_clear,
	// icon_size): the window's own state, never saved.
	/** Select Iid as a click does (Ctrl: selection mode); 0 clears the selection and selection mode. */
	bool SelectItemForTooling(int64 Iid, bool bCtrlDown);
	/**
	 * Paint what a drag of SourceIid (owned, or in the open container) would show over Target: an item's
	 * iid (its leading half, or its trailing half when bTrailing), a pack's iid (its slot in the column),
	 * "empty" (the grid's first empty slot) or "pack_slot" (the column's first empty pack slot). Nothing
	 * is sent. Returns what the target shows (none, accept, into, reject, insert_before, insert_after),
	 * or empty when there is no such source or target on screen.
	 */
	FString PreviewDropForTooling(int64 SourceIid, const FString& Target, bool bTrailing);
	void ClearDropPreviewForTooling();
	/**
	 * ADR 0046 P3-23: ask the salvage window for its dimming rule again (the domain's GetSalvageSource) and
	 * lay it on the grid's items: the window calls it whenever its session, staging or options change, and
	 * when it closes (no rule: nothing is dimmed).
	 */
	void RefreshSalvageDimming();
	/** Show the grid at icon size Index (0 Small, 1 Medium, 2 Large) for this session; -1: the player's own. */
	int32 SetIconSizeForTooling(int32 Index);
	/** Open or collapse the paper-doll band for this session (never saved; unset: the player's own); returns whether it is open. */
	bool SetEquipmentOpenForTooling(TOptional<bool> bOpen);
	UTexture2D* ResolveItemIcon(int64 Did, bool bRequired) const;
	/** The domain ResolveItemIcon asks, which says whether art it could not give yet is still loading. */
	const UAcInventoryDomain* GetIconLoader() const { return Domain; }
	/**
	 * An owned item's rich tooltip, as it reads now: its name, what it is, the stats its cached
	 * details hold, how it compares with what it would replace, its inscription, and whether its
	 * details are still on the way; while a vendor is open, what it pays for the item or why it won't
	 * buy it (#2403). bFullDetail (Ctrl held: UAcTooltipWidget::IsFullDetailHeld) adds
	 * each listed spell's description. PlaceWarning (a paper-doll place's, such as a locked sigil
	 * slot) is a warning note after the status, before the Ctrl hint. Read-only: never asks the game
	 * for anything.
	 */
	FAcUiRichTooltipContent BuildItemTooltip(int64 Iid, bool bFullDetail = false,
		const FText& PlaceWarning = FText::GetEmpty()) const;
	/**
	 * #2321: a Vendor row's rich tooltip (the vendor's goods), the same item tooltip as the Inventory's
	 * with the row's trade lines (its price, how many are in stock) under the title. It reads the item's
	 * appraisal when one has come, and says "Appraising..." until then, not the Inspect hint (the row's
	 * hover asks for it). Empty when the item is not among the vendor's goods. Read-only.
	 */
	FAcUiRichTooltipContent BuildVendorItemTooltip(const FAcUiVendorItem& VendorItem,
		const FAcUiRichTooltipContent& TradeLines, bool bFullDetail = false) const;
	/**
	 * #2325: a loot window slot's rich tooltip (an item in the open chest or corpse), the same item tooltip
	 * as the Inventory's with ActionHint (how to take it) last. It reads the item's appraisal when one has
	 * come, and says "Appraising..." until then, not the Inspect hint (the slot's menu has none; its hover
	 * asks for it). Empty when Iid is not in the open container. Read-only.
	 */
	FAcUiRichTooltipContent BuildExternalItemTooltip(int64 Iid, const FText& ActionHint, bool bFullDetail = false) const;
	/**
	 * #3019: a trade window slot's rich tooltip (an item on either list of the open trade), the Inventory's item
	 * tooltip, appraised on hover as a loot slot's. Empty when Iid is not in the open trade. Read-only.
	 */
	FAcUiRichTooltipContent BuildTradeItemTooltip(int64 Iid, bool bFullDetail = false) const;
	/** The burden block's tooltip: the load, the penalty it brings, and what happens past each mark. */
	FAcUiRichTooltipContent BuildBurdenTooltip() const;
	/** The footer's status line: only what the game does not say (a refusal, progress, target mode's ask). */
	void SetFooter(const FText& Text, EAcUiTone Tone);
	/** Take back the footer's line when it is a refusal; how a combine or a move ended badly stays. */
	void ClearRefusal();
	/**
	 * F3 (ADR 0040): target mode asks here, under the body: Key is the Protected or Favorite question
	 * (AcInventoryWidgetParts::TargetUseForcePromptKey) or the client's (TargetUseQuestionPromptKey).
	 * Cancel reads "Keep"; the answer goes to UAcTargetedUseDomain.
	 */
	void AskTargetedUse(FName Key, int64 SourceIid, const FText& Question, const FText& ConfirmLabel, bool bDestructive);
	/** Target mode withdrew its question Key (the client's ended, or the target's context did): so does the prompt. */
	void WithdrawTargetedUseQuestion(FName Key);
	/**
	 * The paper doll's figure (not one of its places) is under ScreenPosition while it shows: target mode's pick of
	 * the player, and retail's drop on the figure (IsOverPortrait).
	 */
	bool IsOverDollFigure(const FVector2D& ScreenPosition) const;
	/**
	 * #1944, #2914: the doll's figure shows Figure (UAcPaperDollPortraitDomain's stage, composited onto the page),
	 * Source answering its pointer; null takes it off the page.
	 */
	void SetPortraitFigure(UMaterialInterface* Figure, UAcPaperDollPortraitDomain* Source);
	/** The figure has room to show: the band is open in portrait mode (not Slots), and the window shown. */
	bool IsPortraitShown() const;
	/** The figure's column on screen in pixels (the stage's target follows it). */
	FVector2D GetPortraitPresentedSize() const;
	/** The figure is under ScreenPosition while it shows, and none of the doll's shown places is. */
	bool IsOverPortrait(const FVector2D& ScreenPosition) const;
	/** #2914, retail's Slots option: the doll shows explicit armour places instead of its figure. */
	bool AreDollSlotsShown() const;
	/** Show the doll's armour places (true) or its figure for this session (never saved; unset: the player's own). */
	bool SetDollSlotsShownForTooling(TOptional<bool> bShown);
	/**
	 * Rest the pointer on the doll's figure at Uv (0..1 across and down; unset: leave it): "region=0x... iid=0x..."
	 * for the body region and the worn item there (0: no part, or nothing worn), empty while no figure shows.
	 */
	FString HoverDollFigureForTooling(const TOptional<FVector2D>& Uv);
	/** The model the window shows (null before it is bound). */
	const UAcUiInventoryModel* GetBoundModel() const { return BoundModel; }
	/** Original View's retail Inventory window is in place of the native one. */
	bool IsRetailWindowShown() const { return RetailWindow.IsValid(); }
	/**
	 * The view's mode for the window, ahead of a closed window's restyle on the frame after the switch (#6113): whether
	 * retail's window is, or is about to be, in place of the native one.
	 */
	bool IsRetailWindowMode() const
	{
		return bOriginalViewAppearancePending ? PendingOriginalViewAppearance.IsValid() : RetailWindow.IsValid();
	}
	/** The retail Inventory is the page Original View's panels window shows now (#5887). */
	bool IsRetailPageHosted() const;
	/** The retail paper-doll viewport can be prepared while the page is closed, unless Slots mode hides it. */
	bool FindRetailDollViewport(FIntRect& OutViewport) const;
	/** The retail paper doll's figure over the viewport (null: none, and the window's art shows there). */
	void SetRetailDollFigure(UTextureRenderTarget2D* Figure, const FIntRect& Viewport, UAcPaperDollPortraitDomain* Source);
	/** ADR 0046 P3-14b: an item slot's pointer entered or left an owned item (the domain's queue). */
	void NoteItemHovered(int64 Iid, bool bHovered);
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	/** #8710: collapsed Equipment allows shrinking to the registry minimum; open keeps at least one grid row. */
	FVector2D GetEffectiveResizeMinimumSize() const override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	/**
	 * #2475 S2: the grid's columns follow its width and its empty slots its height, from the paint that shows a
	 * change (UAcHudPanel::NativeSettleMeasure), so the window opens, and changes icon size, laid out.
	 */
	bool NativeSettleMeasure() override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry,
		const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	/** A drag over the window: the grid shows where a single item would land (PreviewDropAt). */
	virtual bool NativeOnDragOver(const FGeometry& InGeometry,
		const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	virtual void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	/**
	 * Where the native session sends Drag released at ScreenPosition, and the object under the pointer. False without
	 * a native session; OutTargetIid is then the character there, if any.
	 */
	bool PlanWorldDrop(const UAcInventoryDragOperation& Drag, const FVector2D& ScreenPosition, uint32& OutTargetIid,
		AcCore::FWorldDropDecision& OutDecision) const;
	/** Every route but a give and a drop on the ground. */
	void ApplyWorldDrop(UAcInventoryDragOperation& Drag, uint32 TargetIid, const AcCore::FWorldDropDecision& Decision);

	friend struct FAcInventoryWidgetTestAccess;
	friend class UAcInventoryDomain;
	friend class UAcInventoryItemWidget;
	friend class UAcInventoryRetailSurface;

	void UpdateOriginalViewLayout(const AcCore::FUiLayoutDat* Layout,
		TSharedPtr<const IAcOriginalViewUiAppearance> Appearance);
	/** The domain's per-frame step: restyles an open window now, and a closed one a frame later or as it opens (#6113). */
	void StageOriginalViewLayout(const AcCore::FUiLayoutDat* Layout,
		TSharedPtr<const IAcOriginalViewUiAppearance> Appearance);
	void ApplyPendingOriginalViewAppearance();
	/** Resolves the layout's pack column once; clears the appearance a layout cannot carry. False without the body. */
	bool ResolveOriginalViewAppearance(const AcCore::FUiLayoutDat* Layout,
		TSharedPtr<const IAcOriginalViewUiAppearance>& InOutAppearance);
	void ApplyOriginalViewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance);
	void ApplyOriginalViewFonts();
	/** The character's name as the world names it (an admin's "+Name"), for retail's title. */
	void SetOriginalViewPlayerName(const FString& Name) { OriginalViewPlayerName = Name; }
	/** #5387: while set, retail's window stands on Original View's retail UI host instead of this panel's frame. */
	void SetRetailUiHost(UAcRetailUiDomain* InHost) { RetailUiHost = InHost; }
	/** The domain's per-frame step for a hosted retail window: shown while the Inventory is open. */
	void SyncHostedRetailWindow();
	/**
	 * Original View with retail art: the retail Inventory window (AcInventoryRetailSurface) in place of the
	 * kit frame and its native body, or the native window back when Window is null.
	 */
	void ShowRetailWindow(TSharedPtr<IAcOriginalViewRetailWindow> Window);
	/** Fills the retail window from the model: the lists, the title, the contents label and the burden. */
	void ApplyRetailInventory();
	/** The retail Slots toggle: the player's own doll option, as the native check box sets it. */
	void ToggleRetailDollSlots();
	bool IsResizeOffered() const override;
	/** The retail window drags by its title bar with the HUD locked, as the kit frame's title does. */
	bool IsLayoutInteractionAlwaysEnabled() const override;
	FAcUiItemArt ResolvePackArt(const FAcUiInventoryItem& Pack) const;

	/** What the confirmation under the body is asking (its payload's Key). */
	enum class EPrompt : uint8 { None, Transfer, ForceProtected, Compaction, BulkMove };
	/** #2301: which "how many" question names a stack (its words follow the stack's plural name). */
	enum class EStackQuestion : uint8 { None, Give, Drop, Take };
	/** #2301: the stack a pending "how many" question names, so the words follow its plural once it is known. */
	struct FAskedStack
	{
		EStackQuestion Kind = EStackQuestion::None;
		int64 Iid = 0;
		/** The name it was asked with (the Inventory's singular, or the caller's). */
		FString Fallback;
		/** #2320: the stack's count was known while asked, so a Take on an outdated count waits for a new one. */
		bool bSourceCounted = false;
	};

	/** Lay the grid's dimming (the salvage rule, the open vendor's refusals) on its slots. */
	void ApplyItemDimming();
	/** Whether the grid dims Item now: the salvage window's rule, or the open vendor won't buy it (#2658). */
	bool IsItemDimmed(const FAcUiInventoryItem& Item) const;
	/**
	 * #2658: the open vendor refuses Item, by the verdict its tooltip and the item menu's Sell show (the
	 * bridge's acceptance flags and the appraisal-based refusals). Unknown (no complete vendor list, not a
	 * sell candidate) is not a refusal.
	 */
	bool IsRefusedByVendor(const FAcUiInventoryItem& Item) const;
	/**
	 * #2682: mark every Inventory tile (the grid, the paper doll, the pack column) whose item is on the open
	 * vendor's sell list (UAcUiInventoryModel::IsStagedForSale) with retail's sell-state art, and clear the rest.
	 */
	void ApplySellStagedMarks();
	/** The salvage window's rule that dims the grid's items while it is open (unbound: none). */
	TFunction<bool(const FAcUiInventoryItem&)> SalvageDimRule;
	/** The salvage window, when its domain has made it (tooling's preview_drop target=crafting). */
	UAcCraftingWidget* FindCraftingWindow() const;
	/** The Housing window, when its domain has made it (tooling's preview_drop target=housing). */
	UAcHousingContextWidget* FindHousingWindow() const;

	UFUNCTION() void HandleInventoryChanged();
	/** The open external container changed: what the item menu and the selection bar offer for it. */
	UFUNCTION() void HandleExternalContainerChanged();
	/**
	 * The vendor's list, its verdicts or the sell list changed, or it closed: the grid's vendor dimming (#2658)
	 * and the staged marks (#2682) follow.
	 */
	UFUNCTION() void HandleVendorChanged();
	UFUNCTION() void HandleOperationResult(const FAcUiInventoryOperationResult& Result);
	/** The footer's line for one of the window's refused requests (a use on something in plain words). */
	FText RefusalText(const FAcUiInventoryOperationResult& Result) const;
	UFUNCTION() void HandleSettingsClicked();
	UFUNCTION() void HandleSearchChanged(const FText& Text);
	UFUNCTION() void HandleWorldDragFinished(UDragDropOperation* Operation);
	UFUNCTION() void HandleDollDragFinished(UDragDropOperation* Operation);
	void HandleSortChanged(UAcUiDropdown& Dropdown, FName Key);
	void HandleFilterChanged(UAcUiDropdown& Dropdown, FName Key);
	void HandleSettingsButton(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleOneBagChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	/** The crafting-chance check: a second view of client option 26, asked of its owner (ADR 0021). */
	void HandleCraftChanceChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	/** Show option 26's committed value on the check, enabled only while the option can be set. */
	void SyncCraftChanceOption();
	UFUNCTION() void HandleSettingsModelChanged();
	void HandleSelectionBarButton(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandlePromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	/** #4010: the inscription's words as typed, kept to what an inscription carries. */
	UFUNCTION() void HandleInscriptionTyped(const FText& Text);
	UFUNCTION() void HandleIconSizeTab(int32 Index);
	// The item menu (AcInventoryWidgetMenus.cpp).
	void HandleItemMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	/** Why an item action is off now, for its entry's tooltip (empty: no reason to give). */
	FText ItemActionDisabledReason(int64 Iid, EAcInventoryItemAction Action) const;
	/** Close the item menu when the item it is for is gone. */
	void CloseStaleItemMenu();
	/** The item the open item menu is for (0: none). */
	int64 ItemMenuIid = 0;

	// Rearranging by drag (AcInventoryWidgetDrop.cpp).
	/** What a drop of one owned item on the grid does (on a slot, or at a place between slots). */
	struct FItemDrop
	{
		EAcInventoryItemDrop Kind = EAcInventoryItemDrop::None;
		/** The slot the preview marks: Kind's bar on its edge, or its merge outline. */
		int64 MarkIid = 0;
		/** One owned item: the drop is the item's to take, even when it does nothing. */
		bool bOneItem = false;
		/** What it would do but cannot yet (the inventory is still loading, or a request is running). */
		EAcInventoryItemDrop Waiting = EAcInventoryItemDrop::None;
		int64 SourceIid = 0;
		int64 TargetIid = 0;
		/** Pack order: the pack and the index the item moves to. */
		int64 PackIid = 0;
		int32 Index = 0;
		/** A worn item's pack is full (or holds no items): it can't go there. */
		bool bNoRoom = false;
		/** Merge: how many join the stack. A move: how many split off into the pack (0: the whole item moves). */
		int32 Quantity = 0;
		/** My order: the whole order after the move. */
		TArray<int64> ManualOrder;
		bool bMergeFromGround = false;
	};
	FItemDrop PlanItemDrop(const UDragDropOperation* Operation, int64 TargetIid, bool bTrailingHalf) const;
	/**
	 * One owned item dropped at ScreenPosition on the Items grid: onto the slot under it (as
	 * PlanItemDrop), else at the place between items the point is nearest (a gap, a row's end, below
	 * the last row). Not bOneItem off the grid, or for anything but one owned item.
	 */
	FItemDrop PlanDropAt(const UDragDropOperation* Operation, const FVector2D& ScreenPosition) const;
	/**
	 * One owned item dropped at Place among the grid's items Shown (at display Slots, Columns to a
	 * row), the pointer on grid row Row: the preview marks the item before the place when it is on
	 * that row (a gap, a row's end), else the item after it.
	 */
	FItemDrop PlanPlaceDrop(const UDragDropOperation* Operation, const TArray<int64>& Shown, const TArray<int32>& Slots,
		int32 Columns, int32 Place, int32 Row) const;
	/**
	 * Complete Drop (its source set) as a reorder, when the view has one: Pack order moves the item
	 * in PackIid, My order rearranges the player's own order; a sorted view has none. PlaceIn maps
	 * that order to the place dropped at (-1: nowhere). A worn item, and part of a stack (its split,
	 * #5403: a new stack), go into PackIid in any view: to the place in Pack order, else to the pack's
	 * end (Into); bNoRoom when the pack has none.
	 */
	void PlanReorder(FItemDrop& Drop, int64 PackIid, TFunctionRef<int32(const TArray<int64>&)> PlaceIn,
		EAcInventoryItemDrop Kind, bool bSplitWornStack = false) const;
	/** How many of Item a drag of it carries (#5403: the retail toolbar's split; else all of it). */
	int32 DragQuantity(const FAcUiInventoryItem& Item) const;
	/** The part of the owned stack Item a drag splits off (less than all of it), or 0 when the whole item goes. */
	int32 DragSplit(const FAcUiInventoryItem& Item, bool bSplitWornStack = false) const;
	/** Send (or apply, for My order) what a drop planned; false when it could not go now. */
	bool ApplyItemDrop(const FItemDrop& Drop);
	/**
	 * #10294: Quantity of the carried stack Iid put in another pack, PackIid, joins the first stack of its kind there
	 * with room for all of it (UAcUiInventoryModel::FindStackToJoin). Not bOneItem when it joins none: it goes in as an
	 * item does. A worn item, a protected one and one already in that pack join nothing by themselves.
	 */
	FItemDrop PlanPackJoin(int64 Iid, int64 PackIid, int32 Quantity) const;
	/**
	 * A worn item, or part of a stack, dropped on a pack's button or the window's ground: it leaves the doll for that
	 * pack's end, or joins a stack of its kind there (PlanPackJoin), or splits off at its end.
	 */
	bool DropItemAtPackEnd(int64 Iid, int64 PackIid);
	/** The drag carries one worn item (OutIid). */
	bool IsOneWornItem(const UDragDropOperation* Operation, int64& OutIid) const;
	/** A single item dropped on the window's ground: its place on the grid; false leaves it to the pack drop. */
	bool DropOnGrid(UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	/**
	 * Anything else dropped on the window's ground: into the open pack (every pack as one: an item coming
	 * in goes to the first pack with room, and an owned one stays where it is); a pack is refused.
	 */
	bool DropOnGround(UDragDropOperation* Operation);
	/**
	 * Original View: a drop on an occupied grid cell. A carried item goes before the cell's item whichever half of the
	 * cell is under the pointer, as stock's does (#7029); one from the ground or a container takes the cell's ordinal.
	 */
	bool DropOntoRetailItem(UDragDropOperation* Operation, int64 TargetIid);
	bool DropExternalItem(const UAcExternalInventoryDragOperation& Drag, int64 ContainerIid, int32 Ordinal = INDEX_NONE);
	/** The drag carries a pack: one from the pack column (#3484), or a container's. */
	bool IsPackDrag(const UDragDropOperation* Operation) const;
	/** A pack dropped among the items: refused, as retail ("Cannot place container in item list"); true if so. */
	bool RefusePackAmongItems(const UDragDropOperation* Operation);
	/** A single owned or worn item dropped on an empty slot: into its stack there, the end of its pack or of My order. */
	FItemDrop PlanEmptyCellDrop(const UDragDropOperation* Operation) const;
	/** Several of the player's own items dropped on an empty slot with every pack shown as one in My order:
	 * OutOrder is that order with them moved to its end, keeping their order. False for any other drop. */
	bool PlanManualTailDrop(const UDragDropOperation* Operation, TArray<int64>& OutOrder) const;
	/** What an empty slot, a pack's slot or an empty pack slot shows for a drag of Operation over it. */
	EAcUiItemSlotDrop EmptyCellFeedback(const UDragDropOperation* Operation) const;
	EAcUiItemSlotDrop PackSlotFeedback(const UDragDropOperation* Operation, int64 PackIid, bool bStorage) const;
	EAcUiItemSlotDrop EmptyPackSlotFeedback(const UDragDropOperation* Operation) const;
	/**
	 * #3487: a side pack dropped on TargetPackIid's slot (0: an empty pack slot) in the pack column: Accept with the
	 * place it moves to (that pack's, or after the last), None where it stays, Reject for the main pack.
	 */
	EAcUiItemSlotDrop PackMoveVerdict(const UAcInventoryPackDragOperation& PackDrag, int64 TargetPackIid, int32& OutPlace) const;
	/** Move the pack as PackMoveVerdict says (an exact move into the player at that place), or say why it can't. */
	void MovePack(const UAcInventoryPackDragOperation& PackDrag, int64 TargetPackIid);
	/**
	 * #3491: what a drop of an object lying in the world would do. In the pack column (bPackSlot) TargetPackIid is a
	 * side pack's slot, the main pack's (the player) or an empty pack slot (0); elsewhere it is the pack an item goes
	 * into. A pack takes a pack slot while one is free (that pack's place, or after the last); anything else goes to
	 * the end of a pack with room; a pack among the items is refused.
	 */
	EAcUiItemSlotDrop WorldObjectVerdict(const UAcWorldObjectDragOperation& Drag, int64 TargetPackIid, bool bPackSlot,
		bool bStorage = true) const;
	/** #3490: the drag of a ground object BeginWorldObjectDrag hands to Slate (null: Object is not on the ground). */
	UAcWorldObjectDragOperation* MakeWorldObjectDrag(const FAcUiInventoryItem& Object);
	/**
	 * #3490: a world object dropped on the world: onto the player it is picked up (PickUpWorldObjectOntoSelf); anywhere
	 * else it stays where it lies. True: the drop is taken.
	 */
	bool DropWorldObjectToWorld(const UAcWorldObjectDragOperation& Drag, const FVector2D& ScreenPosition);
	/**
	 * #3490: pick a world object up onto the player, as retail's drop on the character does: a pack after the last
	 * pack while a pack slot is free, anything else to the end of the main pack, or of the first side pack with room.
	 * Said in a notice when there is no room (the Inventory may be closed).
	 */
	void PickUpWorldObjectOntoSelf(const UAcWorldObjectDragOperation& Drag);
	/** Pick the object up as WorldObjectVerdict says, or say why it can't be. */
	void PickUpWorldObject(const UAcWorldObjectDragOperation& Drag, int64 TargetPackIid, bool bPackSlot,
		bool bStorage = true, int32 SlotOrdinal = INDEX_NONE);
	/** A drop on a pack's slot: into it (a pack that holds nothing takes the drop and does nothing). */
	bool HandlePackSlotDrop(UAcUiItemSlot& PackSlot, UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	/** A drop on a pack's slot (bStorage: the pack holds items, a focus does not), and on an empty pack slot. */
	bool DropOnPack(int64 PackIid, bool bStorage, UDragDropOperation* Operation);
	FItemDrop PlanRetailPackIconDrop(const UDragDropOperation* Operation, int64 PackIid) const;
	bool DropOnRetailPackIcon(int64 PackIid, bool bStorage, UDragDropOperation* Operation);
	bool DropOnEmptyPackSlot(UDragDropOperation* Operation);
	/** A pack slot's drag: the pack, which moves among the pack slots or, a side pack, goes as the owned item. */
	UDragDropOperation* BeginPackDrag(int64 PackIid);
	/** A drop on an empty pack slot: a container's pack goes into the main pack's first free pack slot. */
	bool HandleEmptyPackSlotDrop(UAcUiItemSlot& PackSlot, UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	bool HandleEmptyCellDrop(UAcUiItemSlot& Cell, UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	void HandlePackSlotClicked(UAcUiItemSlot& PackSlot, const FAcUiPayload& Payload);
	// The gamepad (AcInventoryWidgetGamepad.cpp).
	FAcGamepadWindow::FItemPress DescribeItemPress(const UAcUiItemSlot& Place) const;
	/** Open the pack before or after the open one. */
	void StepPack(int32 Way);
	/** ADR 0046 P3-23: a pack's drag from the column (the main pack too), which only the salvage window takes. */
	UDragDropOperation* HandlePackSlotDrag(UAcUiItemSlot& PackSlot, const FPointerEvent& Event);
	/** The slot of Slots (its first Active) under ScreenPosition while Container shows them, or null. */
	UAcUiItemSlot* FindSlotAt(const TArray<TObjectPtr<UAcUiItemSlot>>& Slots, int32 Active, const UWidget* Container,
		const FVector2D& ScreenPosition) const;
	/** Show a drag's verdict on one empty, pack or empty pack slot (null: on none). */
	void SetSlotDropPreview(UAcUiItemSlot* PreviewSlot, EAcUiItemSlotDrop Feedback);
	/** Retail's art for a drag's Verdict on a slot (UAcInventoryDomain::ResolveDropVerdictArt); null: the kit's marks. */
	UTexture2D* DropVerdictArt(EAcUiItemSlotDrop Verdict) const;
	/** Show where a drag at ScreenPosition would land (one slot's bar or outline; nothing on a no-op). */
	void PreviewDropAt(const UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	/** A pack's items in their order (their ordinals), not its packs or anything wielded. */
	TArray<int64> PackOrder(int64 PackIid) const;
	/** Clear every slot's drop preview (a drag ended or left). */
	void ClearItemDropPreviews();
	/** The slot the drop preview shows on, and what it shows. */
	int64 DropPreviewIid = 0;
	EAcInventoryItemDrop DropPreviewKind = EAcInventoryItemDrop::None;
	/** The empty, pack or empty pack slot a drag's verdict shows on (null: none). */
	UPROPERTY(Transient) TObjectPtr<UAcUiItemSlot> DropPreviewSlot;

	// Layout (AcInventoryWidgetLayout.cpp).
	UWidget* BuildHeaderActions();
	// The paper doll (AcInventoryWidgetDoll.cpp).
	UWidget* BuildDollBand();
	/** Put each worn item in the places it covers, and each place's state (locked, its tooltip). */
	void RebuildDoll();
	void HandleDollExpansionChanged(UAcUiSection& Section, bool bExpanded, const FAcUiPayload& Payload);
	/** The sigil place at DollIndex is not open to items (its AetheriaBitfield bit is not known to be set). */
	bool IsDollSlotLocked(int32 DollIndex) const;
	/** An empty place's tooltip: its name, what a sigil place takes, a Gear Knight's plating. */
	FText DollSlotTooltip(int32 DollIndex) const;
	/** Item may be dropped on the place: it goes there, the place is open, nothing known is in the way. */
	bool IsDollSlotLegal(const FAcUiInventoryItem& Item, int32 DollIndex) const;
	/** What a place shows for a drag of Operation over it: accept, reject, or nothing (its own place). */
	EAcUiItemSlotDrop DollSlotFeedback(const UDragDropOperation* Operation, int32 DollIndex) const;
	/** The owned item a drag carries alone (false: several, a loot item, anything else). */
	bool IsOneOwnedItem(const UDragDropOperation* Operation, FAcUiInventoryItem& OutItem) const;
	/** While an owned item's drag runs, every place that would take it shows Legal. */
	void BeginDollDragFeedback(UDragDropOperation* Operation);
	void EndDollDragFeedback();
	/** Paint every place: the hovered one's verdict, else Legal while a drag runs, else nothing. */
	void PaintDollFeedback();
	/** The shown doll place under ScreenPosition while the band shows (INDEX_NONE: none, or the band's ground). */
	int32 FindDollSlotAt(const FVector2D& ScreenPosition) const;
	/** ScreenPosition is on the band (its header or its places' ground). */
	bool IsOverDollBand(const FVector2D& ScreenPosition) const;
	/**
	 * A drop on the band (not on a place). On the figure: a worn item stays worn; one unworn piece of armour or
	 * clothing is worn where it goes (retail's drop on the figure: AutoWear); anything else is refused. Elsewhere on
	 * the band (between the places, or with the Slots shown): nothing, as on retail's doll.
	 */
	bool DropOnDollBand(UDragDropOperation* Operation, const FVector2D& ScreenPosition);
	bool DropOnDollFigure(UDragDropOperation* Operation);
	/** What a drop of Operation on the figure would do: wear it, refuse it, or nothing. */
	EAcUiItemSlotDrop DollFigureDropVerdict(const UDragDropOperation* Operation) const;
	/** #2914: show the figure or the armour places, as the Slots option says, and the option's box to match. */
	void ApplyDollMode();
	void HandleDollSlotsChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	// The figure (AcInventoryWidgetPortrait.cpp).
	/** The figure where retail's doll stands it, among the places (UAcPaperDollFigureWidget), and the Slots option. */
	void BuildDollFigure();
	/** Show a drag's verdict centred on the figure (None hides it). */
	void ShowPortraitVerdict(EAcUiItemSlotDrop Verdict);
	UWidget* BuildToolbar();
	UWidget* BuildGridColumn();
	UWidget* BuildSelectionBar();
	// The pack column (AcInventoryWidgetPacks.cpp).
	UWidget* BuildPackColumn();
	void RebuildPacks();
	void ApplyBurden();
	void ApplyPackSelection();
	// The confirmation and the footer (AcInventoryWidgetPrompt.cpp).
	void BeginTransfer(EAcInventoryTransferAction Action, bool bEditQuantity,
		int64 ExplicitTargetIid = 0);
	void AskTransfer(bool bForceProtected);
	void AskCompaction();
	void AskBulkMove();
	/** #4010: ask for the item's inscription, starting from the one it has. */
	void AskInscription(int64 Iid);
	/** P3-20e: store the selection in the open external container, one item at a time (it asks first). */
	void AskBulkStore();
	void ClearPrompt();
	bool IsPromptPending(EPrompt Kind) const;
	/**
	 * #2301: the words of a "how many" question about the stack Iid: its plural from the world-name query
	 * ("Take how many Pyreals?"), else Fallback, the name it was asked with.
	 */
	FText MakeStackQuestion(EStackQuestion Kind, int64 Iid, const FString& Fallback) const;
	/**
	 * #2301: reword the pending "how many" question once its stack's plural is known (NativeTick), after
	 * WatchAskedStackSource.
	 */
	void RefreshStackQuestion();
	/**
	 * #2320: follow the stack a pending Take Some question names: once it is gone (out of the open
	 * container or off the ground, or down to one, where a take must leave one) the question closes,
	 * answered no, so nothing is sent; a lower count lowers its maximum (and the value with it). Give
	 * and Drop how many already close on any change to the inventory (ApplyModel).
	 */
	void WatchAskedStackSource();
	/** #2301: the "how many" question was answered or replaced: forget its stack, and stop asking about it first. */
	void ForgetAskedStack();
	/** The footer line for a running or finished compaction or move, when there is one. */
	void ApplyOperationStatus();
	/** The interface sound for a finished transfer: a drop on success, an invalid drop on failure. */
	void PlayOperationCue(const FAcUiInventoryOperationResult& Result);

	void ApplyModel();
	void ApplyTheme();
	void RebuildItems();
	/** Put the grid's slots in the current number of columns (no widget is rebuilt). */
	void RelayoutGrid();
	/** How many slots of the current icon size fit across Width (layout units). */
	int32 ColumnsForWidth(float Width) const;
	/**
	 * Show an empty slot for each free slot in the shown pack after its items (#3485; a list shows one): only
	 * they are placed or parked (pooled: InventoryEmpty0, ...); no item is rebuilt.
	 */
	void UpdateEmptyCells();
	/**
	 * #2416: the cell a pooled grid child not shown now waits on, collapsed (it stays in the grid, so its Slate
	 * widgets are kept): one a shown element holds, so the parked child collapses none of the grid's rows or
	 * columns. The grid pitch's in a grid, else the first shown item's.
	 */
	FIntPoint GridParkCell() const;
	/** The room left for items in the grid's view: the open pack's, or every pack's as one (0: none). */
	int32 GridFreeRoom() const;
	/** The room left for items in a pack (the player: the main pack); 0 when full or when it can hold none (a focus). */
	int32 PackFreeRoom(int64 PackIid) const;
	/** Where an item coming into every pack as one goes: the main pack, then each side pack in order, with room. */
	int64 IncomingPack() const;
	// ADR 0017 P9b2: one line per equipped occupant of the item (multi-slot aware): its signed
	// deltas on every stat both carry. READ-ONLY -- never issues a request. Occupant order and
	// stat presence come entirely from the model, so the readout and comparison cannot diverge.
	void AppendComparison(const FAcUiInventoryItem& Item, const FAcUiInventoryDetail& SelfDetail,
		FAcUiRichTooltipContent& Out) const;
	/**
	 * BuildItemTooltip's body for Item: TradeLines (a Vendor row's, else empty) under its title, and
	 * bHoverAppraised (a Vendor row or a loot slot: no Inspect to point at, its hover asks for the
	 * appraisal) for its status line, which ends with ActionHint when it has one.
	 */
	FAcUiRichTooltipContent BuildTooltipFor(const FAcUiInventoryItem& Item, bool bFullDetail, const FText& PlaceWarning,
		const FAcUiRichTooltipContent& TradeLines, bool bHoverAppraised, const FText& ActionHint) const;
	void ApplyViewPreferences();
	/** The settings menu's labels that follow state: combine or stop combining, select or stop. */
	void ApplyMenuState();
	void SaveViewPreferences();
	void PruneBulkSelection();
	void RefreshSelectionPresentation();
	/** Review S1: the topmost open window that takes the double-clicked pack item Iid has it; false leaves it to Use. */
	bool SendDoubleClickToOpenWindow(int64 Iid);
	TArray<int64> GetBulkSelectionArray() const;
	/** The view the grid shows: one bag when the setting is on, else the physical bags. */
	EAcInventoryView ItemsView() const;
	void SetSelectionMode(bool bOn);
	void RequestSelectedDetails();

	UFUNCTION() void HandleDetailsClicked();
	void HandleUseClicked();
	void HandleEquipStowClicked();
	void HandleMoveClicked();
	void HandleSplitClicked();
	void HandleMergeClicked();
	void HandleFavoriteClicked();
	void HandleProtectedClicked();

	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> Domain;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> BoundModel;
	UPROPERTY(Transient) TObjectPtr<USizeBox> InventoryFrame;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome;
	UPROPERTY(Transient) TObjectPtr<UGridSlot> ItemsColumnSlot = nullptr;
	UPROPERTY(Transient) TObjectPtr<UGridSlot> PacksColumnSlot = nullptr;
	int32 OriginalViewPackColumn = INDEX_NONE;
	float OriginalViewPackGap = 0.0f;
	bool bOriginalViewLayoutResolved = false;
	TWeakPtr<const IAcOriginalViewUiAppearance> OriginalViewLayoutAppearance;
	TSharedPtr<const IAcOriginalViewUiAppearance> OriginalViewAppearance;
	/** The appearance a closed window takes when it opens (#6113). */
	TSharedPtr<const IAcOriginalViewUiAppearance> PendingOriginalViewAppearance;
	bool bOriginalViewAppearancePending = false;
	/** The frame the pending appearance was staged on: a closed window takes it on a later one. */
	uint64 PendingOriginalViewFrame = 0;
	TSharedPtr<IAcOriginalViewRetailWindow> RetailWindow;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryRetailSurface> RetailSurface = nullptr;
	FString OriginalViewPlayerName;
	/** The native frame's size while the retail window, which has its own, is shown. */
	FVector2D NativeFrameSize = FVector2D::ZeroVector;
	/** The retail UI host to show on, and the one retail's window stands on now (released when it hides). */
	UPROPERTY(Transient) TObjectPtr<UAcRetailUiDomain> RetailUiHost = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailUiDomain> RetailHostedOn = nullptr;
	/** The settings menu under the title row's settings button, showing SettingsMenuContent. */
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> SettingsMenu;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SettingsButton;
	UPROPERTY(Transient) TObjectPtr<UWidget> SettingsMenuContent;
	/** The item menu of every grid and doll slot (one for the window, InventoryItemMenu). */
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> ItemMenu;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ViewStyleButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> IconSizeStrip;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> OneBagCheck;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> CraftChanceCheck;
	/** The settings model the crafting-chance check follows (bound with the domain). */
	UPROPERTY(Transient) TObjectPtr<UAcSettingsModel> BoundSettings = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CompactButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SelectModeButton;
	/** Search, sort and filter: the grid's (the doll shows every place, whatever they say). */
	UPROPERTY(Transient) TObjectPtr<UWrapBox> Toolbar;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> SearchField;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> SortDropdown;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> FilterDropdown;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PackCaption;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ItemScroll;
	UPROPERTY(Transient) TObjectPtr<UUniformGridPanel> ItemGrid;
	/** A hidden cell in the grid's last column, which holds the grid at its full width. */
	UPROPERTY(Transient) TObjectPtr<USizeBox> GridPitch;
	/**
	 * The paper doll: its band (InventoryEquipment), the canvas its places sit on where retail's doll puts
	 * them, and a widget per place, named by it.
	 */
	UPROPERTY(Transient) TObjectPtr<UAcUiSection> DollSection = nullptr;
	UPROPERTY(Transient) TObjectPtr<UCanvasPanel> DollCanvas = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> DollWidgets;
	/** The owned item's drag the doll shows Legal places for (null: none), and those places. */
	UPROPERTY(Transient) TObjectPtr<UDragDropOperation> DollDragOperation;
	TArray<bool> DollLegal;
	/** The place a drag is over (INDEX_NONE: none), and what it shows there. */
	int32 DollHoverIndex = INDEX_NONE;
	EAcUiItemSlotDrop DollHoverFeedback = EAcUiItemSlotDrop::None;
	/** #1944, #2914: the doll's figure (InventoryDollFigure) and retail's Slots option (InventoryDollSlots). */
	UPROPERTY(Transient) TObjectPtr<UAcPaperDollFigureWidget> DollFigure = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> DollSlotsCheck = nullptr;
	/** Tooling's band state and Slots option for this session (unset: the player's). */
	TOptional<bool> ToolingEquipmentOpen;
	TOptional<bool> ToolingDollSlots;
	/** #9506: a gamepad steps through the armour places, which the figure hides, while it is in the equipment. */
	bool bGamepadInDoll = false;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> NoMatchState;
	UPROPERTY(Transient) TObjectPtr<UWidget> BurdenBlock;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BurdenLabel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BurdenPercent;
	/** The meter's three segments, bottom first: to 100%, to 200%, to 300%. */
	UPROPERTY(Transient) TArray<TObjectPtr<UBorder>> BurdenTracks;
	UPROPERTY(Transient) TArray<TObjectPtr<USizeBox>> BurdenFillSizes;
	UPROPERTY(Transient) TArray<TObjectPtr<UBorder>> BurdenFills;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PackScroll;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PackList;
	UPROPERTY(Transient) TObjectPtr<UWrapBox> SelectionBar;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SelectionCount;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SelectAllButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> MoveSelectedButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> StageSelectedButton;
	/** Shown while a container (not a hook) is open: the selection goes into it. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> StoreSelectedButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SelectDoneButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> Prompt;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryWorldDropTarget> WorldDropTarget;
	UPROPERTY(Transient) TObjectPtr<UDragDropOperation> ActiveWorldDrag;
	/** The item widgets the grid shows now (its pooled slots; the doll's are DollWidgets). */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> ItemWidgets;
	/** The grid's slots, named by slot (InventoryItem0, ...); never shrunk, so a name is made once. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcInventoryItemWidget>> GridItemPool;
	/** The grid's empty slots after its items (InventoryEmpty0, ...): pooled and never shrunk. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> EmptyCellPool;
	int32 ActiveEmptyCells = 0;
	/** The room the grid's scroll bar keeps beside it, shown or not (#2475: the columns never move when it shows). */
	float GridBarRoom = 0.0f;
	/**
	 * The pack column's slots (InventoryPack0 the main pack, then each side pack): kit item slots whose
	 * payload is the pack's iid. Pooled and never shrunk: a rebuild re-targets them, so a name is never
	 * constructed twice. PackItems holds what each shows (the main pack's is made up), so an icon that
	 * loads late is swapped in without a rebuild.
	 */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> PackSlots;
	TArray<FAcUiInventoryItem> PackItems;
	/** The unlocked pack slots with no pack in them: empty slots that take a container's pack. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> EmptyPackSlots;
	/** How many of the pooled pack slots and empty pack slots the column shows. */
	int32 ActivePackCount = 0;
	int32 ActiveEmptySlotCount = 0;
	// ADR 0017 P9a: everything that changes what the pack column and item/equipment
	// grids render. Composed from live state rather than a hand-bumped revision so a
	// new view control cannot silently forget to invalidate: adding a field here is
	// the only step. Selection and pending-operation presentation are deliberately
	// absent -- RefreshSelectionPresentation runs unconditionally.
	struct FContentKey
	{
		int64  Generation = -1;
		int64  BridgeEpoch = -1;
		int64  PlayerEpoch = -1;
		// Favorite/Protected/manual-slot edits broadcast without advancing Generation,
		// so this is what keeps those marks from freezing on screen.
		uint64 LocalRevision = 0;
		// Deliberately NOT keyed on icon loads (the domain's OnItemIconsChanged). A loaded icon is
		// applied by RefreshItemIcons(), which swaps the texture on the existing pack
		// and slot widgets; keying on it here would additionally force a full rebuild
		// on the next ApplyModel and undo that saving.
		int64  ContainerIid = 0;
		uint32 SearchHash = 0;
		int32  IconSize = 0;
		uint8  View = 0;
		uint8  Sort = 0;
		uint8  Filter = 0;
		bool   bComplete = false;
		bool   bList = false;
		// The doll's sigil places follow the player's unlocks, which may change on their own.
		int32  Aetheria = 0;
		int32  Heritage = 0;
		bool   bAetheriaKnown = false;
		bool operator==(const FContentKey& Other) const;
		bool operator!=(const FContentKey& Other) const { return !(*this == Other); }
	};
	FContentKey BuildContentKey() const;
	// Forces the next ApplyModel to rebuild regardless of the key. Needed for changes
	// the key cannot observe because they live outside the model and the view state --
	// today that is exactly a palette/text-scale refresh, which restyles every slot
	// while leaving the inventory itself untouched.
	void InvalidateContent() { bHasBuiltContent = false; }
	/** Record that the grid was rebuilt, from WHICHEVER path did it. Counting only the
	 *  ApplyModel gate under-reported real rebuilds, because sort, filter, search,
	 *  container selection and view switching all rebuild directly. Re-latching the key
	 *  here also stops the next ApplyModel rebuilding the same content a second time. */
	void MarkContentRebuilt();
	/** Close the window's menus (the item menu and the settings menu): it closed or went away. */
	void CloseMenus();
	FContentKey LastContentKey;
	bool bHasBuiltContent = false;
	/** A content rebuild asked for inside a drop on the grid or a pack waits for the next tick. */
	FAcUiDeferredRebuild ContentRebuild;
	uint64 ContentRebuildCount = 0;
	uint64 ContentApplyCount = 0;
	int64 SelectedContainerIid = 0;
	int64 SelectedItemIid = 0;
	/** The client's selected object when retail's window last drew; the window's pick follows it when it changes. */
	int64 RetailClientSelectionIid = 0;
	int64 SelectionAnchorIid = 0;
	/** The compaction and bulk-move states the footer last saw (EAcInventory*State), so an outcome shows once. */
	uint8 LastCompactionState = 0;
	uint8 LastBulkMoveState = 0;
	/** The footer shows how a combine or a move ended badly: ClearRefusal leaves that line (#9801). */
	bool bBatchFailureShown = false;
	TSet<int64> BulkSelectedIids;
	EAcInventoryView CurrentView = EAcInventoryView::PhysicalBags;
	EAcInventorySort CurrentSort = EAcInventorySort::Physical;
	EAcInventoryFilter CurrentFilter = EAcInventoryFilter::All;
	/** The grid's icon size (AcInventoryWidgetParts::IconSteps; Medium, 48, by default). */
	int32 CurrentIconSize = 48;
	/** Tooling's icon size for this session (0: the player's own). */
	int32 ToolingIconSize = 0;
	/** The grid's column count, from its width (NativeSettleMeasure); 7 (Medium at the default width) until it is laid out. */
	int32 GridColumns = 7;
	/** The column count the grid's slots were last placed in. */
	int32 LastGridColumns = 7;
	/** #8710: measured non-grid vertical chrome (title bar, doll, toolbar, caption, footer) from the last settle pass. */
	float LastMeasuredOverhead = 0.0f;
	/** #8710: temporary minimum height while stepping out of a 0px squished viewport until LastMeasuredOverhead is measured. */
	float UnmeasuredMinFloor = 0.0f;
	FString SearchText;
	FAcUiInventoryTransferRequest PendingTransferRequest;
	/** #2301: the stack the pending "how many" question names (Kind None: no such question). */
	FAskedStack AskedStack;
	bool bSelectionMode = false;
	bool bListStyle = false;
	bool bLoggedInvalidLayout = false;
	bool bInventoryOpen = false;
};
