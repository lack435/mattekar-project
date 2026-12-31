#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Layout/Margin.h"
#include "Math/Box2D.h"
#include "Misc/Optional.h"
#include "Types/SlateEnums.h"
#include "Widgets/Layout/Anchors.h"
#include "AcUiHudZoneOptions.h"
#include "Kit/AcUiLayoutSettleSeed.h"
#include "AcUiModel.h" // FAcUiSelection + UAcUiModel (the mod API this HUD binds to)
#include "AcHudPanel.generated.h"

class UTextBlock;
class UProgressBar;
class UButton;
class UWidget;
class UCanvasPanelSlot;
class USizeBox;
class UAcUiButton;
class UAcUiTextField;
class UBorder;
class UOverlay;
class UScrollBox;
class SAcHudPanelCache;
class UInvalidationBox;
struct FAcUiPayload;
class UAcUiWindowFrame;
class UAcUiWindowManager;
class UMattekarCursorSubsystem;
class FModifierKeysState;
struct FAcGamepadQuestion;
struct FAcGamepadWindow;
struct FAcLayoutEntry;
struct FAcUiHudSnapResult;

/**
 * ADR 0046 P1 tooling: read-only layout facts a panel reports to the panel registry
 * (AcUiPanelRegistry.h). Positions are Slate absolute (desktop, physical pixels).
 */
struct FAcHudPanelDiagnostics
{
	/** The movable frame (HudLayoutRoot) exists; the frame fields below are its geometry. */
	bool bHasFrame = false;
	FVector2D FrameAbsolutePosition = FVector2D::ZeroVector;
	FVector2D FrameAbsoluteSize = FVector2D::ZeroVector;
	bool bAlwaysMovable = false;
	bool bResizable = false;
	/** A title drag or resize is in progress and not yet committed. */
	bool bInteractionActive = false;
	/**
	 * Layout mode paints the name strip across the frame's top (a frame with no handle of its own drags by
	 * it): the element's display name (AcUiPanels::GetDisplayName), never its panel id.
	 */
	bool bPaintsNameStrip = false;
	bool bCapturedDefaultResizableSize = false;
	FVector2D DefaultResizableSize = FVector2D::ZeroVector;
};

/** ADR 0046 P1 layout check: where a panel's default frame size came from. */
enum class EAcHudLayoutSizeSource : uint8
{
	/** The resizable frame's authored size, the one ac.HudLayoutReset restores. */
	ResizableDefault,
	/** The frame's desired size, measured by a layout prepass. */
	Measured,
};

enum class EAcHudDragHandleKind : uint8
{
	None,
	/** The ':::' grip the base injects over a fallback frame (UAcHudPanel::RebuildWidget). */
	Injected,
	/** A handle the panel builds itself, such as the radar's title strip or the map's title bar. */
	PanelOwned,
};

/** Where a panel's drag handle sits, relative to its frame, for the layout check. */
struct FAcHudDragHandleFacts
{
	EAcHudDragHandleKind Kind = EAcHudDragHandleKind::None;
	/** Injected: the handle box's size overrides, and its overlay slot over the frame. */
	FVector2D Size = FVector2D::ZeroVector;
	EHorizontalAlignment HorizontalAlignment = HAlign_Left;
	EVerticalAlignment VerticalAlignment = VAlign_Top;
	FMargin Padding = FMargin(0.0f);
	/** PanelOwned: the handle's rect relative to the frame's top-left, measured while shown. */
	bool bHasFrameRelativeRect = false;
	FBox2D FrameRelativeRect = FBox2D(ForceInit);
};

/** #2402: one choice of a HUD element option: the value the layout profile keeps, and its label. */
struct FAcHudElementChoice
{
	FString Value;
	FText Label;
};

/**
 * #2402: one option a HUD element offers in Edit HUD's element menu beside its look (a choice stepper): Key is its
 * member of the layout profile entry's `options`, Choices its values, the first the default (written as no member).
 */
struct FAcHudElementOption
{
	FString Key;
	FText Caption;
	TArray<FAcHudElementChoice> Choices;
};

/**
 * ADR 0046 P1 layout check: the facts that place a panel's frame on its full-viewport canvas,
 * in layout units. The default slot and size place the panel as authored; the saved anchor
 * and current size place it as the player left it (UAcHudPanel::ApplyViewportRelativeLayout).
 */
struct FAcHudPanelLayoutFacts
{
	/** The frame (HudLayoutRoot) sits in a canvas slot; nothing below is set otherwise. */
	bool bHasCanvasRoot = false;
	/** The frame's authored canvas slot was captured (CaptureDefaultLayout). */
	bool bCapturedDefault = false;
	FAnchors DefaultAnchors = FAnchors(0.0f, 0.0f);
	FMargin DefaultOffsets = FMargin(0.0f);
	FVector2D DefaultAlignment = FVector2D::ZeroVector;
	bool bDefaultAutoSize = false;
	FVector2D DefaultSize = FVector2D::ZeroVector;
	EAcHudLayoutSizeSource SizeSource = EAcHudLayoutSizeSource::Measured;
	/** The frame's desired size now (a resized window's current size). */
	FVector2D CurrentSize = FVector2D::ZeroVector;
	bool bHasSavedAnchor = false;
	FVector2D SavedAnchor = FVector2D::ZeroVector;
	/** The window manager applied the panel's layout-profile placement (ApplyLayoutEntry). */
	bool bAppliedSavedLayout = false;
	/**
	 * ADR 0046 P2: the frame is at the window manager's default placement, this cascade step,
	 * which is recomputed for whatever viewport the panel is in (the saved anchor above is the
	 * current viewport's); INDEX_NONE once the player moves it or a profile places it.
	 */
	int32 DefaultPlacementCascade = INDEX_NONE;
	bool bShown = false;
	/**
	 * ADR 0046 P5-3: the scale the element paints at (1 where none applies), and the profile hides it so its
	 * frame is collapsed. The Current layout checks the scaled frame, and skips a collapsed one.
	 */
	double ElementScale = 1.0;
	bool bElementCollapsed = false;
	/** #2402: the HUD options the panel's zone follows (UAcUiWindowManager::GetHudZoneOptions). */
	FAcUiHudZoneOptions ZoneOptions;
	/** #2402: the frame is as wide as its zone reserves on each viewport (the vitals' row), whatever CurrentSize says. */
	bool bTakesZoneWidth = false;
	/** Shown only: the frame's arranged rect (as painted: scaled) and its canvas's size, from cached geometry. */
	bool bHasLiveRect = false;
	FBox2D LiveRectLocal = FBox2D(ForceInit);
	FVector2D LiveParentSize = FVector2D::ZeroVector;
	FAcHudDragHandleFacts DragHandle;
	/**
	 * ADR 0046 P2: the widget between the panel and its frame (the panel itself or its root
	 * canvas) that takes clicks for itself outside the frame's rect, so the panel swallows
	 * presses meant for what lies under it. None when only the frame and its children do.
	 */
	FName RootHitTestWidget = NAME_None;
};

/** ADR 0046 P3: what placed a panel's frame last. */
enum class EAcHudPlacementOrigin : uint8
{
	/** Its authored canvas slot. */
	Authored,
	/** The window manager's default placement (a cascade step). */
	Default,
	/** Docking: beside its dock host, or where docking left it (a session place, never saved). */
	Docked,
	/** The player: a drag or resize this session. */
	Player,
	/**
	 * A saved place from the layout profile (its anchor). Docking treats it as the player's, except a
	 * contextual window's without `detached` (UAcUiWindowManager::IsPlacedByPlayer).
	 */
	Saved,
};

/** ADR 0046 P3: how a docked placement ends (UAcHudPanel::EndDockedPlacement). */
enum class EAcHudDockEnd : uint8
{
	/** Back to where the profile places it (its saved anchor) or else its authored place, at its own size. */
	Restore,
	/** Where it is, at its own size (its top-left kept), as a session place that is never saved. */
	InPlace,
	/** The player's drag or resize takes it: its own size back, and the interaction places it. */
	Released,
};

/**
 * ADR 0046 P3 tooling (ac_ui drag handle=grip): where a resize starts and what bounds it, in the
 * layout units of the frame's canvas (UAcHudPanel::FindLayoutResizePoint).
 */
