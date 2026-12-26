#pragma once

#include "AcTextStyle.h"
#include "Components/Widget.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"
#include "Styling/SlateBrush.h"
#include "Templates/Function.h"

#include "AcUiTabStrip.generated.h"

class SAcUiTabRow;
class SBorder;
class UAcUiKitButton;
class UButton;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnTabSelected, int32, TabIndex);
/** A tab's index and where the pointer was (absolute screen position). */
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiTabPointerEvent, int32, const FVector2D&);
/** A dragged tab's index, where it was released, and the gap on this strip it was released over (or INDEX_NONE). */
DECLARE_MULTICAST_DELEGATE_ThreeParams(FAcUiTabDropEvent, int32, const FVector2D&, int32);
/** A tab's index. */
DECLARE_MULTICAST_DELEGATE_OneParam(FAcUiTabIndexEvent, int32);

/**
 * ADR 0046 P2 kit: a window's tab strip. One tab per label. The tabs never take keyboard focus: a
 * click selects, and in-world the keyboard stays with the game. The one exception is a strip built
 * shell-focusable (SetShellFocusable, C++ only, the pre-world shell's and Settings'): its tabs take the
 * keyboard, draw the shell focus edge while focused, select on Enter or Space, and set their text at the
 * shell's size. A window never sets it (ADR 0046 section 6). A tab can be turned off (SetTabEnabled).
 *
 * Two styles (EAcUiTabStripStyle). Tabs (a frame's page tabs): labels in the display face (the Tab
 * text role), the selected one marked in horn (color.accent), its label and a 2 px rule under it;
 * a tab under the pointer lifts onto a raised plate (color.panelRaised). Segmented (P3, a filter
 * or a mode inside a page): joined segments on one track (button.tabFill with a button.edge
 * hairline), labels in the functional face, the selected segment on the selection plate
 * (color.selection) with a 2 px color.selectionEdge edge and a body-text label. A segmented strip
 * is one control and never wraps: it asks for its whole one-line width, so give it the room. Page
 * tabs short of room compress, then wrap whole tabs onto more lines.
 *
 * Its tabs are named Tab0, Tab1, ... inside the strip (IAcUiKitChrome): tooling reaches a strip's
 * tab as `<Strip>/Tab<n>` (MagicEffectFilter/Tab2); a plain Tab<n> is the window frame's own.
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively). A window frame
 * (UAcUiWindowFrame) owns one; the strip also works on its own.
 */
