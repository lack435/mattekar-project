#pragma once

#include "CoreMinimal.h"
#include "AcTargetHud.h"
#include "Components/Button.h"
#include "AcActionBarSlotWidget.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiTabGroupWindow.h"
#include "AcActionBar.generated.h"

class UAcActionBarDomain;
class UAcActionBarSlotWidget;
class UCanvasPanel;
class UHorizontalBox;
class UAcAttackPowerMeter;
class UOverlay;
class UScrollBox;
class USlider;
class UTextBlock;
class UTexture2D;
class UVerticalBox;
class UMattekarCursorSubsystem;
class UAcSpellDragOperation;
class UAcUiTabStrip;
class UAcUiButton;
class UAcUiCheckBox;
struct FAcUiPayload;
class UAcUiContextMenu;
class UAcSpellBarWindows;
class UBorder;
struct FAcUiPayload;
class USizeBox;

/**
 * Generic mutually exclusive action-bar container with spell and melee/missile children. #2528 S2: the spell pane is a
 * grid the player resizes in Edit HUD (AcActionBarGrid.cpp). #2590 (AcActionBarSplit.cpp): in Split mode it is a tab
 * group window of the split spell bar (UAcSpellBarWindows): the spell bar itself, or a window `ActionBar.<n>` showing
 * only spells (magic stance only); its strip shows its own tabs and it shows one of them, not retail's open tab.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcActionBarWidget : public UAcHudPanel, public IAcUiTabGroupWindow
{
	GENERATED_BODY()

public:
	UAcActionBarWidget(const FObjectInitializer& ObjectInitializer);
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	void SetActionBarDomain(UAcActionBarDomain* InDomain);
	void SetActionBarVisible(bool bVisible);
	void SelectSlot(int32 SlotIndex);
	void CastSlot(int32 SlotIndex);
	void RefreshSpellIcons();
	/** The keys that cast slots 0, 1, ... (empty: unbound), each in its slot's corner; a slot past the list has none. */
	void SetHotkeyLabels(const TArray<FText>& Labels);
	/**
	 * #2590 PR6: the slot keys' labels (`spell_bar.<tab>.<slot>`, at Tab * 12 + Slot; empty: unbound). A slot shows its
	 * cell's slot key on the tab it shows; the spell bar shows the action bar key (SetHotkeyLabels) first where one is
	 * bound, as that casts the same cell.
	 */
	void SetSlotKeyLabels(const TArray<FText>& Labels);
	/** #2590 PR6: the keys bound to spell.select_previous and spell.select_next, named in the spell arrows' tooltips. */
	void SetSpellStepKeyLabels(const FText& PreviousKey, const FText& NextKey);
	/**
	 * #2590 PR6: the cast-selected key on this window: cast the selected spell of the tab it shows (through the split
	 * dispatch in the split view). False when there is none or nothing was sent.
	 */
	bool CastSelectedSpell();
	/**
	 * #3209: the endowment, a wielded caster's built-in spell, in a fixed slot at the bar's left (SpellEndowmentSlot):
	 * the spell bar's in Single mode, in Split mode the window holding tab 1's. Retail keeps one selection per tab, so
	 * it shows selected on the tab shown where that tab's selection is the endowment. False when it shows nowhere here.
	 */
	bool IsEndowmentShown() const;
	/** Select it on the tab shown, as retail's click on its icon does (the split dispatch opens that tab first). */
	bool SelectEndowment();
	/** Cast it, as retail's Cast does: the caster's Use, a targeted spell at the selected object, the caster kept on. */
	bool CastEndowment();
	UAcActionBarSlotWidget* GetEndowmentSlot() const { return EndowmentSlot; }
	/** #2588 (AcActionBarGrid.cpp): the spell arrows' step in the grid's reading order, across each row, then the next. */
	void StepSpellSelection(bool bNext);
	/** #3698: select the first (the endowment, when shown) or the last spell in that reading order. */
	void SelectEndSpell(bool bLast);
	/** #9506: the spells of Bar's tab Tab in the order a grid of this bar's shape is read, as the arrows step. */
	TArray<int64> ReadSpells(const FAcUiActionBarState& Bar, int32 Tab) const;
	/** #9506: scroll the bar so that the shown tab's selected spell is in view. */
	void ScrollSelectionIntoView();
	//~ #9506: the open tab's places while a gamepad puts spells on it (AcActionBarGamepad.cpp)
	/** The indices a drop can go before, the one after the last with them, in the order the bar is read. */
	TArray<int32> ReadPlaces() const;
	/** Where the spell at Place is, or would go, in absolute pixels; unset while it is out of view. */
	TOptional<FBox2D> FindPlaceRect(int32 Place) const;
	/** Scroll to Place, and show what letting go of Drag there would do; null shows nothing. */
	void ShowPlace(const UAcSpellDragOperation* Drag, int32 Place);
	UAcActionBarDomain* GetActionBarDomain() const { return ActionBarDomain; }
	/** The open tab, from the bar the widget shows (INDEX_NONE without one). */
	int32 GetShownActiveTab() const;
	/** #2227: the spell tab numbers (SpellTabs; tooling reaches tab n as SpellTabs/Tab<n-1>), once built. */
	UAcUiTabStrip* GetSpellTabStrip() const { return SpellTabs; }
	/**
	 * #2412, #2536 (review 28): the previous and next spell arrows (ActionBarPreviousSpell, ActionBarNextSpell), kit
	 * Compact buttons at a classic row's ends or in the header, that select the spell before or after the selected one
	 * on the open tab in the grid's reading order (#2588: across each row, then the next row's first; wrapping, as
	 * retail's spell-selection step does) and scroll it into view. The element option
	 * `arrows` hides them.
	 */
	UAcUiButton* GetPreviousSpellButton() const { return PreviousSpellButton; }
	UAcUiButton* GetNextSpellButton() const { return NextSpellButton; }
	/**
	 * #2528 S2: the compact tab stepper's arrows ("< n >": ActionBarPreviousTab, ActionBarNextTab), shown only on a bar
	 * narrower than the tab strip; they step the open tab through the spell-tab keys' own path (StepSpellTab).
	 */
	UAcUiButton* GetPreviousTabButton() const { return PreviousTabButton; }
	UAcUiButton* GetNextTabButton() const { return NextTabButton; }
	/** The keys bound to spell_tab.previous and spell_tab.next (empty: unbound), named in the stepper's tooltips. */
	void SetTabStepKeyLabels(const FText& PreviousKey, const FText& NextKey);
	/**
	 * #10473: whether the character knows a spell to put here (asked each frame), and the player's spellbook key (empty:
	 * none). While they do and no tab holds a spell, the spell bar says where its spells come from. Way: how that key,
	 * or a gamepad's button, goes there (#10638).
	 */
	enum class ESpellbookWay : uint8 { Key, PadButton, PadWheel };
	void SetSpellTip(bool bKnowsSpells, const FText& SpellbookKey, ESpellbookWay Way = ESpellbookWay::Key);
	/** #2536: whether the spell arrows show (the element option `arrows`). */
	bool AreSpellArrowsShown() const;
	/**
	 * #2655 (review 31: "an option to hide spell tabs outside of edit mode"): whether the tab strip (or the compact
	 * "< n >" stepper) shows now: the element option `tabs` is `always` (the default), or Edit HUD is on. Hidden, the
	 * header's room collapses; the spell arrows keep their own option and the tab keys still switch tabs.
	 */
	bool AreSpellTabsShown() const;
	/** #2655: the header (the strip, the stepper or the header's arrows) takes room in the layout shown now. */
	bool IsSpellHeaderShown() const;

	//~ #2590: the split spell bar (AcActionBarSplit.cpp)
	/** Make this a split window `ActionBar.<n>` (PanelId) whose main tab is MainTabId ("1"-"8"); before it is presented. */
	void ConfigureSpellBarWindow(FName PanelId, const FString& MainTabId);
	bool IsSpellBarWindow() const { return bSpellBarWindow; }
	/** Show the split arrangement again: this window's tabs and shown tab changed, or Split mode came or went. */
	void RefreshSplitView();
	/** The retail tabs this window's strip shows, in strip order (all eight in Single mode). */
	const TArray<int32>& GetStripTabs() const { return StripTabs; }
	/** The tab menu (SpellBarTabMenu: Move to new window, Return to spell bar) for retail tab Tab, at ScreenPosition. */
	void OpenSpellTabMenu(int32 Tab, const FVector2D& ScreenPosition);
	UAcUiContextMenu* GetSpellTabMenu() const { return SpellTabMenu; }
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

	//~ IAcUiTabGroupWindow (#2590)
	bool IsPrimaryWindow() const override { return !bSpellBarWindow; }
	/** The spell bar's first tab drags alone (the bar is placed in Edit HUD); a split window's moves it. */
	bool IsMovedByMainTab() const override { return bSpellBarWindow; }
	FString GetWindowKey() const override { return bSpellBarWindow ? WindowMainTabId : FString(); }
	const TArray<FString>& GetStripTabIds() const override { return StripTabIds; }
	bool GetTabScreenOrigin(const FString& TabId, FVector2D& OutOrigin) const override;
	int32 FindTabInsertIndex(const FVector2D& ScreenPosition) const override;
	int32 UpdateTabInsertMarker(const FVector2D& ScreenPosition) override;
	void ClearTabInsertMarker() override;
	void BeginTabDragFeedback(const FString& TabId) override;
	void EndTabDragFeedback() override;

	/**
	 * What a spell dropped at InsertIndex of the open tab (0..its count; the count appends) would do now
	 * (AcActionBarSpellDropVerdict over the bar this widget shows and its domain's state).
	 */
	EAcUiItemSlotDrop GetSpellDropVerdict(const UAcSpellDragOperation& Drag, int32 InsertIndex) const;
	/** Show that verdict's insertion marker before slot InsertIndex (or after the last); null Drag hides it. */
	void PreviewSpellDrop(const UAcSpellDragOperation* Drag, int32 InsertIndex);
	/** A release of Drag at InsertIndex, as a drop on the bar does: the verdict it acted on (Accept: sent). */
	EAcUiItemSlotDrop DeliverSpellDrop(UAcSpellDragOperation& Drag, int32 InsertIndex);
	/**
	 * #2196: what Drag released on tab number Tab (0..7) would do now (AcActionBarSpellTabDropVerdict over
	 * the bar this widget shows and its domain's state).
	 */
	EAcUiItemSlotDrop GetSpellTabDropVerdict(const UAcSpellDragOperation& Drag, int32 Tab) const;
	/** Ring tab number Tab with that verdict; a null Drag or INDEX_NONE clears it. */
	void PreviewSpellTabDrop(const UAcSpellDragOperation* Drag, int32 Tab);
	/**
	 * A release of Drag on tab number Tab: the verdict it acted on (Accept: the append was sent). The open
	 * tab stays open, as retail's; a spell dragged off the open tab moves (the domain takes it off once the
	 * append lands). A refusal made here posts its line.
	 */
	EAcUiItemSlotDrop DeliverSpellTabDrop(UAcSpellDragOperation& Drag, int32 Tab);
	/**
	 * Take SpellId off the tab this bar shows (a spell dragged off it): the domain's REMOVE on the open tab, or in the
	 * split view the dispatch's on this window's tab. False when nothing was sent or queued.
	 */
	bool RequestRemoveSpell(int64 SpellId);
	/** The tab number under ScreenPosition (absolute), or INDEX_NONE. */
	int32 GetSpellTabAt(const FVector2D& ScreenPosition) const;
	/**
	 * Which insertion point a pointer at ScreenPosition is over: the cell under it in the scrolled grid, before or after
	 * its spell by the half along the fill (#2528 S2: AcUiSlotGrid::FindInsertIndex).
	 */
	int32 GetSpellInsertIndexAt(const FVector2D& ScreenPosition) const;
	//~ #2590 PR5: gaps between spells (AcActionBarCells.cpp). In the split view the tab shows its cells (spells and the
	//~ gaps the player left); a drop lands by cell: into a gap or a well past the last spell, or before a spell's cell.
	/** The cells the split view shows for its tab (a spell id, or 0 for a gap); empty and false: the dense bar. */
	const TArray<int32>& GetShownCells() const { return ShownCells; }
	/** The canvas the slots and the empty wells sit on, which repaints them (UAcUiItemSlot::SetRepaintThrough). */
	UWidget* GetSpellCells() const;
	bool AreCellsShown() const { return bShownCellsValid; }
	/** The cell slot Index sits in (Index itself on the dense bar). */
	int32 GetSlotCell(int32 Index) const { return SlotCells.IsValidIndex(Index) ? SlotCells[Index] : Index; }
	/** The drop a pointer at ScreenPosition makes in the split view: into cell OutCell (bOutIntoGap) or before it. */
	bool GetSpellCellDropAt(const FVector2D& ScreenPosition, int32& OutCell, bool& bOutIntoGap) const;
	/** What dropping Drag into cell Cell (bIntoGap) or before it would do now. */
	EAcUiItemSlotDrop GetSpellCellDropVerdict(const UAcSpellDragOperation& Drag, int32 Cell, bool bIntoGap) const;
	/** Show that verdict: the insertion marker at the cell's edge, or a ring on the gap's well; null Drag clears both. */
	void PreviewSpellCellDrop(const UAcSpellDragOperation* Drag, int32 Cell, bool bIntoGap);
	/**
	 * A release of Drag at that cell: one that keeps the server's order (a slide into a gap) changes the cells alone; one
	 * that changes it sends a PLACE_IN_TAB (out of its source tab for another window's spell) and its cells wait for the
	 * answer. The verdict it acted on; a refusal made here posts its line.
	 */
	EAcUiItemSlotDrop DeliverSpellCellDrop(UAcSpellDragOperation& Drag, int32 Cell, bool bIntoGap);
	/** The gap whose well shows a drop's verdict now (INDEX_NONE: none). */
	int32 GetShownGapCell() const { return ShownGapCell; }
	/** A slot key (action_bar.<n>, KeyIndex n - 1) casts the spell in that cell; a gap casts nothing. */
	void CastKeySlot(int32 KeyIndex);
	/** The slot CastKeySlot casts for KeyIndex, INDEX_NONE for a gap; past the last spell there is no slot widget. */
	int32 FindKeySlot(int32 KeyIndex) const;

	/** The insertion marker shown now (INDEX_NONE for none; a cell edge in the split view), and its verdict. */
	int32 GetShownInsertIndex() const { return ShownInsertIndex; }
	EAcUiItemSlotDrop GetShownInsertVerdict() const { return ShownInsertVerdict; }
	/** The spell tab the bar shows, 0 the first; INDEX_NONE for none. */
	int32 GetShownSpellTab() const { return ShownSpellTab; }
	UAcActionBarSlotWidget* GetSpellSlot(int32 Index) const
	{
		return SlotWidgets.IsValidIndex(Index) ? SlotWidgets[Index].Get() : nullptr;
	}

	/**
	 * #2528 S2: the spell bar's columns x rows of whole 54-unit slots, from its slot area's size (the profile's
	 * `size`; 12x1 by default, as large as the screen holds).
	 */
	FIntPoint GetGridShape() const;
	/**
	 * #2528 S2: the element option `scroll`: vertical scrolls up and down (filled across each row), else the bar
	 * scrolls sideways (filled down each column; one row is the bar as it always was). A tooling preview wins.
	 */
	bool IsVerticalScroll() const;
	/** The tab strip is a compact "< n >" stepper now: the bar is narrower than the strip and its arrows. */
	bool IsCompactTabStepper() const { return AppliedLayout.bCompact; }
	/** Tooling (ac.ActionBar.Preview shape): the bar at Shape (snapped) and that scroll for this session, never recorded. */
	void PreviewGridForTooling(const FIntPoint& Shape, bool bVertical);
	/** Put back the size and scroll the bar had before the first PreviewGridForTooling (nothing without one). */
	void ClearGridPreview();
	/** #8553 tooling (ac.ActionBar.Preview combat): a combat pose drawn over the live snapshot, never sent. */
	struct FCombatMeterPreview
	{
		FAcUiCombatBarState Combat;
		/** Draw the band whatever the character's skill (the gallery's synthetic character has none). */
		bool bBand = false;
		/** Hold the release flash, and the reckless-hit flash, at full strength. */
		bool bReleaseFlash = false;
		bool bRecklessFlash = false;
	};
	void PreviewCombatMeterForTooling(const FCombatMeterPreview& Preview);
	void ClearCombatMeterPreview();

