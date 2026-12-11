#pragma once

#include "Components/ContentWidget.h"
#include "Components/NamedSlotInterface.h"
#include "Delegates/Delegate.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"
#include "Layout/SlateRect.h"
#include "Math/Color.h"
#include "Styling/SlateBrush.h"
#include "Templates/Function.h"

#include "AcUiWindowFrame.generated.h"

class SAcUiWindowFrame;
class UAcUiButton;
class UAcUiTabStrip;
class UTextBlock;
class UTexture2D;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FAcUiOnWindowCloseClicked);

/** A side of a window frame. */
enum class EAcUiFrameSide : uint8
{
	Left,
	Top,
	Right,
	Bottom,
};

/**
 * ADR 0046 P3 docking: a span of one side of a frame that another window's frame shares (a seam),
 * in the frame's local layout units along that side (from its top or left end).
 */
struct FAcUiFrameSeam
{
	EAcUiFrameSide Side = EAcUiFrameSide::Top;
	float From = 0.0f;
	float To = 0.0f;
};

/** The colours a window frame paints with, all from the theme (UAcUiWindowFrame::ResolvePaint). */
struct FAcUiWindowFramePaint
{
	/** The panel fill behind everything (color.panel). */
	FLinearColor Fill = FLinearColor::Black;
	/** The hairline around the frame (color.accent, faint). */
	FLinearColor Edge = FLinearColor::Black;
	/** The horn double rule under the title (color.accent). */
	FLinearColor Rule = FLinearColor::Black;
	/** The title text (color.text). */
	FLinearColor Title = FLinearColor::Black;
	/** The resize grip's strokes (color.accent). */
	FLinearColor Grip = FLinearColor::Black;
	/** The re-dock highlight along a docking edge while a window is dragged to it (color.selectionEdge). */
	FLinearColor DockTarget = FLinearColor::Black;
	/**
	 * The close control (a kit button in the Icon role): its glyph at rest (color.textMuted) and
	 * under the pointer (color.text), and its plate under the pointer (color.panelRaised); none
	 * at rest. Never red.
	 */
	FLinearColor CloseGlyph = FLinearColor::Black;
	FLinearColor CloseGlyphHovered = FLinearColor::Black;
	FLinearColor CloseHoverFill = FLinearColor::Black;
};