UCLASS(meta = (DisplayName = "Tab Strip (Mattekar)"))
class ACBRIDGE_API UAcUiTabStrip : public UWidget, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiTabStrip(const FObjectInitializer& ObjectInitializer);

	/**
	 * Replace the tabs. The selection is kept when it still names a tab, else it becomes 0. The
	 * tabs that stay keep their buttons (only the label changes); called from an OnTabSelected
	 * handler, the change lands once the click's broadcast has returned.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Tabs")
	void SetLabels(const TArray<FText>& InLabels);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Tabs")
	TArray<FText> GetLabels() const { return Labels; }

	/**
	 * Show Index as selected without firing OnTabSelected (the owner changed tab itself). A tab that is off
	 * (SetTabEnabled) is never shown selected: the call changes nothing.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Tabs")
	void SetSelectedIndex(int32 Index);

	/** INDEX_NONE while ClearSelection shows no tab selected. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Tabs")
	int32 GetSelectedIndex() const { return bSelectionCleared ? INDEX_NONE : SelectedIndex; }

	/**
	 * Show no tab selected, without firing OnTabSelected: the owner's value is none of the tabs it may show (a
	 * choice whose tab is off). The next SetSelectedIndex or SelectTab selects again. C++ only.
	 */
	void ClearSelection();

	/** Select Index as a click does: the selection moves and OnTabSelected fires. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Tabs")
	void SelectTab(int32 Index);

	/** A tab was clicked (or SelectTab ran), with the new selected index. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Tabs")
	FAcUiOnTabSelected OnTabSelected;

	/**
	 * A count beside a tab's label, in the functional face (a list's length: friends, members); a
	 * negative count shows none, the default. Safe from an OnTabSelected handler.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Tabs")
	void SetTabCount(int32 Index, int32 Count);

	/** A tab's count, or -1 while it shows none. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Tabs")
	int32 GetTabItemCount(int32 Index) const;

	/**
	 * Mark a tab as wanting the player's attention (an incoming request on it): a small mark in the
	 * notification red (the Negative tone) beside its label, until cleared. Safe from an
	 * OnTabSelected handler.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Tabs")
	void SetTabAlert(int32 Index, bool bAlert);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Tabs")
	bool IsTabAlerted(int32 Index) const;

	/**
	 * A right press on a tab, with where it was: the owner opens that tab's menu. Handled (the tab is
	 * neither selected nor pressed, and nothing captures the mouse) only while something listens.
	 * C++ only.
	 */
	FAcUiTabPointerEvent& OnTabContextRequested() { return TabContextRequested; }

	/**
	 * While the tabs are draggable (SetTabsDraggable), a tab's drag, C++ only. A tab pressed and moved
	 * the drag distance (SAcUiTabButton::DragDistance) starts one, with where it was pressed; every
	 * move after that reports where the pointer is; it ends with exactly one of Released (where, and
	 * the gap on this strip it was released over, or INDEX_NONE off the strip) or Cancelled (the mouse
	 * capture was taken away). The dragged tab is dimmed until then, and the strip clears the dim and
	 * its insert bar before it reports the end. A drag never selects.
	 */
	FAcUiTabPointerEvent& OnTabDragStarted() { return TabDragStarted; }
	FAcUiTabPointerEvent& OnTabDragMoved() { return TabDragMoved; }
	FAcUiTabDropEvent& OnTabDragReleased() { return TabDragReleased; }
	FAcUiTabIndexEvent& OnTabDragCancelled() { return TabDragCancelled; }

	/**
	 * Keep a little room above Classic's page tabs, for a strip under a title (a window frame's), so their tops do not
	 * run into it. Off by default: a strip at its panel's top edge stands its tabs there. C++ only.
	 */
	void SetClassicHeadroom(bool bInHeadroom) { bClassicHeadroom = bInHeadroom; }
	/**
	 * Fill Classic's open tab as its closed ones are, for a strip whose tabs stand clear of any window ground (Chat's,
	 * over the world): the open tab otherwise lets the ground behind it show. C++ only; set before the strip is built.
	 */
	void SetClassicFilledOpenTab(bool bInFilled) { bClassicFilledOpenTab = bInFilled; }
	/**
	 * How far a skin's tab line reaches past the strip's left and right ends (FMargin Left and Right), read each paint:
	 * a window frame's strip runs its line on under the frame's rail (#8689). C++ only.
	 */
	void SetBaselineOverhang(TAttribute<FMargin> InOverhang);

	/** Let a tab be dragged out of the strip (off by default: a drag is then a plain press). */
	void SetTabsDraggable(bool bInDraggable) { bTabsDraggable = bInDraggable; }
	bool AreTabsDraggable() const { return bTabsDraggable; }
	/** The tab a drag of this strip's holds (dimmed), or INDEX_NONE. */
	int32 GetDraggedTabIndex() const { return DraggedTabIndex; }
	/** Dim tab Index as a drag of it does (its owner holds a drag without a press: a tooling pose). */
	void BeginTabDragFeedback(int32 Index);
	/** Drop the dragged tab's dim and the insert bar (its owner ended the drag its own way). */
	void EndTabDragFeedback();

	/** ScreenPosition (absolute) is on the strip as last laid out. */
	bool IsPointOnStrip(const FVector2D& ScreenPosition) const;
	/**
	 * The gap a tab dropped at ScreenPosition (absolute) lands in: 0 before the first tab ... the tab
	 * count after the last (wrapped lines are read line by line), or INDEX_NONE off the strip.
	 */
	int32 FindInsertIndex(const FVector2D& ScreenPosition) const;
	/**
	 * Show the insert bar in the gap at ScreenPosition, in the selection's horn, and return that gap;
	 * off the strip the bar goes and it returns INDEX_NONE.
	 */
	int32 UpdateInsertMarker(const FVector2D& ScreenPosition);
	void ClearInsertMarker();
	/** The gap the insert bar shows, or INDEX_NONE while it shows none. */
	int32 GetInsertMarkerIndex() const;

	/** The tab under ScreenPosition (absolute) as last laid out, or INDEX_NONE. C++ only. */
	int32 FindTabAt(const FVector2D& ScreenPosition) const;
	/**
	 * What something dragged over tab Index would do there (#2196, a spell over a spell-bar tab number):
	 * Accept or Into rings the tab in the selection's horn (color.accent), Reject in the notification red
	 * (the Negative tone), drawn over its plate. One tab at a time: another tab's ring goes; None or an
	 * index off the strip clears it. The owner decides the verdict; the strip only shows it. C++ only.
	 */
	void SetTabDropVerdict(int32 Index, EAcUiItemSlotDrop Verdict);
	/** The tab a drop verdict shows on (INDEX_NONE for none), and that verdict. */
	int32 GetDropVerdictTab() const { return DropVerdictTab; }
	EAcUiItemSlotDrop GetTabDropVerdict() const { return DropVerdict; }

	/** Page tabs (a frame's) or a segmented choice (a filter inside a page). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Tabs")
	void SetStyle(EAcUiTabStripStyle InStyle);

	/** C++ windows: page tabs that stay on one line however little room they are given, for a strip with its room to itself. */
	void SetKeepsOneLine(bool bInKeepsOneLine);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Tabs")
	EAcUiTabStripStyle GetStyle() const { return Style; }

	/**
	 * Build the tabs keyboard-focusable, for the pre-world shell only (ADR 0046 section 6; a window
	 * never sets it): each tab takes the keyboard, shows the shell focus edge (2 px color.text) while
	 * focused, selects on Enter or Space as a click does, and sets its text at the shell's size. The
	 * strip adds no arrow keys; its owner moves the focus. Build time only: set it before the strip
	 * is built (a call after is refused with a warning). C++ only.
	 */
	void SetShellFocusable(bool bInShellFocusable);
	/**
	 * As SetShellFocusable, at a shell surface's density: Surface sets the tabs' text size (Settings' rows, ADR 0046
	 * section 6, at the Settings surface's). Build time only, as SetShellFocusable. C++ only.
	 */
	void SetShellFocusable(bool bInShellFocusable, AcTextStyle::EAcTextSurface Surface);
	bool IsShellFocusable() const { return bShellFocusable; }
	/** The text surface a shell-focusable strip's tabs are set on (Shell unless SetShellFocusable chose one). */
	AcTextStyle::EAcTextSurface GetShellSurface() const { return ShellSurface; }

	/**
	 * Turn tab Index on or off (all are on by default; a tab added later is on). An off tab draws the kit's
	 * disabled look (the disabled plate, a muted label), takes no click or keyboard (SelectTab refuses it, the
	 * keyboard skips it), and shows DisabledReason as its tooltip ("Not built yet."). SetSelectedIndex never shows
	 * it selected either: an owner whose value is an off tab calls ClearSelection to show none. Safe from an
	 * OnTabSelected handler. C++ only.
	 */
	void SetTabEnabled(int32 Index, bool bEnabled, const FText& DisabledReason = FText::GetEmpty());
	/**
	 * Take tab Index off the strip, or put it back (all show by default). A tab off the strip leaves no gap, keeps its
	 * index, and is no choice, as an off tab is (IsTabEnabled is false). The owner shows another page when it takes
	 * the selected one off. C++ only.
	 */
	void SetTabShown(int32 Index, bool bShown);
	bool IsTabShown(int32 Index) const;
	/** Whether tab Index takes a click (SetTabEnabled, SetTabShown); false for an index off the strip. */
	bool IsTabEnabled(int32 Index) const;
	/**
	 * Set an optional tooltip shown while tab Index is enabled (empty clears it). While the tab is disabled
	 * (SetTabEnabled), its disabled reason still takes precedence. Safe from an OnTabSelected handler. C++ only.
	 */
	void SetTabTooltip(int32 Index, const FText& Tooltip);

	int32 GetTabCount() const { return Labels.Num(); }
	/** The button of one tab, once the strip has built its widget; null otherwise. */
	UButton* GetTabButton(int32 Index) const;
	/** Each tab's button (tooling reaches them by name, "Tab0", "Tab1", ...; audio binds them). */
	void ForEachTabButton(TFunctionRef<void(UButton&)> Visitor) const;

	//~ IAcUiKitChrome: the tab buttons (Tab0, Tab1, ...).
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	friend class UAcUiKitButton;
	void HandleTabClicked(int32 Index);
	/** A tab's right press: true (handled) while something listens to OnTabContextRequested. */
	bool HandleTabRightPressed(int32 Index, const FVector2D& ScreenPosition);
	void HandleTabDragStarted(int32 Index, const FVector2D& ScreenPosition);
	void HandleTabDragMoved(int32 Index, const FVector2D& ScreenPosition);
	void HandleTabDragReleased(int32 Index, const FVector2D& ScreenPosition);
	void HandleTabDragCancelled(int32 Index);
	/** The dragged tab's dim (render opacity) while a drag holds it. */
	void ApplyDragDim();
	/**
	 * Match the tab buttons to Labels once the strip is built: relabel the tabs that stay, add
	 * or drop the rest, and put them in the live Slate row. Deferred while a click broadcasts.
	 */
	void SyncTabs();
	/** Paint the track and each tab from the theme, in the strip's style, for its selected state. */
	void ApplyTheme();
	/** Put the tab buttons in the live Slate row, spaced and padded for the strip's style. */
	void RebuildTabRow();

	UPROPERTY(EditAnywhere, Category = "Tabs", meta = (AllowPrivateAccess = "true"))
	TArray<FText> Labels;

	UPROPERTY(EditAnywhere, Category = "Tabs", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
	int32 SelectedIndex = 0;

	UPROPERTY(EditAnywhere, Category = "Tabs", meta = (AllowPrivateAccess = "true"))
	EAcUiTabStripStyle Style = EAcUiTabStripStyle::Tabs;

	/** The pre-world shell's tabs take the keyboard (SetShellFocusable); not a designer property. */
	UPROPERTY()
	bool bShellFocusable = false;
	bool bKeepsOneLine = false;
	/** ClearSelection: no tab shows selected until the next SetSelectedIndex or SelectTab. */
	bool bSelectionCleared = false;

	/** A shell-focusable strip's text surface (SetShellFocusable). */
	AcTextStyle::EAcTextSurface ShellSurface = AcTextStyle::EAcTextSurface::Shell;

	/** Each tab's count (-1: none) and alert, by index; they follow Labels. */
	UPROPERTY(Transient)
	TArray<int32> Counts;

	UPROPERTY(Transient)
	TArray<bool> Alerts;

	/** Each tab that is off (SetTabEnabled) and why, by index; they follow Labels. */
	UPROPERTY(Transient)
	TArray<bool> Disabled;

	UPROPERTY(Transient)
	TArray<FText> DisabledReasons;

	/** Each tab that is off the strip (SetTabShown), by index; it follows Labels. */
	UPROPERTY(Transient)
	TArray<bool> Hidden;

	/** Optional tooltip for each enabled tab (SetTabTooltip), by index; follows Labels. */
	UPROPERTY(Transient)
	TArray<FText> TabTooltips;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiKitButton>> TabButtons;

	/** The tabs, compressed and then wrapped when the strip is short of room (Kit/SAcUiTabRow.h). */
	TSharedPtr<SAcUiTabRow> MyTabRow;
	/** Around the row: the segmented track, or nothing drawn for page tabs. */
	TSharedPtr<SBorder> MyTrack;
	/** The track's brush, which the Slate border points at (so it lives with the strip). */
	FSlateBrush TrackBrush;
	/** The row's spacing follows the style: SyncTabs lays the row out again. */
	bool bRowRestylePending = false;
	FDelegateHandle PresentationRefreshHandle;
	/** OnTabSelected is broadcasting (a handler may call SetLabels). */
	bool bBroadcastingSelection = false;
	/** SetLabels ran during that broadcast; SyncTabs runs when it returns. */
	bool bSyncPending = false;
	bool bTabsDraggable = false;
	bool bClassicHeadroom = false;
	bool bClassicFilledOpenTab = false;
	/** SetBaselineOverhang's reach, handed to the row whenever it is built. */
	TAttribute<FMargin> BaselineOverhang;
	/** The tab a drag holds, dimmed until it ends. */
	int32 DraggedTabIndex = INDEX_NONE;
	/** The tab a drop verdict rings (SetTabDropVerdict), and the verdict. */
	int32 DropVerdictTab = INDEX_NONE;
	EAcUiItemSlotDrop DropVerdict = EAcUiItemSlotDrop::None;
	FAcUiTabPointerEvent TabContextRequested;
	FAcUiTabPointerEvent TabDragStarted;
	FAcUiTabPointerEvent TabDragMoved;
	FAcUiTabDropEvent TabDragReleased;
	FAcUiTabIndexEvent TabDragCancelled;
};