protected:
	virtual bool PaintsFromCache() const override { return true; }
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual FVector2D SnapResizeSize(const FVector2D& Desired, const FVector2D& Maximum) const override;
	virtual EAcHudResizeCorner GetResizeCorner() const override { return EAcHudResizeCorner::TopRight; }
	virtual bool KeepsScaleWithResize() const override { return true; }
	virtual bool IsResizeOffered() const override;
	virtual bool ReshapeForResize() override;
	virtual bool NativeSettleMeasure() override;
	virtual void GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const override;
	virtual void OnElementOptionsChanged() override;
	virtual bool NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	virtual void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	/** #2590: a right press on the compact stepper's number opens the shown tab's menu. */
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual bool GetFollowGrabOrigin(FVector2D& OutOrigin) const override;

private:
	friend class FAcActionBarSpellTabsTest;
	friend class FAcActionBarEmptyTabTest;
	friend class FAcActionBarCombatOptionsTest;
	friend class FAcActionBarScrollTest;
	friend class FAcActionBarMeleeUnderJumpMeterTest;
	friend class FAcActionBarTabSwitchHeightTest;
	friend class FAcActionBarSlotPitchTest;
	friend class FAcActionBarSpellTabDropTest;
	friend class FAcUiPointerNestedSlotWidgetTest;
	friend class FAcWheelHudPanelTest;
	friend class FAcActionBarTabArrowsTest;
	friend class FAcActionBarSpellArrowsTest;
	friend class FAcActionBarGridResizeTest;
	friend class FAcActionBarGridRoomTest;
	friend class FAcActionBarGripClearTest;
	friend class FAcActionBarVerticalScrollTest;
	friend class FAcSpellBarSplitWindowsTest;
	friend class FAcSpellBarDispatchTest;
	friend class FAcSpellBarTabDragTest;
	friend class FAcSpellBarShowTabsTest;
	friend class FAcSpellBarEditHudCursorTest;
	friend class FAcSpellBarGapsTest;
	friend class FAcSpellBarSlotKeysTest;
	friend class FAcSpellBarEndowmentTest;
	friend class FAcSpellBarEndowmentStepTest;
	friend class FAcSpellBarEndowmentSplitTest;

	/** #2528 S2: how the spell pane is laid out for the bar's shape and scroll. */
	struct FSpellBarLayout
	{
		FIntPoint Shape = FIntPoint::ZeroValue;
		bool bVertical = false;
		/** One sideways row as wide as the tab strip: the arrows at the row's ends, the strip over it (as ever). */
		bool bClassic = false;
		/** Narrower than the strip and its arrows: the header is a "< n >" stepper. */
		bool bCompact = false;
		/** #2536: the spell arrows show (the element option `arrows`). */
		bool bSpellArrows = true;
		/** #2655: the tab strip or stepper shows (AreSpellTabsShown). */
		bool bTabs = true;
		/** #3209: the endowment's slot shows at the row's left (IsEndowmentShown). */
		bool bEndowment = false;
		bool operator==(const FSpellBarLayout& Other) const
		{
			return Shape == Other.Shape && bVertical == Other.bVertical && bClassic == Other.bClassic &&
				bCompact == Other.bCompact && bSpellArrows == Other.bSpellArrows && bTabs == Other.bTabs &&
				bEndowment == Other.bEndowment;
		}
	};

	/** The bar shown: the domain's (the UI model's), else the bound model's; null without either. */
	const FAcUiActionBarState* GetShownBar() const;

	UFUNCTION() void HandleActionBarChanged(const FAcUiActionBarState& ActionBar);
	/** A click on a tab number: ask the domain for that tab, and keep showing the open one until the bar says. */
	UFUNCTION() void HandleSpellTabSelected(int32 TabIndex);
	/** The compact stepper's click steps the open tab, as Insert and Page Up do (the domain's StepSpellTab). */
	UFUNCTION() void HandlePreviousTabClicked();
	UFUNCTION() void HandleNextTabClicked();
	/** #2536: a spell arrow's click selects the spell before or after the selected one and scrolls it into view. */
	UFUNCTION() void HandlePreviousSpellClicked();
	UFUNCTION() void HandleNextSpellClicked();
	/** Scroll the grid so the spell at Index is in view (nothing when it is). */
	void ScrollSpellIntoView(int32 Index);
	/** The arrows' accessible labels (their tooltips): the action, then its bound key when there is one. */
	void ApplyTabStepLabels();
	void ApplyActionBar(const FAcUiActionBarState& NewActionBar);
	/** #10473 (AcActionBarSpellTip.cpp): the tip over the cells, built once; shown or not; fitted to the cells shown. */
	void BuildSpellTip(class UOverlay& Body);
	void RefreshSpellTip();
	void FitSpellTip();
	/** ApplyActionBar's body: View's ActiveTab is the tab this window shows (retail's open tab in Single mode). */
	void ApplyActionBarView(const FAcUiActionBarState& View);

	//~ #2590: the split spell bar (AcActionBarSplit.cpp)
	UAcSpellBarWindows* GetSpellBarWindows() const;
	/** This window shows the split arrangement: a split window, or the spell bar in Split mode. */
	bool IsSplitView() const;
	/** The tab this window shows from Bar: its own in the split view, else retail's open tab. */
	int32 ResolveShownTab(const FAcUiActionBarState& Bar) const;
	/** The strip shows these tabs (relabelled when they change), draggable and with a menu in the split view. */
	void SyncStripTabs();
	/** A strip index's retail tab, and back (identity in Single mode); INDEX_NONE outside. */
	int32 TabOfStripIndex(int32 StripIndex) const;
	int32 StripIndexOfTab(int32 Tab) const;
	/** The split view's requests (UAcSpellBarWindows' dispatch) for the tab this window shows. */
	bool CastSplitSlot(int32 SlotIndex);
	bool SelectSplitSlot(int32 SlotIndex);
	/** PR5: the cells the split view shows for SplitView's tab (AcActionBarCells.cpp). */
	void SyncShownCells();
	/** The cells a drop at Cell (bIntoGap) makes, the request's position, and whether the order changes; its verdict. */
	EAcUiItemSlotDrop ResolveCellDrop(const UAcSpellDragOperation& Drag, int32 Cell, bool bIntoGap, TArray<int32>& OutCells,
		int32& OutPosition, bool& bOutOrderChanged) const;
	/** The cells each slot sits in, and the hotkey label its cell's key shows. */
	void ApplySlotCells(const FAcUiActionBarTab& Tab);
	/** PR6: the key label of cell Cell on the tab the slots show (SlotLabelTab), empty for none. */
	FText GetCellKeyLabel(int32 Cell) const;
	/** PR6: in the split view, this window is the one last used (the spell-selection keys act on it). */
	void NoteSplitWindowUsed();
	/** The number of cells the grid's spells and gaps take (the spell count on the dense bar). */
	int32 GetFilledCellCount() const;
	EAcUiItemSlotDrop DeliverSplitSpellTabDrop(UAcSpellDragOperation& Drag, int32 Tab, EAcUiItemSlotDrop Verdict);
	void HandleStripTabDragStarted(int32 StripIndex, const FVector2D& ScreenPosition);
	void HandleStripTabDragMoved(int32 StripIndex, const FVector2D& ScreenPosition);
	void HandleStripTabDragReleased(int32 StripIndex, const FVector2D& ScreenPosition, int32 InsertIndex);
	void HandleStripTabDragCancelled(int32 StripIndex);
	void HandleStripTabContext(int32 StripIndex, const FVector2D& ScreenPosition);
	void HandleSpellTabMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	/** #2655: the tabs may be rearranged (dragged, or moved by the tab menu) now: the split view, in Edit HUD. */
	bool IsTabRearrangeUnlocked() const;
	/** #2655: the strip's tabs drag only while IsTabRearrangeUnlocked; a drag running when it ends is cancelled. */
	void SyncTabDragUnlock();
	void RebuildSpellSlots(const FAcUiActionBarState& ActionBar);
	/** #3209: the endowment's slot for View's shown tab (shown or collapsed); the grid is laid out again when that changes. */
	void ApplyEndowment(const FAcUiActionBarState& View);
	/**
	 * #3209: a spell arrow's step with the endowment in it, as retail's: it comes before the first spell in reading
	 * order (Order, the tab's spell slots or cells). Current is the selected slot or cell (INDEX_NONE for none);
	 * the endowment's place is UAcActionBarSlotWidget::EndowmentSlotIndex. Returns the slot or cell to select, or that.
	 */
	static int32 StepWithEndowment(TConstArrayView<int32> Order, int32 Current, bool bEndowmentSelected, bool bNext);
	/** StepSpellSelection while the endowment shows here: the step with it, then its selection or the spell's. */
	void StepSpellSelectionWithEndowment(const FIntPoint& Shape, bool bVertical, bool bNext, bool bRightToLeft);
	/** A spell drag near either end of a bar that scrolls (along its scroll axis) scrolls it a step that way. */
	void ScrollSpellBarForDrag(const FVector2D& ScreenPosition);
	/** #2528 S2 (AcActionBarGrid.cpp): the layout the bar's shape, scroll and tab strip call for now. */
	FSpellBarLayout ComputeGridLayout() const;
	/** Lay the spell pane out for ComputeGridLayout; true when that changed anything. */
	bool ApplyGridShape();
	/** Put the tab arrows at the row's ends (classic) or in the header, and the strip or the stepper there. */
	void ArrangeTabControls(const FSpellBarLayout& Layout);
	/** Place the slots, the empty wells after them and the insertion marker in the grid's cells. */
	void LayoutCells();
	/** The insertion marker at ShownInsertIndex's cell edge in ShownInsertVerdict (hidden for none). */
	void PlaceInsertMarker();
	/** Measure the tab strip's width as it lays out (TabStripWidth; 0 before it is built). */
	void MeasureTabStrip();
	void SetAttackHeld(int32 Height, bool bHeld);
	UFUNCTION() void HandlePowerChanged(float Power);
	UFUNCTION() void HandleHighPressed();
	UFUNCTION() void HandleHighReleased();
	UFUNCTION() void HandleMediumPressed();
	UFUNCTION() void HandleMediumReleased();
	UFUNCTION() void HandleLowPressed();
	UFUNCTION() void HandleLowReleased();
	/**
	 * #7443 (AcActionBarCombatOptions.cpp): retail's combat ticks (Repeat Attacks, Auto Target, Keep in View) at the
	 * combat header's right. Each shows its player option and a click changes it through the options screen's writer;
	 * the asked value shows until the option reports it (or a few seconds pass). Repeat Attacks pulses while a repeat
	 * runs.
	 */
	void BuildCombatOptions(UHorizontalBox& Header);
	void RefreshCombatOptions(double NowSeconds);
	void HandleCombatOptionChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);

	/**
	 * #8553 (AcActionBarCombatMeter.cpp): the attack bar's painted meter under the power slider (the Recklessness band,
	 * the charge toward the asked-for notch, a release flash), and the line under it: "55% power" and the RECKLESS tag,
	 * dim outside the band, lit inside it, flashing when the server says a hit was reckless.
	 */
	void BuildCombatMeter(UOverlay& TrackOverlay);
	void BuildCombatReadout(UVerticalBox& PowerColumn);
	void ApplyCombatMeter(const FAcUiActionBarState& ActionBar);
	void RefreshCombatMeter(double NowSeconds);
	void BindCombatHits();
	void UnbindCombatHits();
	UFUNCTION() void HandleCombatHitForMeter(const FAcUiCombatHit& Hit);

	/** The frame: as wide as the spell pane, or the combat pane's 720 in melee and missile stance (#2528 S2). */
	UPROPERTY(Transient) TObjectPtr<USizeBox> ActionBarFrame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> SpellPane;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UHorizontalBox> TabIndicators;
	/** #2528 S2: the grid's cells, placed by pitch (LayoutCells), in a box sized to the cells laid out. */
	UPROPERTY(Transient) TObjectPtr<UCanvasPanel> SpellSlots = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> SpellGridBox = nullptr;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UScrollBox> SpellScroll;
	/** The tab strip's row (SpellHeader), and the view (SpellRow: the arrows and the scroll box in SpellRowBox). */
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> SpellHeader = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> SpellRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> SpellRowBox = nullptr;
	/** #2528 S2: the resizable root, the slot area (columns x rows of slots), a spacer the size of the cells shown. */
	UPROPERTY(Transient) TObjectPtr<USizeBox> SpellSlotArea = nullptr;
	/** #10473: an empty spell bar's tip (HitTestInvisible: a drop lands on the cells under it), and what decides it. */
	UPROPERTY(Transient) TObjectPtr<USizeBox> SpellTipBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SpellTipText = nullptr;
	FText SpellTipKey;
	ESpellbookWay SpellTipWay = ESpellbookWay::Key;
	bool bSpellTipKnowsSpells = false;
	bool bNoTabHasSpells = false;
	/**
	 * The spell arrows and their boxes (they move between the row, the header and, on a compact bar, the line under it:
	 * SpellArrowRow); the compact stepper's arrows' boxes and its number.
	 */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PreviousSpellButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NextSpellButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PreviousSpellBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> NextSpellBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> SpellArrowRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PreviousTabBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> NextTabBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> TabNumberBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TabNumberText = nullptr;
	/** A skin's caption over the spell bar; the native tree builds none and never writes it (P4-4). */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> StatusText;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CombatPane;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CombatModeText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SpeedLabel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PowerRightLabel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HeightLabel = nullptr;
	UPROPERTY(Transient) TObjectPtr<USlider> PowerSlider;
	UPROPERTY(Transient) TObjectPtr<UAcAttackPowerMeter> PowerMeter = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PowerReadout = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> RecklessChip = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> RecklessChipText = nullptr;
	/** The combat snapshot the meter shows, its stance, and the starts of the release and reckless-hit flashes. */
	FAcUiCombatBarState MeterCombat;
	bool bMeterMelee = true;
	double MeterFlashStartSeconds = -1.0;
	double ChipFlashStartSeconds = -1.0;
	TOptional<FCombatMeterPreview> CombatMeterPreview;
	UPROPERTY(Transient) TObjectPtr<UButton> HighButton;
	UPROPERTY(Transient) TObjectPtr<UButton> MediumButton;
	UPROPERTY(Transient) TObjectPtr<UButton> LowButton;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HighButtonText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> MediumButtonText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LowButtonText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> HighButtonSkin = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> MediumButtonSkin = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> LowButtonSkin = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiCheckBox>> CombatOptionChecks;
	struct FCombatOptionPending
	{
		bool bPending = false;
		bool bRequested = false;
		double UntilSeconds = 0.0;
	};
	TArray<FCombatOptionPending> CombatOptionPending;
	/** The last combat bar showed a repeat running (the Repeat Attacks tick pulses). */
	bool bCombatRepeating = false;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> BoundModel;
	UPROPERTY(Transient) TObjectPtr<UAcActionBarDomain> ActionBarDomain;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcActionBarSlotWidget>> SlotWidgets;
	/** #3209: the endowment's slot (SpellEndowmentSlot) in its box at the row's left (SpellEndowmentBox). */
	UPROPERTY(Transient) TObjectPtr<USizeBox> EndowmentBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcActionBarSlotWidget> EndowmentSlot = nullptr;
	/** #2227: the eight tab numbers, kit segmented buttons inside TabIndicators; the open tab is selected. */
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> SpellTabs;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PreviousTabButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NextTabButton = nullptr;
	FText PreviousTabKeyLabel;
	FText NextTabKeyLabel;
	/** Where a drop inserts (ActionBarInsertMarker): a bar at a cell's leading edge, over the grid. */
	UPROPERTY(Transient) TObjectPtr<UBorder> InsertMarker = nullptr;
	/** #2248: the empty wells after the spells that fill the bar (SpellSlotEmpty<n>), pooled; PR5: in the gaps too. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> EmptyWells;
	/** The cell each shown well is in. */
	TArray<int32> WellCells;
	/** #2590 PR5: the split view's cells for its tab, valid or not (the dense bar), and each slot's cell. */
	TArray<int32> ShownCells;
	bool bShownCellsValid = false;
	TArray<int32> SlotCells;
	/** The gap a drop's verdict rings now. */
	int32 ShownGapCell = INDEX_NONE;
	/** How many of them the grid holds now (INDEX_NONE before the first layout). */
	int32 ShownWellCount = INDEX_NONE;
	/** The layout applied (ApplyGridShape), and how many cells the grid lays out along its scroll axis. */
	FSpellBarLayout AppliedLayout;
	int32 LaidOutLines = 0;
	double TabStripWidth = 0.0;
	/** Tooling: a scroll shown instead of the option's, and the slot area's size before the preview. */
	TOptional<bool> PreviewVertical;
	FVector2D PreviewRestoreSize = FVector2D::ZeroVector;
	bool bHasPreviewRestoreSize = false;
	TArray<FText> HotkeyLabels;
	/** PR6: the slot keys' labels (Tab * 12 + Slot), and the tab the slots show (their labels are its keys'). */
	TArray<FText> SlotKeyLabels;
	int32 SlotLabelTab = INDEX_NONE;
	FText PreviousSpellKeyLabel;
	FText NextSpellKeyLabel;
	int32 ShownInsertIndex = INDEX_NONE;
	/** The open tab the strip last showed from a snapshot (INDEX_NONE before one). */
	int32 ShownSpellTab = INDEX_NONE;
	EAcUiItemSlotDrop ShownInsertVerdict = EAcUiItemSlotDrop::None;
	bool bApplyingCombatState = false;
	bool bAttackHeld = false;
	int32 HeldAttackHeight = 2;
	/**
	 * #8836: tell the window manager how far the bar draws above its zone (ActionBarExtentAbove), so the jump meter
	 * stacks on its live top; bWithdraw (hidden, torn down, a split window) gives the room back.
	 */
	void SyncActionBarExtentAbove(bool bWithdraw = false);
	double LastActionBarExtentAbove = -1.0;

	//~ #2590: the split spell bar
	/** A split window (`ActionBar.<n>`): spells only, in magic stance only; its key is its main tab's id. */
	bool bSpellBarWindow = false;
	FString WindowMainTabId;
	/** The retail tabs the strip shows, and their ids ("1"-"8"), in strip order. */
	TArray<int32> StripTabs;
	TArray<FString> StripTabIds;
	/** The strip's drag and menu are bound (the split view). */
	bool bStripSplitBound = false;
	/** The bar as this window shows it in the split view (its ActiveTab is the shown tab); GetShownBar's then. */
	FAcUiActionBarState SplitView;
	bool bSplitViewShown = false;
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> SpellTabMenu = nullptr;
	/** The tab the menu is open for. */
	int32 MenuTab = INDEX_NONE;
};
