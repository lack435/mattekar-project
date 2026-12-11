#pragma once

#include "Components/Button.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiKitButton.generated.h"

class SAcUiTabButton;
class UAcUiTabStrip;
class UBorder;
class UHorizontalBox;
class USizeBox;
class UTextBlock;

/**
 * A tab of a UAcUiTabStrip: never focusable (in-world the keyboard stays with the game), unless its
 * strip is built shell-focusable (the pre-world's), when it takes the keyboard and draws the shell
 * focus edge while focused. InitializeTab gives it its label, its selected-state rule and its index, which it carries back
 * to the strip. Beside the label it can show a count and an alert mark (SetCount, SetAlert). Internal to the kit (the strip creates and owns every one); not for the palette.
 * Every other kit button, the frame's close control included, is a UAcUiButton.
 */
UCLASS(NotBlueprintable, NotBlueprintType, HideDropdown)
class UAcUiKitButton final : public UButton
{
	GENERATED_BODY()

public:
	UAcUiKitButton(const FObjectInitializer& ObjectInitializer);

	/** Build the tab's content (its label over its selected-state rule) for Strip's tab Index. */
	void InitializeTab(UAcUiTabStrip& InStrip, int32 InIndex, const FText& Label);
	/**
	 * Paint the tab from the current theme in its strip's style: a page tab (its label, and its
	 * rule while selected), or a segment on a segmented track (its plate while selected).
	 */
	void ApplyTabTheme(bool bSelected, EAcUiTabStripStyle StripStyle);
	/** Show a new label on this tab (a relabel keeps the button, its bindings and its index). */
	void SetTabLabel(const FText& Label);
	/** A count beside the label (friends, members); a negative count shows none. */
	void SetCount(int32 InCount);
	/** The notification mark beside the label while the tab wants attention (an incoming request). */
	void SetAlert(bool bInAlert);
	/** The strip dropped this tab: its clicks no longer reach the strip. */
	void DetachFromStrip();
	/** The drop verdict ApplyTabTheme rings this tab with (UAcUiTabStrip::SetTabDropVerdict); None: none. */
	void SetDropVerdict(EAcUiItemSlotDrop InVerdict) { DropVerdict = InVerdict; }
	EAcUiItemSlotDrop GetDropVerdict() const { return DropVerdict; }

	UTextBlock* GetLabelText() const { return LabelText; }
	UBorder* GetSelectedRule() const { return SelectedRule; }
	UTextBlock* GetCountText() const { return CountText; }
	UBorder* GetAlertMark() const { return AlertMark; }
	/** The strip that owns this tab, or null once it dropped it. */
	UAcUiTabStrip* GetStrip() const { return Strip.Get(); }
	/** The built Slate button (tests drive its gestures), or null before the build. */
	TSharedPtr<SAcUiTabButton> GetTabSlateButton() const { return TabSlateButton.Pin(); }
	/** Its strip is built shell-focusable (UAcUiTabStrip::SetShellFocusable): this tab takes the keyboard. */
	bool IsShellFocusable() const;
	/** The shell focus edge is drawn (a shell-focusable tab holding the keyboard). */
	bool IsShowingShellFocus() const { return bShowsShellFocus; }

protected:
	/** UButton's button as an SAcUiTabButton: a right press and a drag out reach the strip. */
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UFUNCTION()
	void HandleClicked();
	FReply HandleSlateRightPressed(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
	FReply HandleSlateDragStarted(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
	FReply HandleSlateDragMoved(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
	FReply HandleSlateDragReleased(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
	void HandleSlateDragCancelled();
	bool IsTabDraggable() const;
	/** A shell-focusable tab gained or lost the keyboard: draw or clear its focus edge. */
	void HandleShellFocusChanged(bool bFocused);

	/** The paint ApplyTabTheme last applied, so a focus change repaints the same state. */
	bool bLastSelected = false;
	EAcUiTabStripStyle LastStripStyle = EAcUiTabStripStyle::Tabs;
	/** The shell focus edge is drawn (IsShowingShellFocus). */
	bool bShowsShellFocus = false;
	/** What a drag over this tab would do (SetDropVerdict). */
	EAcUiItemSlotDrop DropVerdict = EAcUiItemSlotDrop::None;
	/** The outline ApplyTabTheme draws over art the plate cannot ring (SAcUiTabButton::SetOutline); unset: none. */
	TOptional<FSlateBrush> ArtOutline;
	/** Classic lights the segment's middle under the pointer (#7687; SAcUiTabButton draws it). */
	bool bArtHoverGlow = false;

	TWeakObjectPtr<UAcUiTabStrip> Strip;
	int32 TabIndex = INDEX_NONE;
	TWeakPtr<SAcUiTabButton> TabSlateButton;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> LabelText = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UBorder> SelectedRule = nullptr;

	/** Holds the rule under the label; collapsed on a segmented track, which marks by plate. */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> RuleBox = nullptr;

	/** The count beside the label, collapsed while the tab has none. */
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> CountText = nullptr;

	/** The alert mark beside the label (in its size box), collapsed while the tab wants nothing. */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> AlertBox = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UBorder> AlertMark = nullptr;
};