/**
 * ADR 0046 P2 kit: the standard window frame. Its content is the window's body; the frame adds a
 * title in the display face (the WindowTitle text role), a close control (a kit button in the Icon
 * role, "Close <title>" to a screen reader), an owned tab strip, the panel fill with a horn double
 * rule under the title, a status line under the body (P3: SetStatus), and a resize grip when its
 * window is resizable. Nothing in it takes keyboard focus.
 *
 * The HeaderActions named slot holds the window's own controls for the title row (a settings
 * button): they sit left of the close control, keep their own presses (a press on them never
 * drags the window), and belong to the panel's widget tree, so interface audio, conformance and
 * tooling reach them by their plain names. The FooterActions named slot does the same for the
 * footer: the window's own buttons (Clear, Buy) sit right of the status line, clear of the resize
 * grip; with no status and no actions the footer takes no room.
 *
 * A UAcHudPanel adopts the first frame in its widget tree (UAcHudPanel::RebuildWidget): the
 * window then drags by the title bar even while the HUD layout is locked (ADR 0046 section 5),
 * and the close control closes it through the window manager's close (the Close hook), which
 * Escape also reaches once the window has nothing of its own to dismiss.
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Window Frame (Mattekar)"))
class ACBRIDGE_API UAcUiWindowFrame : public UContentWidget, public IAcUiKitChrome, public INamedSlotInterface
{
	GENERATED_BODY()

public:
	UAcUiWindowFrame(const FObjectInitializer& ObjectInitializer);

	/** The named slot in the title row, left of the close control. */
	static const FName HeaderActionsSlotName;
	/** The named slot in the footer, right of the status line. */
	static const FName FooterActionsSlotName;

	/** The title row's own controls (one widget: a button, or a box of them); null clears it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Window")
	void SetHeaderActions(UWidget* InHeaderActions);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Window")
	UWidget* GetHeaderActions() const { return HeaderActions; }

	/** The footer's own controls (one widget: a button, or a box of them); null clears it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Window")
	void SetFooterActions(UWidget* InFooterActions);
	/**
	 * C++ only (#2475 S2): the width the frame is laid out at in the paint about to arrange it, which its footer's
	 * actions keep within (a HUD panel's settle pass gives it; the frame keeps it from then on). True when it changed.
	 */
	bool SetLayoutWidth(float Width);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Window")
	UWidget* GetFooterActions() const { return FooterActions; }

	/** The window's own fixed title (never a runtime name: the display face is small caps). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Window")
	void SetTitle(const FText& InTitle);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Window")
	FText GetTitle() const { return Title; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Window")
	void SetShowClose(bool bInShowClose);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Window")
	bool GetShowClose() const { return bShowClose; }

	/**
	 * The status line under the body: a short sentence ("12 learned spells"), coloured by its
	 * tone. Empty hides the line.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Window")
	void SetStatus(const FText& InStatus, EAcUiTone InTone = EAcUiTone::Normal);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Window")
	FText GetStatus() const { return Status; }

	/**
	 * The status line's tooltip: the exact values a short line rounds ("Unassigned XP: 1,250,000").
	 * The line takes the pointer only while it has one; empty removes it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Window")
	void SetStatusTooltip(const FText& InTooltip);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Window")
	FText GetStatusTooltip() const { return StatusTooltip; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Window")
	EAcUiTone GetStatusTone() const { return StatusTone; }

	/** The frame's tab strip: set its labels to show tabs under the title (none by default). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Window")
	UAcUiTabStrip* GetTabStrip() const { return TabStrip; }

	/** The close control was clicked. The adopting panel routes it to the window manager. */
	FSimpleMulticastDelegate& OnCloseRequested() { return CloseRequested; }

	/**
	 * The close control was clicked, before the window closes. For a mod's own close logic
	 * (saving state, say); the window still closes through the window manager.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Window")
	FAcUiOnWindowCloseClicked OnCloseClicked;

	/**
	 * C++ only (#7636): the panel this frame belongs to, which picks its `window.*` accent (the title's
	 * rule) and, outside the Classic style, its title colour and header icon. The adopting panel sets it.
	 */
	void SetIdentityPanel(FName InPanelId);

	/** The adopting panel shows the grip while the window is resizable. */
	void SetShowResizeGrip(bool bShow);
	/**
	 * ADR 0046 P3 docking (the window manager sets it): the spans of this frame's sides another
	 * window's frame shares. Every corner a span reaches is square. With bDrawsSeamLine the frame
	 * keeps its hairline along them (the host's: the one line between the two windows); without it
	 * the hairline is left out along them (a guest's), and the fill runs to the edge. None, the
	 * default, is a window standing alone.
	 */
	void SetDockedEdges(TConstArrayView<FAcUiFrameSeam> InSeams, bool bInDrawsSeamLine);
	TConstArrayView<FAcUiFrameSeam> GetDockedEdges() const { return Seams; }
	bool DrawsSeamLine() const { return bDrawsSeamLine; }
	/**
	 * ADR 0046 P3-17b docking (the window manager sets it): while a window being dragged would dock to
	 * this frame if released now, a bar along the span of Target's side it would share, in the theme's
	 * selection edge colour (it repaints with High Contrast). Cleared when the drag leaves the snap
	 * distance, ends, or is given up.
	 */
	void SetDockTarget(const FAcUiFrameSeam& Target);
	void ClearDockTarget();
	bool GetDockTarget(FAcUiFrameSeam& OutTarget) const;
	/** The re-dock bar's thickness (layout units). */
	static constexpr float DockTargetThickness = 3.0f;
	/** A press here drags the window: the title bar, less its header actions and close control. Absolute space. */
	bool IsTitleDragHit(const FVector2D& ScreenPosition) const;
	bool IsResizeGripHit(const FVector2D& ScreenPosition) const;
	/** The title bar in absolute space; empty before the frame is laid out. */
	FSlateRect GetTitleBarRect() const;
	/** A point on the title bar clear of its title's end, the header actions and the close control (ac_ui drag). */
	bool FindTitleDragPoint(FVector2D& OutScreenPosition) const;
	/** The resize grip's centre in absolute space; false while no grip is shown (ac_ui drag handle=grip). */
	bool FindResizeGripPoint(FVector2D& OutScreenPosition) const;

	/** The close control, once the frame has built its widget. */
	UAcUiButton* GetCloseButton() const { return CloseButton; }
	//~ IAcUiKitChrome
	/**
	 * The frame's own widgets, which the panel's widget tree does not hold: the title
	 * (WindowTitle), the close control (WindowClose), the status line (WindowStatus) and every
	 * tab button (Tab0, Tab1, ...). Interface audio binds the buttons, conformance checks them
	 * all, and tooling finds them by these plain names (ac_ui click).
	 */
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	/** The frame's colours in one contrast variant of the current theme. Pure over the theme. */
	static FAcUiWindowFramePaint ResolvePaint(bool bHighContrast);
	/** As ResolvePaint, for the window PanelId (its `window.*` accent; none: color.accent). */
	static FAcUiWindowFramePaint ResolvePaint(bool bHighContrast, FName PanelId);

	//~ INamedSlotInterface: HeaderActions and FooterActions.
	virtual void GetSlotNames(TArray<FName>& SlotNames) const override;
	virtual UWidget* GetContentForSlot(FName SlotName) const override;
	virtual void SetContentForSlot(FName SlotName, UWidget* Content) override;

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void OnSlotAdded(UPanelSlot* InSlot) override;
	virtual void OnSlotRemoved(UPanelSlot* InSlot) override;