struct FAcHudPanelResizeFacts
{
	/** The grip's centre in Slate absolute space: the frame's grip, or the injected corner handle. */
	FVector2D PressScreen = FVector2D::ZeroVector;
	/** Absolute pixels per layout unit of the frame's canvas, which a resize is measured in. */
	float LayoutScale = 0.0f;
	/** The resizable root's size now. */
	FVector2D StartSize = FVector2D::ZeroVector;
	/**
	 * SetHudResizableRoot's minimum, and the most the root may grow to: the room from the frame's fixed corner to the
	 * canvas's edges the grip moves toward, less the frame's chrome around the root, at the element's scale.
	 */
	FVector2D MinimumSize = FVector2D::ZeroVector;
	FVector2D MaximumSize = FVector2D::ZeroVector;
	/** #2528: how the root grows as the pointer moves right and down: (1, 1) from a bottom-right grip, (1, -1) a top-right. */
	FVector2D GrowDirection = FVector2D(1.0, 1.0);
	/** #2528: the element's applied scale (Size %): a pointer move of D layout units resizes the root by D / ElementScale. */
	double ElementScale = 1.0;
};

/** #2528: the frame corner a panel's injected resize grip sits in; the opposite corner stays put. */
enum class EAcHudResizeCorner : uint8
{
	BottomRight,
	/** The bars over the combat cluster grow up from it (the bottom-left corner stays). */
	TopRight,
};

/**
 * Native base for Mattekar's first-party HUD panels (ADR 0013 section B "panel base classes").
 * A UUserWidget that resolves the versioned UI-model mod API (UAcUiModel) from the world's bridge
 * subsystem, so both first-party panels and downloadable mod widgets bind to the SAME surface.
 * Presentation is expected to live in a UMG asset that subclasses this; subclasses may also build a
 * functional default tree in C++ (RebuildWidget) so a panel renders before a themed asset exists.
 */
UCLASS(Abstract, Blueprintable)
class ACBRIDGE_API UAcHudPanel : public UUserWidget
{
	GENERATED_BODY()
	/**
	 * Present assigns a mod extension's key (the mod id rule) and its z-orders; the stack reads
	 * the configured z and the raise hook reads the frame and drag-handle geometry.
	 */
	friend class UAcUiWindowManager;
	/**
	 * Automation tests that drive a framed window's grip and title press (AcUiWindowFrameTests.cpp), and
	 * ones that give up a docking drag (AcUiWindowDockingPreviewTests.cpp, AcUiWindowDockingOptionTests.cpp).
	 */
	friend class FAcUiWindowFrameResizeGripTest;
	friend class FAcUiWindowFrameTitleClickTest;
	friend class FAcUiDockingRedockEdgeHighlightTest;
	friend class FAcUiDockingOffHostDragTest;

public:
	UAcHudPanel(const FObjectInitializer& ObjectInitializer);
	/** Cancel and roll back every uncommitted HUD drag/resize in one world. */
	static int32 CancelAllLayoutInteractions(UWorld* World);
#if WITH_EDITOR
	/**
	 * Begin a controlled live interaction against a real panel for editor certification.
	 * The panel stays in the uncommitted drag/resize state until the ordinary entry
	 * transaction cancels it. This is not compiled into packaged builds.
	 */
	static FString BeginLayoutCancellationProbe(
		UWorld* World, FName PanelId, bool bResize, FVector2D Delta);
	/** Describe the exact live panel layout and pending interaction state. */
	static FString GetLayoutCancellationProbeState(UWorld* World, FName PanelId);
#endif