private:
	/** Create the title, close control and status line on first build (never on the class default). */
	void EnsureChrome();
	/** Paint everything from the current theme and contrast setting. */
	void ApplyTheme();
	/** Show the status text, or hide the line when it is empty, in its tone's colour. */
	void ApplyStatus();
	/** The close control reads "Close <title>" to a screen reader and in its tooltip. */
	void ApplyCloseAccessibleLabel();
	/** Whether a visible, laid-out Widget lies under ScreenPosition. */
	static bool IsUnder(const UWidget* Widget, const FVector2D& ScreenPosition);
	/** Mark Widget's kit buttons, it or any under it, as title-bar controls (#7687). */
	static void MarkTitleBarControls(UWidget* Widget);
	/** The absolute left edge of a visible, laid-out Widget; false otherwise. */
	static bool LeftEdgeOf(const UWidget* Widget, double& OutLeft);

	UFUNCTION()
	void HandleCloseClicked();

	UPROPERTY(EditAnywhere, Category = "Window", meta = (AllowPrivateAccess = "true"))
	FText Title;

	UPROPERTY(EditAnywhere, Category = "Window", meta = (AllowPrivateAccess = "true"))
	bool bShowClose = true;

	UPROPERTY(VisibleAnywhere, Instanced, Category = "Window", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UAcUiTabStrip> TabStrip = nullptr;

	/** The HeaderActions slot's content: a widget of the panel's own tree. */
	UPROPERTY()
	TObjectPtr<UWidget> HeaderActions = nullptr;

	/** The FooterActions slot's content: a widget of the panel's own tree. */
	UPROPERTY()
	TObjectPtr<UWidget> FooterActions = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TitleText = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> CloseButton = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> StatusText = nullptr;

	/** #7636: the header icon's glyph (a menu bar glyph), while the style shows one. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> IdentityGlyph = nullptr;

	FName IdentityPanelId;
	FSlateBrush IdentityBrush;
	TSharedPtr<class SImage> IdentityImage;

	FText Status;
	FText StatusTooltip;
	EAcUiTone StatusTone = EAcUiTone::Normal;

	TSharedPtr<SAcUiWindowFrame> MyFrame;
	FSimpleMulticastDelegate CloseRequested;
	FDelegateHandle PresentationRefreshHandle;
	bool bShowResizeGrip = false;
	TArray<FAcUiFrameSeam> Seams;
	bool bDrawsSeamLine = true;
	FAcUiFrameSeam DockTarget;
	bool bHasDockTarget = false;
};