	//~ UUserWidget
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply NativeOnPreviewMouseButtonDown(
		const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseMove(
		const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonUp(
		const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	/** #2316: the move cross while a title drag holds the pointer (the name bar shows it on hover itself). */
	virtual FCursorReply NativeOnCursorQuery(const FGeometry& InGeometry, const FPointerEvent& InCursorEvent) override;

	/** The UI-model mod API for this world, or null before the bridge subsystem initializes. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI")
	UAcUiModel* GetUiModel() const;

	/** Stable persistence/layout key. Native first-party panels set an explicit value. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Layout")
	FName GetHudPanelId() const;

	/** ADR 0046 P1 tooling: layout and interaction facts for the panel registry. */
	FAcHudPanelDiagnostics GetHudPanelDiagnostics() const;
	/**
	 * ADR 0046 P1 layout check: the facts that place this panel's frame. Runs a layout
	 * prepass on the frame to measure its desired size, so it is not const.
	 */
	FAcHudPanelLayoutFacts MeasureLayoutFacts();

	/**
	 * ADR 0046 P2 tooling (ac_ui drag): the centre of the drag handle in Slate absolute space
	 * (the injected ':::' grip, a panel-owned title strip, or else the frame's top strip),
	 * the Slate widget a press there lands on, and the layout scale of the frame's canvas
	 * (absolute pixels per layout unit). False without a visible, laid-out handle.
	 */
	bool FindLayoutDragPoint(FVector2D& OutScreenPosition, TSharedPtr<SWidget>& OutWidget,
		float& OutLayoutScale) const;
	/** The gate a left press passes to start a title drag (NativeOnPreviewMouseButtonDown). */
	bool IsLayoutDragHandleHit(const FVector2D& ScreenPosition) const;
	/**
	 * #2316: an unframed HUD element's settings button beside its name bar (`HudElementSettings`, a Compact kit
	 * button with the settings glyph), shown in Edit HUD only; a click opens the element's menu
	 * (UAcEditHudDomain::OpenElementMenu). Null for a panel the base injected no handle into.
	 */
	UAcUiButton* GetElementSettingsButton() const { return HudElementSettingsButton; }

	/**
	 * ADR 0046 P3 tooling (ac_ui drag handle=grip): the resize grip's press point and the facts a
	 * resize from it clamps by, and the Slate widget a press there lands on (the frame, or the
	 * injected corner handle). False without a resizable root or a shown, laid-out grip.
	 */
	bool FindLayoutResizePoint(FAcHudPanelResizeFacts& OutFacts, TSharedPtr<SWidget>& OutWidget) const;
	/** The gate a left press passes to start a resize (NativeOnPreviewMouseButtonDown). */
	bool IsLayoutResizeHandleHit(const FVector2D& ScreenPosition) const;
	/**
	 * #2655, #7752: the cursor role (AC_CURSOR_ROLE_*) a pointer at ScreenPosition shows over this panel's layout
	 * chrome: in Edit HUD the move cursor (DRAG) over its drag handle and through its drag, and a resize cursor over
	 * its grip and through its resize (NESW for a top-right grip, else NWSE); outside Edit HUD a framed window still
	 * shows NWSE over its bottom-right resize grip when not covered by another open window. Else AC_CURSOR_ROLE_UNKNOWN.
	 */
	uint32 GetLayoutCursorRoleAt(const FVector2D& ScreenPosition) const;
	/** #2655: the role this panel leases from the cursor subsystem now (AC_CURSOR_ROLE_UNKNOWN: none). */
	uint32 GetLeasedLayoutCursorRole() const { return LayoutCursorRole; }
	/**
	 * #2528: the resizable root's size after a resize from Facts whose pointer moved PointerDeltaUnits (canvas layout
	 * units): grown along Facts.GrowDirection, divided by its scale, clamped (ClampResizeSize) and snapped
	 * (SnapResizeSize). The resize itself and the ac_ui grip plan's expected size both ask it.
	 */
	FVector2D ResolveResizeSize(const FAcHudPanelResizeFacts& Facts, const FVector2D& PointerDeltaUnits) const;
	/** The resizable root's size in layout units (the size a resize set), or false without one. */
	bool GetResizableSize(FVector2D& OutSize) const;
	/**
	 * #2475: lay the panel out again on its next paint, before that paint arranges it, so the paint shows the
	 * settled layout (AcUiTextWrap::SettleLayout: each visible wrapping text block gets the width it is arranged at,
	 * and a scroll box opted in through KeepScrollBarRoom keeps its bar's room). The panel does it by itself on its
	 * first paint and when its canvas or frame size changes; a window calls this after it rebuilds what it shows (a
	 * tab, page or selection change). One pass at most per paint; none in a steady frame.
	 */
	void RequestLayoutSettle() { bLayoutSettlePending = true; }
	/** The settle pass is on (ac.UiLayoutSettle, a diagnostic; on by default). Other shells read it here too. */
	static bool IsLayoutSettleEnabled();
	/** How many settle passes ran, and the last one's cost in seconds (tests and the PR's cost note). */
	int32 GetLayoutSettleCountForVerification() const { return LayoutSettleCount; }
	double GetLastLayoutSettleSecondsForVerification() const { return LastLayoutSettleSeconds; }
	/**
	 * The size a resize that asks for Desired leaves: at least Minimum, unless the canvas has no
	 * room for it, and at most Maximum. Pure; the resize itself clamps with it (UpdateResize).
	 */
	static FVector2D ClampResizeSize(const FVector2D& Desired, const FVector2D& Minimum, const FVector2D& Maximum);
	/**
	 * A pointer at Pointer (Slate absolute) has travelled Slate's drag trigger distance from a
	 * press at Press: the point where a press on a drag or resize handle becomes a move. Short of
	 * it, the release is a click, and nothing moves or is saved. The panel's own drag and resize
	 * and the ac_ui drag plans (their expected_units and expected_size_units) all ask this.
	 */
	static bool HasTravelledLayoutDragDistance(const FVector2D& Press, const FVector2D& Pointer);

	/**
	 * ADR 0046 P2: the window frame (UAcUiWindowFrame) this panel adopted from its widget tree, or
	 * null. A framed panel gets no injected ':::' grip or resize grip: it drags by the frame's
	 * title bar and resizes by the frame's grip, and the frame's close control closes it
	 * through the window manager.
	 */
	UAcUiWindowFrame* GetWindowFrame() const { return WindowFrame; }

	/** The window manager that presented this panel, or null (not presented, or presented by a test's own). */
	UAcUiWindowManager* GetPresentingWindowManager() const;
	/** #2402: the HUD options the zones follow (the presenting window manager's, else the world's, else the default). */
	FAcUiHudZoneOptions GetHudZoneOptions() const;

	/**
	 * ADR 0046 section 7: the operation that blocks this window's close now (a use-on in flight),
	 * as a nonzero key that stays the same while that one operation runs, or 0 when nothing blocks
	 * it (the default). OutReason says why, in player text. Escape's first press on it is consumed
	 * and the window says why (ShowCloseBlocked); a second press on the same operation opens the
	 * System Menu, so a stuck operation never leaves Escape dead.
	 */
	virtual uint64 GetCloseBlockingOperation(FText& OutReason) const { return 0; }
	/** Say why the window cannot close yet: by default the frame's status line, as a warning. */
	virtual void ShowCloseBlocked(const FText& Reason);
	/**
	 * A drop of several items at ScreenPosition keeps them all here (the window is shown and the point
	 * is over it), unlike the world, where one item is dropped. An item drag's picture keeps the
	 * selection's extra art and count over such a window (#1952). False by default.
	 */
	virtual bool TakesDroppedSelectionAt(const FVector2D& ScreenPosition) const { return false; }
	/**
	 * A Mattekar extension (review S1; retail has no such routing): an owned pack item double-clicked in
	 * the Inventory while this window is open goes here, as a drop of it on the window would (Salvage
	 * stages it, a chest stores it, the Vendor puts it on the sell list). True claims the double-click,
	 * even when the window refuses the item (its footer says why): the Inventory then does not Use it.
	 * The topmost open window that claims wins. False by default.
	 */
	virtual bool TakeDoubleClickedItem(int64 Iid) { return false; }
	/**
	 * What TakeDoubleClickedItem does with an item, for the gamepad's button line; unset: it claims none. Set for as long
	 * as the window is open, so that the button never means something else under the thumb; empty while the window has
	 * no use for any item, and only refuses them.
	 */
	virtual TOptional<FText> GetDoubleClickedItemLabel() const { return {}; }
	/** #9506: what a gamepad stepping through the window needs beyond its controls (AcGamepadWindow.h). */
	virtual void DescribeForGamepad(FAcGamepadWindow& Out) {}
	/** #9506: the question this panel asks the player now, for the gamepad to answer; false while it asks none. */
	virtual bool DescribeGamepadQuestion(FAcGamepadQuestion& Out) const { return false; }
	/** The gamepad's mark went into the described pane Pane, or out of them all (INDEX_NONE). */
	virtual void SetGamepadPane(int32 Pane) {}
	/**
	 * #9506: draws nothing while the player looks past the window at the world, and is otherwise as it was: open, laid
	 * out, its state and place kept.
	 */
	void SetLookedPast(bool bLookedPast) { bIsLookedPast = bLookedPast; }
	bool IsLookedPast() const { return bIsLookedPast; }
	/** The window is shown and ScreenPosition is over its frame (the layout root). */
	bool IsPointerOverShownFrame(const FVector2D& ScreenPosition) const;

	/**
	 * ADR 0046 P2 S13: the cascade step of the default placement this window holds or is about
	 * to take, or INDEX_NONE (a saved or dragged placement, or none yet). The window manager
	 * gives a newly opened window the step after the highest an open window holds.
	 */
	int32 GetDefaultPlacementStep() const
	{
		return PendingPlacementCascade != INDEX_NONE ? PendingPlacementCascade : DefaultPlacementCascade;
	}

	/**
	 * ADR 0046 P3: what placed the frame last. What docking never moves or resizes is decided from it
	 * and the profile entry (UAcUiWindowManager::IsPlacedByPlayer).
	 */
	EAcHudPlacementOrigin GetPlacementOrigin() const { return PlacementOrigin; }
	/** The profile entry applied last saved the frame as dragged away from its dock host (`detached`). */
	bool IsSavedDetached() const { return bSavedDetached; }
	/** Docking places the frame now (UAcUiWindowManager::ResolveDockedPlacement). */
	bool IsDockPlaced() const { return bDockPlaced; }
	/** The player (or tooling) is dragging the frame by its title or handle now. */
	bool IsDraggingLayout() const { return bDraggingLayout; }
	/** #8836: a title drag or a grip resize runs now. */
	bool IsLayoutInteractionActive() const { return bDraggingLayout || bResizingLayout; }
	/** The frame's rect in its canvas's layout units, from its last geometry; false before it is laid out. */
	bool GetFrameCanvasRect(FBox2D& OutRect) const;
	/**
	 * #8721: a rect in absolute (desktop) space, in this frame's canvas's layout units, as GetFrameCanvasRect measures; false
	 * before the frame is laid out.
	 */
	bool AbsoluteToFrameCanvas(const FBox2D& AbsoluteRect, FBox2D& OutCanvasRect) const;
	/**
	 * #8721: where Edit HUD's injected chrome sits on the canvas (layout units) as last placed: the name bar's row, and a
	 * top-right grip placed apart from it (else invalid). Both invalid while no name bar shows.
	 */
	const FBox2D& GetEditHudRowCanvasRect() const { return EditHudRowCanvasRect; }
	const FBox2D& GetEditHudGripCanvasRect() const { return EditHudGripCanvasRect; }

	/**
	 * ADR 0046 section 5 (P5-2): Edit HUD snaps this panel's title drags. Only a HUD element (never a window, a
	 * contextual window or a dock guest), and only while its world is in Edit HUD: the ac.HudLayoutUnlocked
	 * diagnostic does not snap.
	 */
	bool IsEditHudSnapping() const;
	/**
	 * Where a title drag that would put the frame's top-left at DesiredTopLeft (canvas layout units, a frame of
	 * FrameSize on a canvas of CanvasSize) puts it: inside the canvas, and snapped (AcUiHudSnap) while
	 * IsEditHudSnapping and not bBypassSnap (the bypass modifier held). The drag and the ac_ui drag plan ask it.
	 */
	void ResolveLayoutDragTopLeft(const FVector2D& DesiredTopLeft, const FVector2D& CanvasSize,
		const FVector2D& FrameSize, bool bBypassSnap, FAcUiHudSnapResult& OutSnap) const;
	/**
	 * Edit HUD: the frame as a HUD element the others snap to and overlap, in canvas layout units. False for a
	 * window, the Edit HUD toolbar, a hidden element (its state's, or the profile's: P5-3) or one not laid out yet.
	 */
	bool GetEditHudFrame(FBox2D& OutFrame) const;
	/** Edit HUD: the frame overlaps another shown HUD element (UAcEditHudDomain sets it each frame); a warning outline. */
	bool IsEditHudOverlapping() const { return bEditHudOverlap; }
	void SetEditHudOverlap(bool bOverlap) { bEditHudOverlap = bOverlap; }
	/** The modifier that bypasses Edit HUD snapping while held: Alt. */
	static bool IsSnapBypassHeld(const FModifierKeysState& Modifiers);
	/** #8689: the skin state name for Edit HUD overlay pieces (held > selected > hover > ready). */
	static FName ResolveEditHudSkinState(bool bHeld, bool bSelected, bool bHovered);

	/**
	 * ADR 0046 P5-3 (AcHudPanelAppearance.cpp): a HUD element's look from its layout-profile entry, applied on
	 * its frame (HudLayoutRoot) so it never fights the panel's own visibility. Only a HUD element takes one (a
	 * frame that takes HUD layout and is not a window or the Edit HUD toolbar).
	 */
	bool TakesElementAppearance() const;
	/** The player may hide it: every HUD element (Chat and its tab windows too since #8565, behind a question). */
	bool CanHideElement() const;
	/**
	 * It may be scaled: a HUD element without a free resize (the user's Q6(a): Chat keeps its resize), or one whose
	 * resize keeps its scale too (KeepsScaleWithResize: the bars, #2528).
	 */
	bool CanScaleElement() const;
	/** The profile hides it: collapsed outside Edit HUD, a faint placeholder in it. */
	bool IsElementHidden() const { return bElementHidden && CanHideElement(); }
	/** The scale and opacity applied (clamped; 1 where they do not apply). */
	double GetElementScale() const;
	double GetElementOpacity() const;
	/** The profile hides it, it is not revealed for now, and Edit HUD is not showing its placeholder: its frame is collapsed. */
	bool IsElementCollapsed() const;
	/**
	 * #8565: show a hidden element for now, at its own look, without touching its saved entry (hidden Chat while the
	 * player composes a line). Applied at once, so a field inside can take the keyboard on this frame.
	 */
	void SetElementRevealed(bool bRevealed);
	bool IsElementRevealed() const { return bElementRevealed; }
	/** The scale the frame is painted at now (1 until ApplyElementAppearance scaled it). */
	double GetAppliedElementScale() const { return AppliedElementScale; }
	/**
	 * #2402: the options this HUD element offers beside its look (none by default); Edit HUD's element menu shows one
	 * choice stepper each. Only a HUD element (TakesElementAppearance) offers any.
	 */
	virtual void GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const {}
	/**
	 * #2402: the applied choice of option Key: the index of the profile's value among its choices (ignoring case),
	 * 0 (the default) for an absent or unknown value, INDEX_NONE for an option the element does not offer.
	 */
	int32 GetElementOptionChoice(const FString& Key) const;
	/**
	 * #8743: option Key takes Value (empty: the default) on this panel now, as the profile's would after a reload; the
	 * caller records it in the profile itself (UAcUiWindowManager::RecordPanelOption), which a tooling op does not.
	 */
	void SetElementOptionForSession(const FString& Key, const FString& Value);
	/**
	 * The frame's own size in layout units: its resizable size before any shrink docking made this
	 * session (the size a resize set, else the authored one), or its desired size without a resizable root.
	 */
	FVector2D GetDockOwnSize() const;
	/** The centre anchor (normalized) the frame is placed at, if any: a saved place, a drag, a default placement. */
	bool GetSavedLayoutAnchor(FVector2D& OutAnchor) const;
	/**
	 * Where the frame goes when docking does not place it (a guest with no room to dock), on a canvas of
	 * CanvasSize (layout units): the profile's saved place, else its authored slot at a point anchor. False
	 * when neither says (a stretched authored slot).
	 */
	bool ComputeUndockedRect(const FVector2D& CanvasSize, FBox2D& OutRect) const;
	/**
	 * A docked frame's pointer slack: Blocker is its frame and ScreenPosition lies within the slack
	 * along a seam it shares with a docked window, so a sub-pixel gap between the two never counts
	 * as the world (IsPointerOverHud).
	 */
	bool IsDockSeamSlackAt(const UWidget& Blocker, const FVector2D& ScreenPosition) const;
	/**
	 * Room inside the panel's frame that draws nothing and is the world's (IsPointerOverHud does not count it): Chat's
	 * clear room beside its Classic tabs (#7687). None by default.
	 */
	virtual bool IsWorldRoomAt(const FVector2D& ScreenPosition) const { (void)ScreenPosition; return false; }

	/**
	 * True only while both the panel's own state and Unreal's ShowHUD state permit interaction.
	 * The window manager's raise and Escape consult it (ADR 0046 P2).
	 */
	bool IsEffectivelyShown() const;

	/**
	 * ADR 0046 P2 profiles: place the panel from its resolved layout-profile entry, or at its
	 * authored layout when Entry is null (or has no anchor). Geometry-free, so it applies to a
	 * collapsed or not-yet-laid-out panel: the canvas re-anchor runs in the next tick, before
	 * the panel paints. Cancels an uncommitted drag or resize. The window manager calls it on
	 * Present and on every profile activation or generation bump.
	 */
	void ApplyLayoutEntry(const FAcLayoutEntry* Entry);
	/**
	 * ADR 0046 P5-3: take only the entry's look (shown or hidden, scale, opacity; the defaults for null), leaving the
	 * frame where it is. ApplyLayoutEntry takes it too; Edit HUD's element menu applies a look change with it.
	 */
	void ApplyElementLook(const FAcLayoutEntry* Entry);

	/**
	 * The HUD layout is unlocked: the world is in Edit HUD mode (ADR 0046 P5, UAcEditHudDomain), or the
	 * ac.HudLayoutUnlocked diagnostic override says so. HUD elements drag (and Chat resizes) only then.
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Layout")
	bool IsHudLayoutUnlocked() const;
	/** IsHudLayoutUnlocked for World (the panel registry's snapshot, which has no panel to ask). */
	static bool IsHudLayoutUnlockedIn(const UWorld* World);

	/**
	 * The panel's viewport z-orders (AcUiZBands.h) with the layout locked and unlocked;
	 * applies the current mode now. UAcUiWindowManager::Present calls it.
	 */
	void ConfigureHudViewportZOrders(int32 InNormalZOrder, int32 InLayoutEditZOrder);

	/**
	 * ADR 0046 section 6: the window has a search field the ui.window_search action (Ctrl+F by
	 * default) can focus. UAcUiWindowManager::FocusTopmostSearchField asks the open windows
	 * top first. No panel holds the keyboard by itself: a window keeps it only through a
	 * Confirmation claim (UAcUiWindowManager::ClaimKeyboard).
	 *
	 * By default (ADR 0046 P3) the search field is the first shown Search-role kit text field
	 * (UAcUiTextField) in the panel's widget tree (FindSearchField). A window whose search sits
	 * on a page it must show first overrides both (Magic's is on its Spellbook tab).
	 */
	virtual bool HasSearchField() const;
	/**
	 * Put keyboard focus in the search field (switching to the tab that shows it first).
	 * Focus in an editable field is text entry: Enter and Escape hand it back to the game.
	 */
	virtual bool FocusSearchField();

	/**
	 * Input-preprocessor precedence seam. Register only the exact interactive child bounds, never
	 * a full-screen panel canvas. World/Decal preprocessors query this before latching a press so
	 * Slate can route it to the native HUD above them.
	 */
	static void RegisterHudPointerBlocker(UWidget* Blocker);
	static void UnregisterHudPointerBlocker(UWidget* Blocker);
	static bool IsHudPointerBlockerRegistered(const UWidget* Blocker);
	/**
	 * #5387: a control of retail's UI on Original View's retail UI host. Mattekar's HUD, and with it every HUD blocker,
	 * is hidden there, so these count by their own visibility; register only the exact interactive bounds.
	 */
	static void RegisterRetailPointerBlocker(UWidget* Blocker);
	static void UnregisterRetailPointerBlocker(UWidget* Blocker);
	static bool IsPointerOverHud(const FVector2D& ScreenPosition);
	/**
	 * The pointer blockers under ScreenPosition, as IsPointerOverHud counts them: a blocker counts
	 * only while it and the panel that owns it are shown. A closed window collapses at the panel,
	 * so its inner blockers still read visible with their last geometry until the panel ticks,
	 * and a collapsed panel does not tick (ADR 0046 P3).
	 */
	static void FindPointerBlockersAt(const FVector2D& ScreenPosition, TArray<UWidget*>& OutBlockers);
	/** The panel a pointer blocker belongs to: the blocker itself, or the panel it is built in. */
	static const UAcHudPanel* FindBlockerOwner(const UWidget& Blocker);
	/** #8422: the panels (or retail windows) IsPointerOverHud counts at ScreenPosition, named for a log line. */
	static FString DescribePointerBlockersAt(const FVector2D& ScreenPosition);

	//~ Window follow (ADR 0046 P3-27c, #2590; AcHudPanelFollow.cpp). Opt-in: a tab group's window following a
	//~ tab's drag (AcUiTabGroupDrag), placed once its geometry allows. A panel that uses it calls TickWindowFollow
	//~ from its NativeTick and names what the pointer holds (GetFollowGrabOrigin); no other panel is affected.
	/**
	 * Seed the window's place at InScreenPosition (absolute), applied once geometry is ready. One set while tooling
	 * acts (FAcUiToolingLayoutScope, ac_ui drag) is applied for this session only: not recorded in the layout profile.
	 */
	void SetInitialWindowScreenPosition(FVector2D InScreenPosition);
	/** The top-left SetInitialWindowScreenPosition seeded, while it still waits for geometry; false once placed. */
	bool GetPendingWindowScreenPosition(FVector2D& OutScreenPosition) const;
	/**
	 * As SetInitialWindowScreenPosition, for a drag's window released at Pointer (absolute): placed as it was shown
	 * following the drag (GetDragPreviewPlacement), once its grabbed tab has geometry, so a release before its first
	 * layout still lands the grabbed tab under the pointer.
	 */
	void SetInitialDropPointer(FVector2D Pointer);
	/** The frame's top-left and size in absolute (screen) space; false before its first layout. The layout root's by default. */
	virtual bool GetFrameScreenRect(FVector2D& OutOrigin, FVector2D& OutSize) const;
	/**
	 * This window follows a tab's drag, the dragged tab under the pointer: it passes the pointer through and stays
	 * unseen until MoveDragPreview first places it. GrabOffset is where the tab was grabbed from its top-left (absolute).
	 */
	void BeginDragPreview(const FVector2D& GrabOffset);
	/** Show the window with its tab under Pointer (absolute); its place is not recorded. */
	void MoveDragPreview(const FVector2D& Pointer);
	/** Keep following, unseen (the pointer is over a strip, whose insert bar shows instead). */
	void HideDragPreview();
	/** Where a drop at Pointer puts the window's top-left (absolute), as MoveDragPreview places it. */
	FVector2D GetDragPreviewPlacement(const FVector2D& Pointer) const;
	/** The drag ended with the window kept: it takes the pointer again and shows. */
	void EndDragPreview();
	bool IsDragPreview() const { return bDragPreview; }
	/**
	 * This window's main tab is dragged: the window follows as a drag's window does (MoveDragPreview,
	 * HideDragPreview), its dragged tab under the pointer, but keeps the pointer (its tab's button holds the capture)
	 * and shows from the start. GrabOffset is where the tab was grabbed from its top-left (absolute).
	 */
	void BeginWindowDrag(const FVector2D& GrabOffset);
	/** The move ends at Pointer: the window stays where it was shown, the player's move recorded (not tooling's). */
	void EndWindowDrag(const FVector2D& Pointer);
	/** The move ends with the window back where it started, recorded nowhere. */
	void CancelWindowDrag();
	/** The smallest size a resize allows right now; defaults to the minimum passed to SetHudResizableRoot. */
	virtual FVector2D GetEffectiveResizeMinimumSize() const { return ResizeMinimumSize; }

protected:
	/** Window follow: the absolute top-left of what the pointer holds while the window follows (its first tab); none by default. */
	virtual bool GetFollowGrabOrigin(FVector2D& OutOrigin) const { return false; }
	/** Window follow: place a following window or a seeded position once geometry allows (the panel's NativeTick calls it). */
	void TickWindowFollow();

	/** Wrap the primary frame with common hit-testable layout chrome before Slate builds it. */
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeOnMouseCaptureLost(
		const FCaptureLostEvent& CaptureLostEvent) override;

	/**
	 * The first Search-role kit text field in the panel's widget tree that is shown (it, each of
	 * its parents, and the page a widget switcher shows), in tree order; null when the panel is
	 * hidden or has none.
	 */
	UAcUiTextField* FindSearchField() const;

	/**
	 * #2475: ScrollBox's content keeps the bar's room whether or not it scrolls (AcUiTextWrap::ReserveScrollBarRoom,
	 * applied again by every settle pass, so a rebuilt Slate widget keeps it). Only for a list that can switch
	 * between fitting and overflowing as the player uses the window (the issue's decision: not every list). Returns
	 * the room the bar keeps, in layout units (0 before the box has a Slate widget), for a header over the list to
	 * step in by.
	 */
	float KeepScrollBarRoom(UScrollBox& ScrollBox);

	/**
	 * #2427: Cache paints the window's content from Slate's cache while nothing in it changes. A settle pass changes
	 * that content inside a paint (wrap widths, a grid's columns and empty slots), which a cached paint would show a
	 * frame late: a paint with a pass paints Cache's content uncached, in full, and the next paint caches it again.
	 */
	void SettleThroughCache(UInvalidationBox& Cache);

	/**
	 * #2475 S2: a window that sizes part of its layout from its own geometry (a grid's columns or empty slots, a
	 * section's height) does it here, never from the last paint's geometry in NativeTick (a frame late by
	 * construction). The settle pass calls it inside the paint that shows a change, after the wrap pass and before
	 * anything is arranged; FindSettleGeometry gives this paint's geometry. Returns true when it changed the layout
	 * (the pass lays it out again before the paint arranges it).
	 */
	virtual bool NativeSettleMeasure() { return false; }

	/**
	 * Inside NativeSettleMeasure only: the geometry Widget is laid out at in this paint (false when it is not laid out:
	 * collapsed, or outside the panel). The widget is then watched: when it paints at another size with no pass (a
	 * footer line came, a docked window shrank), the next paint runs one, a frame late. A change the window makes
	 * itself asks first (RequestLayoutSettle).
	 */
	bool FindSettleGeometry(const UWidget& Widget, FGeometry& OutGeometry);
	/** The panel's own frame's geometry in this paint, as FindSettleGeometry. */
	bool FindSettleFrameGeometry(FGeometry& OutGeometry);

	/** Native fallback trees use this to register their dedicated layout chrome. */
	void SetHudDragHandle(UWidget* InDragHandle);
	/**
	 * After a panel swaps its kit window frame in or out of its tree: record the frame the tree now holds
	 * (null without one), so title drags and the close control follow the shown chrome.
	 */
	void RefreshWindowFrame() { AdoptWindowFrame(); }
	/** A close control the panel draws itself: the same close as the kit frame's. */
	void RequestWindowClose() { HandleWindowFrameCloseRequested(); }
	/** Native fallback trees may explicitly identify their movable child. Designer assets are
	 *  discovered automatically as the primary child of their full-viewport root canvas. */
	void SetHudLayoutRoot(UWidget* InLayoutRoot);
	/** Opt a panel into persisted resize support. The supplied SizeBox owns its concrete dimensions
	 *  (it may sit inside the frame, #2528: the frame's padding is its chrome); its grip (GetResizeCorner)
	 *  is exposed only while the HUD layout is unlocked. */
	void SetHudResizableRoot(USizeBox* InResizableRoot, FVector2D InMinimumSize);
	/**
	 * #8710: size a resizable panel's height to its content while the player has neither saved nor dragged
	 * a custom size (and no caller directly overrode the size box). Keeps the top edge pinned when anchored
	 * by centre and updates DockOwnSize when docked. Returns true when HudResizableRoot changed now.
	 */
	bool ApplyContentFittedHeight(float DesiredHeight);
	/** True when the player chose a custom size (saved in the layout profile or resized this session). */
	bool HasPlayerResizableSize() const { return bHasPlayerResizableSize; }
	/** #8710: if the player manually resized below the current effective minimum (e.g. collapsed then expanded), grow to fit. */
	bool ClampPlayerHeightToEffectiveMinimum();
	/** #8710: grow a player-sized panel to at least MinHeight (used while stepping out of a 0px squished viewport to measure chrome). */
	bool ClampPlayerHeightToMinimum(float MinHeight);
	/** Place a panel at a viewport screen position using the same persisted relative-anchor contract
	 *  as a layout drag. Returns false until panel and parent geometry are available. With bRecord
	 *  false the place is this panel's alone (a chat tab's window following a drag): nothing is
	 *  recorded in the layout profile. */
	bool SetHudLayoutScreenPosition(FVector2D ScreenPosition, bool bRecord = true);
	/**
	 * Windows such as the world map remain movable/resizable outside global HUD edit mode. The
	 * base answers true for a framed window (a Window or Contextual id, or a framed mod panel):
	 * the HUD lock applies to HUD elements only (ADR 0046 section 5).
	 */
	virtual bool IsLayoutInteractionAlwaysEnabled() const;
	/**
	 * False keeps a resizable panel's size through ac.HudLayoutReset: its authored size is
	 * never captured as the reset default (the Map sizes itself from the viewport on open).
	 */
	virtual bool RestoresResizableSizeOnLayoutReset() const { return true; }
	/**
	 * False: the panel takes no part in the HUD layout (no layout root, grip, placement or pointer
	 * blocker); it paints where it authors itself and passes the pointer through (Notifications).
	 */
	virtual bool TakesHudLayout() const { return true; }
	/** False: the panel shows at once however the HUD comes in with the world a character enters (AcHudVisibility::GetShare). */
	virtual bool ComesInWithWorld() const { return true; }
	/**
	 * #10450: true for a HUD element that is always on screen: nothing in it is laid out or painted again until it
	 * changes. Its widgets must invalidate themselves on a change, or be volatile when they paint what moves every frame.
	 */
	virtual bool PaintsFromCache() const { return false; }
	/** #2402: the profile's option values changed (ApplyElementLook): restyle for GetElementOptionChoice. */
	virtual void OnElementOptionsChanged() {}
	/** #2402: the frame sizes its width to its zone's reserved width for the canvas (the layout check models it so). */
	virtual bool TakesZoneWidth() const { return false; }
	/**
	 * #2528: the size a resize (and a profile's `size`, as read) that asks for Desired leaves the resizable root at,
	 * already clamped to at most Maximum: a slot bar snaps it to whole slots that fit there. Desired by default (Chat,
	 * the windows).
	 */
	virtual FVector2D SnapResizeSize(const FVector2D& Desired, const FVector2D& Maximum) const { return Desired; }
	/** #2528: the corner the injected resize grip sits in (the bottom-right by default); the opposite one stays put. */
	virtual EAcHudResizeCorner GetResizeCorner() const { return EAcHudResizeCorner::BottomRight; }
	/**
	 * #2528: a resizable HUD element that keeps Edit HUD's Size % beside its resize (the bars, the user's call amending
	 * ADR 0046 Q6(a)); false by default, so Chat resizes and takes no scale.
	 */
	virtual bool KeepsScaleWithResize() const { return false; }
	/**
	 * #2660: the grip grows the resizable root on both sides, so the frame's centre stays where it is (the experience
	 * bar, centred at the bottom): a resize is a size only, never a placement (the frame keeps its zone or its saved
	 * `anchor`). False by default: the corner opposite the grip stays (GetResizeCorner).
	 */
	virtual bool ResizesAboutCentre() const { return false; }
	/**
	 * #2660: the layout profile's `size` for the resizable root at Size on a canvas of Canvas layout units: Size by
	 * default; the experience bar stores its width as a share of the canvas's width.
	 */
	virtual FVector2D ToProfileResizableSize(const FVector2D& Size, const FVector2D& Canvas) const { return Size; }
	/**
	 * #2660: a profile entry was applied whose `size` is Saved (zero when the entry has none): true when the panel sizes
	 * its resizable root from it itself (the experience bar's share of the viewport), so the base leaves the root as
	 * it is; false by default (the base applies Saved in layout units, at least the minimum, snapped).
	 */
	virtual bool TakeProfileResizableSize(const FVector2D& Saved) { return false; }
	/**
	 * #2528 S2: whether the resize grip is offered now (Edit HUD still decides whether it shows): true by default; the
	 * spell bar offers it only in spell stance (its combat pane keeps its width).
	 */
	virtual bool IsResizeOffered() const { return true; }
	/**
	 * #2528 S2: a resize has just set the resizable root's size: lay the panel out for it now, before the frame is
	 * placed. True when that moved the chrome around the root (the spell bar's tab arrows go between its row and its
	 * header), or may have at another shape, so the resize measures the frame again to keep its fixed corner; false by
	 * default (the chrome measured at the press holds).
	 */
	virtual bool ReshapeForResize() { return false; }
	/**
	 * A panel that takes no HUD layout (TakesHudLayout false) names the widget whose rect the panel
	 * registry reports (#2209: the world tooltip's plate), so ac_ui list and capture find it. It adds no
	 * layout chrome, placement or pointer blocker.
	 */
	void SetHudReportFrame(UWidget* InFrame) { HudReportFrame = InFrame; }
	/** Notify specialized panels when their title/resize chrome owns Slate capture. */
	virtual void OnHudLayoutPointerCaptureChanged(bool bActive) {}
	/** Synchronously cancel a title/resize capture before a specialized panel hides. */
	void CancelHudLayoutPointerInteraction();
	/** Explicit id for first-party panels; mods may set their own in class defaults. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mattekar|UI|Layout")
	FName HudPanelId;

	/** Optional explicit layout chrome. Hidden and disabled while layout is locked. */
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional), Category = "Mattekar|UI|Layout")
	TObjectPtr<UWidget> HudDragHandle;

private:
	/** Slate-level ShowHUD gate; leaves the panel's own UMG visibility state untouched. */
	EVisibility GetShowHudVisibility() const;
	/** The box that gate is on, which also fades the panel in with the world a character enters. */
	TWeakPtr<SWidget> ShowHudBox;
	/** #10450: the panel's content, painted from Slate's cache while MayPaintFromCache. Weak: its content keeps the panel. */
	TWeakPtr<SAcHudPanelCache> ContentCache;
	/** PaintsFromCache, and nobody is using the panel now or a moment ago. */
	bool MayPaintFromCache();
	double LastUsedSeconds = 0.0;
	bool bIsLookedPast = false;
	void ApplyHudLayoutMode(bool bUnlocked);
	/** Register the frame and drag handle as pointer blockers while shown; drop them otherwise. */
	void UpdateHudPointerBlockers();
	/**
	 * #2316 (review 23: "the drag handle and settings should be two buttons"): inject the Edit HUD name bar into
	 * Overlay, over the frame: `HudDragHandle`, the element's display name on a horn plate (the drag handle, the
	 * move cross on hover), and beside it `HudElementSettings` (the element menu). Both sit just above the frame.
	 */
	void BuildEditHudNameBar(UOverlay& Overlay);
	/** The settings button alone, into Overlay: beside the injected name bar, or over a mod's own handle's frame. */
	void BuildEditHudSettingsButton(UOverlay& Overlay);
	/** A mod's own handle: its settings button's visibility and place (above the frame's top-right corner). */
	void SyncAuthoredHandleSettings();
	/**
	 * Keep the name bar's words (the name, "(hidden)"), its size, and its place with the settings button and a top-right
	 * resize grip in one row (#8721, AcEditHudNameBarPlacement): above the frame where that covers no other element and
	 * no earlier element's row, else below it, beside it, or over its own top edge; a top-right grip above a wider frame
	 * sits at its corner. The settings button shows only while editing an element that takes a look.
	 */
	void SyncEditHudNameBar(const FVector2D& CanvasSize);
	/** #8689: update the Edit HUD name bar and resize grip chrome for the active skin and contrast. */
	void SyncEditHudChromeLook();
	/** #8689: true while Edit HUD's element menu is open on this panel. */
	bool IsEditHudElementSelected() const;
	/**
	 * #2584 (review 29: "the grab handle is partially intersecting with the bar, at lower resolutions its almost
	 * impossible to see"): inject the resize grip into Overlay, a horn plate with the three-stroke glyph in the
	 * GetResizeCorner corner (`HudResizeHandle`). SyncEditHudNameBar sizes and places it.
	 */
	void BuildHudResizeGrip(UOverlay& Overlay);
	/**
	 * #2584: the grip's size (at least the name bar's height, BaseUnits, and never under GAcHudResizeGripMinPixels on
	 * screen at this canvas's scale and the element's Size %), its glyph for that size, and its hover look.
	 */
	float SyncHudResizeGripSize(float BaseUnits);
	void HandleElementSettingsClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void QueueHudViewportZOrder(bool bUnlocked);
	void ApplyHudViewportZOrder(bool bUnlocked);
	void ResolveHudLayoutRoot();
	void CaptureDefaultLayout();
	/**
	 * Place the frame by its saved centre anchor, kept on the canvas. CanvasSize (layout units) stands in for the
	 * canvas's own geometry before its first paint, so a window's first open paints at its saved place (#2535).
	 */
	void ApplyViewportRelativeLayout(const FVector2D& CanvasSize = FVector2D::ZeroVector);
	void RestoreDefaultLayout();
	/**
	 * The profile's size on the resizable root: at least its minimum, snapped (SnapResizeSize); a panel that takes it
	 * itself (TakeProfileResizableSize) is told even when the entry has none.
	 */
	void ApplyProfileResizableSize();
	/** Save the frame's place (and size) to the profile; bDetach also marks it `detached` (ADR 0046 P3). */
	void PersistLayout(bool bDetach = false) const;
	void BindInterfaceAudio();
	bool IsDragHandleHit(const FVector2D& ScreenPosition) const;
	bool IsResizeHandleHit(const FVector2D& ScreenPosition) const;
	/** #2655: lease the cursor role GetLayoutCursorRoleAt gives for the pointer now, or drop the lease (none). */
	void SyncLayoutCursorLease();
	void ReleaseLayoutCursorLease();
	/** A title drag's move to ScreenPosition; bBypassSnap: the bypass modifier is held (IsSnapBypassHeld). */
	bool UpdateDrag(const FVector2D& ScreenPosition, bool bBypassSnap);
	bool UpdateResize(const FVector2D& ScreenPosition);
	/**
	 * Set the resizable root to Size; when the panel reshapes for it (ReshapeForResize), OutChrome becomes the frame's
	 * chrome around it at that shape (measured at LayoutScale), else it is left as it was.
	 */
	void ApplyResizeSize(const FVector2D& Size, float LayoutScale, FVector2D& OutChrome);
	/**
	 * #2528: a resize's start from this frame's geometry: the facts ResolveResizeSize takes (OutFacts, but its press
	 * point), the painted corner that stays put (OutFixedCorner, canvas layout units: the left edge, and the top for a
	 * bottom grip or the bottom for a top one) and the frame's room around the root (OutChrome). False before layout.
	 */
	bool MeasureResizeStart(FAcHudPanelResizeFacts& OutFacts, FVector2D& OutFixedCorner, FVector2D& OutChrome) const;
	/**
	 * ADR 0046 P5-2: a HUD element dropped on its home zone follows its zone again, at every viewport: its slot
	 * goes back to the zone's (ApplyHudZoneDefault) and the profile drops its saved `anchor` (its size kept).
	 */
	void ReturnToHomeZone();
	/** A contextual window (a dock guest) the player has not placed (UAcUiWindowManager::IsPlacedByPlayer). */
	bool IsUnplacedDockGuest() const;
	/**
	 * ADR 0046 P3-17b: a contextual window's title drag shows the host edge a release would re-dock it
	 * to (UAcUiWindowManager::UpdateDockSnapTarget), and remembers the frame for the release.
	 */
	void UpdateDockSnapTarget(const FBox2D& Frame, const FVector2D& Canvas);
	/**
	 * A docked contextual window's title drag holds: its frame, moved with the pointer, would still be in
	 * reach of its host's edge (UAcUiWindowManager::FindDockSnap, DockReach), so it stays docked.
	 */
	bool IsWithinDockHold(const FVector2D& ScreenPosition) const;
	void CancelLayoutDrag();
	void CaptureLayoutInteractionStart(const FVector2D& PressScreenPosition);
	/**
	 * A press on a drag or resize handle becomes a move only once the pointer has travelled the
	 * drag trigger distance from the press; until then nothing moves and nothing is saved, so a
	 * click on a title bar (to raise the window) keeps its placement and writes no profile.
	 */
	bool HasLayoutInteractionMoved(const FVector2D& ScreenPosition);
	/** Put the slot, size, saved anchor and default placement back as the press found them. */
	void RestoreLayoutInteractionStart();
	/** Find the first UAcUiWindowFrame in the widget tree and record it (RebuildWidget, first). */
	void AdoptWindowFrame();
	/**
	 * The frame's close control: the window manager's close (the window's Close hook, else a
	 * collapse). Escape reaches the same close once the window has nothing of its own to dismiss.
	 */
	void HandleWindowFrameCloseRequested();
	/**
	 * ADR 0046 P2 S13: place the frame at the default window position on the next tick, the
	 * CascadeIndex'th step of the cascade (UAcUiWindowManager::ComputeDefaultWindowTopLeft). A live
	 * anchor only: never persisted, and replaced by a profile push or the player's drag.
	 */
	void RequestDefaultPlacement(int32 CascadeIndex);
	/** The frame has a placement this session (a profile entry, a drag, or a default placement). */
	bool HasSessionPlacement() const;
	/** Resolve a requested default placement once the canvas (CanvasSize, layout units) is known. */
	void ResolveDefaultPlacement(const FVector2D& CanvasSize);
	/**
	 * ADR 0046 P4: a zoned HUD panel (AcUiHudZones.h) at its authored place takes its zone's slot for
	 * the canvas (CanvasSize, layout units, as ResolveDefaultPlacement reads it), so the combat cluster
	 * and the chat follow the narrow rule as the viewport changes. Only while the frame is placed
	 * Authored, with no saved anchor and no drag or resize: a saved or dragged place always wins, and
	 * a reset (RestoreDefaultLayout) returns the panel to its zone. Placement only; never saved. A framed
	 * window with no zone keeps its authored point-anchored slot on the canvas instead (#8785).
	 */
	void ApplyHudZoneDefault(const FVector2D& CanvasSize);
	/** The authored point-anchored slot's frame of Size on a canvas of CanvasSize (layout units), unclamped. */
	FBox2D ComputeAuthoredSlotRect(const FVector2D& CanvasSize, const FVector2D& Size) const;
	/**
	 * ADR 0046 P3 docking, before any other placement each tick: docking's place for the frame on a
	 * canvas of CanvasSize (UAcUiWindowManager::ResolveDockedPlacement), or the end of a docked
	 * placement that no longer applies. True while docking places the frame (the other placements
	 * are skipped); a player's drag or resize in progress keeps what it has.
	 */
	bool ResolveDockedPlacement(const FVector2D& CanvasSize);
	/**
	 * Place the frame at Rect (layout units, on a canvas of CanvasSize) for docking: a guest anchored
	 * at its top-right corner, a host at its top-left, sized to Rect (its own size unless docking
	 * shrank it this session). Never clamped and never saved; the own size is kept for the end.
	 */
	void ApplyDockedPlacement(const FBox2D& Rect, bool bGuest, const FVector2D& CanvasSize);
	/** End a docked placement (nothing without one): the frame's own size back, and End's place. */
	void EndDockedPlacement(EAcHudDockEnd End);
	/**
	 * Window Docking off (UAcUiWindowManager::FreeDockGuestsInPlace): a docked frame stays where it is, at its own
	 * size, placed by the player for this session (never saved), so docking no longer moves it. False when docking
	 * does not place it.
	 */
	bool FreeDockedInPlace();
	/**
	 * The size the frame is laid out at from now on, in layout units: its desired size, which a docked placement
	 * starting or ending measures again at once (it changes the frame's size), else its last painted size. A
	 * drag or placement measures by it, so the frame it tests is the frame painted next (#2207).
	 */
	FVector2D GetLaidOutFrameSize() const;
	/** The frame's size changed this frame (a docked placement): measure its desired size again now (#2207). */
	void RemeasureFrame();
	/**
	 * ADR 0046 P5-3: apply the element's look on its frame, after this frame's placement on a canvas of
	 * CanvasSize: collapse it (hidden, not editing) or show it faint (hidden, editing); its render opacity; and
	 * its scale, about the slot's alignment point (the centre for a saved place, the zone's corner for a zoned
	 * one), shifted to stay on the canvas. Changes the widgets only when something changed.
	 */
	void ApplyElementAppearance(const FVector2D& CanvasSize);
	/** The window manager's seam slack for IsDockSeamSlackAt, in the frame's local layout units. */
	void SetDockSeamSlack(TArray<FBox2D> Slack) { DockSeamSlack = MoveTemp(Slack); }
	/**
	 * #2475: Content inside a box whose tick runs TickLayoutSettle: inside the panel's paint, after its NativeTick
	 * (a subclass's included) and before Content is arranged (AcHudPanelSettle.cpp).
	 */
	TSharedRef<SWidget> MakeLayoutSettleBox(const TSharedRef<SWidget>& Content);
	/**
	 * #2475: release last paint's settle seeds, then run a settle pass on Content, laid out in Geometry this paint,
	 * when one is pending (the first paint, a shown panel, RequestLayoutSettle) or the canvas or a resizable frame's
	 * size changed.
	 */
	void TickLayoutSettle(SWidget& Content, const FGeometry& Geometry);
	/** A watched widget painted at another size than its last pass laid it out at (FindSettleGeometry). */
	bool HasSettleWatchMoved();
	/** Record each watched widget's size as this paint lays it out, once the pass is done. */
	void RecordSettleWatches(const SWidget& Content, const FGeometry& Geometry);
	void HandleLayoutSettleVisibilityChanged(ESlateVisibility InVisibility);

	/** #2475's settle state: the blocks the last pass seeded, the opted-in scroll boxes, what the last pass saw. */
	TArray<FAcUiLayoutSettleSeed> LayoutSettleSeeds;
	TArray<TWeakObjectPtr<UScrollBox>> LayoutSettleScrollBoxes;
	/** #2427: the caches a settle pass paints uncached (SettleThroughCache). */
	TArray<TWeakObjectPtr<UInvalidationBox>> LayoutSettleCaches;
	/** #2427: let the settle caches cache (a paint with no pass), or not (a paint with one). */
	void SetLayoutSettleCachesEnabled(bool bEnabled);
	TArray<FAcUiLayoutSettleWatch> LayoutSettleWatches;
	/** Set only while NativeSettleMeasure runs: what FindSettleGeometry lays out, and whether it has this pass. */
	SWidget* LayoutSettleContent = nullptr;
	FGeometry LayoutSettleGeometry;
	bool bLayoutSettleMeasurePrepassed = false;
	FVector2D LayoutSettleCanvas = FVector2D::ZeroVector;
	FVector2D LayoutSettleFrame = FVector2D::ZeroVector;
	bool bLayoutSettlePending = true;
	int32 LayoutSettleCount = 0;
	double LastLayoutSettleSeconds = 0.0;

	UPROPERTY(Transient)
	TObjectPtr<UWidget> HudLayoutRoot;
	UPROPERTY(Transient)
	TObjectPtr<UWidget> HudReportFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> HudResizableRoot;
	UPROPERTY(Transient)
	TObjectPtr<UWidget> HudResizeHandle;
	/** #2584: the grip's plate (its hover look) and the size its glyph was laid out at. */
	UPROPERTY(Transient)
	TObjectPtr<UBorder> HudResizeGripPlate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UWidget> HudResizeGripCanvas = nullptr;
	float HudResizeGripSize = 0.0f;
	/** #8721: GetEditHudRowCanvasRect and GetEditHudGripCanvasRect. */
	FBox2D EditHudRowCanvasRect{ForceInit};
	FBox2D EditHudGripCanvasRect{ForceInit};
	/** #2316: the injected name bar's border and words, and the settings button beside it (and the box that places it). */
	UPROPERTY(Transient)
	TObjectPtr<UBorder> HudDragHandleBorder = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> HudDragHandleText = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> HudElementSettingsBox = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> HudElementSettingsButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiWindowFrame> WindowFrame = nullptr;
	/** The window manager that presented this panel (the frame's close goes through it). */
	TWeakObjectPtr<UAcUiWindowManager> PresentingWindowManager;
	/** A requested default placement's cascade step, or INDEX_NONE. */
	int32 PendingPlacementCascade = INDEX_NONE;
	/** The frame is at its default placement (this step) for a canvas of DefaultPlacementCanvas. */
	int32 DefaultPlacementCascade = INDEX_NONE;
	FVector2D DefaultPlacementCanvas = FVector2D::ZeroVector;
	/** The frame size the default placement was resolved for (later windows cascade against it). */
	FVector2D DefaultPlacementSize = FVector2D::ZeroVector;

	FAnchors DefaultAnchors;
	FMargin DefaultOffsets;
	FVector2D DefaultAlignment = FVector2D::ZeroVector;
	FVector2D DragPointerOffset = FVector2D::ZeroVector;
	FVector2D ResizeStartPointer = FVector2D::ZeroVector;
	FVector2D ResizeStartSize = FVector2D::ZeroVector;
	/** #2528: the resize's facts (MeasureResizeStart), the painted corner that stays put, and the frame's chrome. */
	FAcHudPanelResizeFacts ResizeStartFacts;
	FVector2D ResizeFixedCorner = FVector2D::ZeroVector;
	FVector2D ResizeChrome = FVector2D::ZeroVector;
	FVector2D ResizeMinimumSize = FVector2D::ZeroVector;
	FVector2D DefaultResizableSize = FVector2D::ZeroVector;
	/** #8710: the player set a size (saved in the layout profile or dragged by the grip this session). */
	bool bHasPlayerResizableSize = false;
	/** #8710: the last height ApplyContentFittedHeight applied (0 until it runs). */
	float LastContentFittedHeight = 0.0f;
	FVector2D SavedLayoutAnchor = FVector2D::ZeroVector;
	/** The profile entry's size, applied once the resizable root exists (zero: none). */
	FVector2D ProfileLayoutSize = FVector2D::ZeroVector;
	/** The profile entry's anchor, where a docked placement's Restore returns (bHasProfileLayoutAnchor). */
	FVector2D ProfileLayoutAnchor = FVector2D::ZeroVector;
	bool bHasProfileLayoutAnchor = false;
	bool bSavedDetached = false;
	FVector2D InteractionStartSavedAnchor = FVector2D::ZeroVector;
	FAnchors InteractionStartAnchors;
	FMargin InteractionStartOffsets;
	FVector2D InteractionStartAlignment = FVector2D::ZeroVector;
	FVector2D InteractionStartSize = FVector2D::ZeroVector;
	/** Where the press that started the drag or resize landed, in absolute (desktop) space. */
	FVector2D InteractionPressScreen = FVector2D::ZeroVector;
	int32 InteractionStartPlacementCascade = INDEX_NONE;
	EAcHudPlacementOrigin PlacementOrigin = EAcHudPlacementOrigin::Authored;
	EAcHudPlacementOrigin InteractionStartOrigin = EAcHudPlacementOrigin::Authored;
	/** ADR 0046 P3 docking: the frame's docked place, the canvas it was placed on, and its own size. */
	bool bDockPlaced = false;
	bool bDockGuest = false;
	/** Window Docking off: its host's drag left it here (FreeDockedInPlace), a place for the session only until its own title drag. */
	bool bFreedFromDock = false;
	bool bInteractionStartDockPlaced = false;
	FBox2D DockedRect = FBox2D(ForceInit);
	FVector2D DockedCanvas = FVector2D::ZeroVector;
	/** A contextual window's title drag: where its frame is now, on what canvas (the release re-docks from it). */
	FBox2D DragFrame = FBox2D(ForceInit);
	FVector2D DragCanvas = FVector2D::ZeroVector;
	bool bHasDragFrame = false;
	FVector2D DockOwnSize = FVector2D::ZeroVector;
	TArray<FBox2D> DockSeamSlack;
	bool bLayoutInteractionMoved = false;
	/** The title drag's last move snapped the frame to its home zone (ReturnToHomeZone on release). */
	bool bLastDragSnappedHome = false;
	/** Edit HUD: the frame overlaps another shown HUD element (SetEditHudOverlap). */
	bool bEditHudOverlap = false;
	/** ADR 0046 P5-3: the look the profile entry applied last (ApplyLayoutEntry), as read. */
	bool bElementHidden = false;
	/** #8565: SetElementRevealed; and the canvas size the last tick placed the frame on, to apply it at once. */
	bool bElementRevealed = false;
	FVector2D ElementCanvasSize = FVector2D::ZeroVector;
	double ElementScale = 1.0;
	double ElementOpacity = 1.0;
	/** #2402: the entry's option values as read (its string members of `options`), by key. */
	TMap<FString, FString> ElementOptionValues;
	/** What ApplyElementAppearance applied, so it changes the frame only on a change. */
	bool bElementFrameCollapsed = false;
	ESlateVisibility ElementRestoreVisibility = ESlateVisibility::SelfHitTestInvisible;
	double AppliedElementScale = 1.0;
	float AppliedElementOpacity = 1.0f;
	FVector2D AppliedElementTranslation = FVector2D::ZeroVector;
	FVector2D AppliedElementPivot = FVector2D(0.5, 0.5);
	bool bDefaultAutoSize = false;
	bool bCapturedDefaultLayout = false;
	bool bCapturedDefaultResizableSize = false;
	bool bAppliedSavedLayout = false;
	bool bDraggingLayout = false;
	bool bResizingLayout = false;
	/** #2655: the layout cursor role leased now (0: none), its owner name and the subsystem holding it. */
	uint32 LayoutCursorRole = 0u;
	FName LayoutCursorLeaseOwner;
	TWeakObjectPtr<UMattekarCursorSubsystem> LayoutCursorLeaseSubsystem;
	bool bHasSavedLayoutAnchor = false;
	bool bInteractionStartAutoSize = false;
	bool bInteractionStartHadAnchor = false;
	bool bCapturedInteractionStart = false;
	bool bLastLayoutUnlocked = false;
	/** IsResizeOffered as ApplyHudLayoutMode last applied it. */
	bool bLastResizeOffered = true;
	bool bAppliedLayoutMode = false;
	int32 NormalViewportZOrder = INDEX_NONE;
	int32 LayoutEditViewportZOrder = INDEX_NONE;
	int32 AppliedViewportZOrder = INDEX_NONE;
	bool bViewportZOrderUpdatePending = false;

	//~ Window follow (AcHudPanelFollow.cpp)
	/** Place a drag preview at DragPreviewPointer now; false until its geometry is ready. */
	bool PlaceDragPreview();
	FVector2D InitialWindowScreenPosition = FVector2D::ZeroVector;
	bool bHasInitialWindowScreenPosition = false;
	int32 InitialWindowPositionAttempts = 0;
	/** The initial position is a drag's release point: the window goes where it followed the pointer to. */
	bool bInitialPositionIsDropPointer = false;
	/** The initial position came from a tooling tear-off: it is applied without being recorded. */
	bool bInitialWindowPositionFromTooling = false;
	/** This window follows a tab's drag (BeginDragPreview), and where the tab was grabbed from its top-left. */
	bool bDragPreview = false;
	FVector2D DragPreviewGrabOffset = FVector2D::ZeroVector;
	/** The pointer the preview follows, and it still waits for a placement (geometry) at it. */
	FVector2D DragPreviewPointer = FVector2D::ZeroVector;
	bool bDragPreviewPending = false;
	/** A main tab's drag moves this window: where its frame's top-left was when it started (absolute). */
	bool bHasWindowDragStart = false;
	FVector2D WindowDragStart = FVector2D::ZeroVector;
};
