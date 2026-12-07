#pragma once

#include "AcUiCommand.h"
#include "AcUiHudSnap.h"

#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
class FWidgetPath;
class FSlateApplication;
class SWidget;
class SWindow;
class UAcChatWidget;
class UAcHudPanel;
class UAcPreWorldScreen;
class UAcSettingsWidget;
class UUserWidget;
class UWidget;
class UWorld;

/**
 * ADR 0046 P2 and P3 tooling: ac_ui click and drag. Each op sends one pointer sequence through
 * FSlateApplication at a panel widget's cached geometry, synchronously on the game thread, and
 * proves the real cursor, the OS mouse capture and the cursor clip are exactly as it found them.
 * Two engine paths could move the OS cursor: a reply that asks to (SetMousePos, LockMouseToWidget,
 * high-precision capture), and FSceneViewport::OnMouseMove, which calls SetCursorPos directly, not
 * through a reply, while the viewport hides the cursor for a capture. Both the hover and the final
 * move reach that OnMouseMove when nothing holds capture, so the op refuses on the state itself
 * (bViewportCursorHidden) as well as on the config that leads to it, and on every state in which a
 * reply could reach the OS (FPreconditions). A right press is routed by the op itself and never
 * bubbles past the target's panel: the game viewport above it would take an unhandled one as Mouse
 * Look, with raw input and the OS capture. Not in Shipping builds.
 */
namespace AcUiPointer
{
	/** The OS pointer state an op must leave as it found it (Windows; zero elsewhere). */
	struct FOsPointerState
	{
		bool bValid = false;
		FIntPoint Cursor = FIntPoint::ZeroValue;
		/** This thread's mouse-capture window (::GetCapture), 0 for none. */
		uint64 Capture = 0;
		FIntRect Clip = FIntRect();
		uint64 Foreground = 0;
		/**
		 * When the session last had real input (::GetLastInputInfo): the user's mouse or keys, or
		 * SendInput. ::SetCursorPos, ::ClipCursor and ::SetForegroundWindow do not advance it.
		 */
		uint32 LastInputTick = 0;
	};

	struct FOsPointerDiff
	{
		bool bCursor = false;
		bool bCapture = false;
		bool bClip = false;
		bool bForeground = false;
		/**
		 * Real input reached the session between the reads (#3489): a moved cursor may be the
		 * user's hand, so it is not counted as the op's. Capture, clip and the foreground window
		 * still count: a generic input tick cannot say who raised a window.
		 */
		bool bUserInput = false;

		bool Any() const { return bCursor || bCapture || bClip || bForeground; }
	};

	/** Which parts of the state differ, less what the user's own input explains. Pure. */
	FOsPointerDiff CompareOsPointerState(const FOsPointerState& Before, const FOsPointerState& After);

	/**
	 * Everything an op is refused on, read before any event is sent. Each field is named for
	 * the state that refuses; FindRefusal checks them in declaration order.
	 */
	struct FPreconditions
	{
		bool bUnsupportedPlatform = false;
		bool bNotGameThread = false;
		/** Inside a Slate input event (a console line typed into the game): events would nest. */
		bool bProcessingInput = false;
		/**
		 * A menu (dropdown, context menu) is open: the press would move keyboard focus out of
		 * it, and FMenuStack would then destroy its OS window, so Windows activates another.
		 */
		bool bMenuOpen = false;
		/** Original View owns the pointer through its own preprocessor. */
		bool bOriginalView = false;
		bool bNoGameViewport = false;
		/** A Slate widget holds the mouse: the press would route to it, not the target. */
		bool bMouseCaptured = false;
		/** A button is down: the release would end the user's own press and capture. */
		bool bMouseButtonDown = false;
		/** Raw-input mode holds the OS capture (a camera gesture). */
		bool bHighPrecisionMouse = false;
		bool bDragDropping = false;
		/** The viewport would hide and later restore (move) the cursor around a capture. */
		bool bViewportHidesCursor = false;
		/**
		 * The viewport's cursor is hidden now (FSceneViewport::OnCursorQuery answers None): its
		 * OnMouseMove would put the OS cursor back where it was hidden, on every move we send.
		 * The query also answers None while the game viewport has keyboard focus and the game
		 * hides its cursor; no public API tells the two apart, so both refuse.
		 */
		bool bViewportCursorHidden = false;
		/** The viewport would capture and lock (clip) the mouse on focus. */
		bool bViewportPermanentCapture = false;
		/** A world press or mouse-look is held: moves would start a camera orbit. */
		bool bCameraGesture = false;
		/** The OS pointer state cannot be read (secure desktop, locked session): nothing to prove against. */
		bool bOsStateUnreadable = false;
		/** This thread already holds the OS mouse capture. */
		bool bOsCaptureHeld = false;
		/** The press point is not over a registered HUD blocker: world input would see it. */
		bool bNotOverHud = false;
		/** Slate's hit test at the press point does not reach the target widget. */
		bool bPathMissesTarget = false;
		/** The hit window is not the one that holds the game viewport. */
		bool bPathOutsideGameWindow = false;
	};

	/** The JSON reason of the first failed precondition, or null when none fails. Pure. */
	const TCHAR* FindRefusal(const FPreconditions& Preconditions);

	/**
	 * Run click or drag for PanelId, a known panel id or the PreWorld shell (#2295: a click only),
	 * from validated Params: parse the op's own fields, act at once, and fill OutResult (Json and
	 * StatePanelId). A refusal is a result ({result:"refused", reason}); false with OutError only
	 * for malformed params.
	 */
	bool Execute(UWorld& World, const FString& Action, FName PanelId, const FJsonObject& Params,
		AcUiCommand::FUiActionResult& OutResult, FString& OutError);

#if !UE_BUILD_SHIPPING
	/** The OS pointer state now: read-only Win32 queries (invalid on other platforms). */
	FOsPointerState ReadOsPointerState();

	/**
	 * For an op that sends no pointer event (ac_ui focus, escape): read the OS pointer state again
	 * and report it against Before as click and drag report theirs, os_cursor_unchanged (cursor,
	 * capture and clip) and os {cursor_before, cursor_after, capture_unchanged, clip_unchanged,
	 * foreground_unchanged, ...}, then compare once more when the result settles
	 * (os_settled_unchanged), which catches an effect deferred to a later tick. Reports only.
	 */
	void ReportOsPointerState(const FOsPointerState& Before, AcUiCommand::FUiActionResult& InOutResult);

	/** Refuse a tooling action if platform isolation would disturb a live pointer or a separate Slate cursor. */
	bool CanIsolateSlatePointer(FSlateApplication& Slate, const TCHAR* Operation, FString& OutError);

	/** Deliver a preflighted keyboard focus or Escape action without forwarding its Slate mouse requests. */
	bool RunIsolatedFocus(AcUiCommand::FUiActionResult& OutResult, TFunctionRef<bool()> Run);

	/**
	 * ac_ui scroll for PanelId (a panel, or the PreWorld shell): scroll the nearest scroll box at or above the panel's widget Params.widget so
	 * the widget is centred in it as far as its end allows (to=view, the default) or the box is at its top
	 * (to=start). It sends no pointer event, so a pointer op can then reach a control below the fold. The box
	 * applies the offset on its next tick; the settled result reports offset_after, offset_end and, for
	 * to=view, in_view. Refused (nothing changed):
	 * panel_missing, unsupported_panel, panel_not_visible, widget_missing, widget_not_visible,
	 * not_in_scroll_box. False with OutError only for malformed params.
	 */
	bool ExecuteScroll(UWorld& World, FName PanelId, const FJsonObject& Params,
		AcUiCommand::FUiActionResult& OutResult, FString& OutError);

	enum class EButton : uint8
	{
		Left,
		Right,
	};

	/** What a drag presses (handle=). */
	enum class EHandle : uint8
	{
		/** The drag handle: the title bar, the ':::' grip or a panel's own title strip. A move. */
		Title,
		/** The resize grip: the frame's, or the corner handle injected into an unframed panel. */
		Grip,
		/**
		 * A widget whose own capture gesture runs on the press, the moves and the release; only a
		 * gesture tooling may run (a tab of Chat's strip, ChatTabs/Tab<n>), else widget_drag_unsafe_target.
		 */
		Widget,
	};

	/** One op's own fields, validated (the Execute params). */
	struct FRequest
	{
		bool bDrag = false;
		/** click, and drag handle=widget: the widget's name, qualified through kit composites. */
		FString WidgetName;
		EButton Button = EButton::Left;
		/** click: 1, or 2 for a double click (left only). */
		int32 Count = 1;
		EHandle Handle = EHandle::Title;
		FVector2D DeltaUnits = FVector2D::ZeroVector;
		/** click on PreWorld: press a control that deletes or creates a character or quits (allow_destructive). */
		bool bAllowDestructive = false;
		/**
		 * drag (persist=true): the move is the player's, recorded in the layout profile as a real drag is.
		 * Only a HUD element's title drag while Edit HUD is open (ADR 0046 P5-1), where Done or Cancel then
		 * decides it, so a live check can prove the session writes once and Cancel writes nothing.
		 */
		bool bPersist = false;
		/**
		 * drag (bypass_snap=true, handle=title): every event of the drag holds the Edit HUD snap bypass (Alt),
		 * so a HUD element moves exactly by the delta, as a player holding it would (ADR 0046 P5-2).
		 */
		bool bBypassSnap = false;
	};

	/** Where one op presses, what it must hit, and how it can tell the press landed. */
	struct FPlan
	{
		/** The surface pressed on: a panel, or a shell (the pre-world screen). */
		UUserWidget* Surface = nullptr;
		/** The surface as a panel; null for a shell, which has no frame, drag or resize. */
		UAcHudPanel* Panel = nullptr;
		/** The Slate widget the hit test must reach: the pressed widget, or the handle. */
		TSharedPtr<SWidget> Target;
		/**
		 * Holds the mouse after the press when the press landed: the button, or the panel. Null for a
		 * widget's own gesture, where any widget the gesture chooses may.
		 */
		TSharedPtr<SWidget> Captor;
		/** Right button: the widget the press bubbles up to and no further (the target's panel). */
		TSharedPtr<SWidget> CutAt;
		/** Slate absolute points: the press, then (drag) the steps, the last being the release. */
		TArray<FVector2D> Points;
		EButton Button = EButton::Left;
		int32 Count = 1;
		bool bDrag = false;
		/**
		 * The pressed control is an entry of the open kit menu (UAcUiContextMenu) with no Slate menu over
		 * it: the one press an open menu does not refuse (menu_open).
		 */
		bool bInsideTopmostMenu = false;
		/** Title drag: the frame's expected top-left afterwards, in its canvas's layout units. */
		bool bHasExpected = false;
		FVector2D Expected = FVector2D::ZeroVector;
		/** Grip drag: the resizable root's size before, and after the resize's clamp (layout units). */
		bool bHasExpectedSize = false;
		FVector2D StartSize = FVector2D::ZeroVector;
		FVector2D ExpectedSize = FVector2D::ZeroVector;
		/** FRequest::bPersist, accepted: the events run without the tooling layout scope. */
		bool bPersist = false;
		/** FRequest::bBypassSnap: the drag's events carry the snap bypass modifier. */
		bool bBypassSnap = false;
		/** Title drag of a HUD element in Edit HUD: what Expected snapped to on each axis (ADR 0046 P5-2). */
		bool bHasSnap = false;
		FAcUiHudSnapResult Snap;
	};

	/**
	 * Where Request presses on Panel (shown and in the viewport), or the JSON reason it cannot:
	 * widget_missing, widget_not_visible, not_clickable, right_click_unsafe_target,
	 * widget_drag_unsafe_target, widget_disabled, not_resizable, layout_locked, not_drag_handle or
	 * no_geometry. Reads cached geometry; sends nothing.
	 */
	const TCHAR* PlanRequest(UAcHudPanel& Panel, const FRequest& Request, FPlan& OutPlan);
	/** The steps from Press to Release, the release the last point (a drag's moves between its press and release). */
	void AddDragSteps(const FVector2D& Press, const FVector2D& Release, FPlan& OutPlan);
	/** A click on a speaker's name on Line, one of Chat's log lines (AcUiCommandPointerChat.cpp), or the reason it cannot. */
	const TCHAR* PlanChatSpeakerClick(UAcChatWidget& Chat, const UWidget& Line, const FRequest& Request, FPlan& OutPlan);
	/** A selection drag from Line's text start, one of Chat's log lines (AcUiCommandPointerChat.cpp), or the reason it cannot. */
	const TCHAR* PlanChatLogSelectDrag(UAcChatWidget& Chat, const UWidget& Line, const FRequest& Request, FPlan& OutPlan);

	/**
	 * #2295: where a click presses on the pre-world screen (a shell: its whole tree, no frame), as
	 * PlanRequest plans one on a panel, or the reason it cannot: a drag is unsupported_panel (the
	 * screen does not move), and a control that deletes or creates a character or quits
	 * (UAcPreWorldScreen::IsDestructiveControl) is destructive_control unless the request allows it.
	 */
	const TCHAR* PlanPreWorldRequest(UAcPreWorldScreen& Screen, const FRequest& Request, FPlan& OutPlan);

	/**
	 * ADR 0046 P5-4: the same for the System Menu and its Settings pages (a shell): a drag is unsupported_panel,
	 * and a control that quits, leaves the world, applies the player's settings or answers a layout action yes
	 * (UAcSettingsWidget::IsDestructiveControl) is destructive_control unless the request allows it.
	 */
	const TCHAR* PlanSystemMenuRequest(UAcSettingsWidget& Menu, const FRequest& Request, FPlan& OutPlan);

	/**
	 * The preconditions that depend on where the press lands (not_over_hud, path_misses_target,
	 * path_outside_game_window), from Slate's hit path at the press and the window that holds the
	 * game viewport. Execute reads them with every other precondition.
	 */
	void ReadPressPreconditions(const FPlan& Plan, const FWidgetPath& Path, const SWindow* GameWindow,
		FPreconditions& InOutPreconditions);

	/** What the sequence did, read between its events. */
	struct FDelivery
	{
		/** The captor (any widget, for a widget's gesture) holds the mouse after the (first) press. */
		bool bCapturedAfterPress = false;
		bool bHoveredAtRelease = false;
		/** The (first) release was handled. */
		bool bReleaseHandled = false;
		/** Nothing the op made holds the mouse at the end. */
		bool bCaptorReleased = false;
		/** Right button: a widget between the target and its panel handled the press. */
		bool bPressHandled = false;
		/** Right button: the path at the press reached the panel, so the press was sent. */
		bool bRouted = false;
		/** count=2: the double click, and the release after it, were handled. */
		bool bDoubleClickHandled = false;
		bool bFinalReleaseHandled = false;
		/** A menu opened during the op (a context menu a right press opened). */
		bool bMenuOpened = false;
	};

	/** Locate the hit path at a Slate absolute point (a test's offscreen window). */
	using FLocatePath = TFunction<FWidgetPath(const FVector2D&)>;

	/** Point press; the expected target must precede any other receiving UUserWidget from the hit leaf upward. */
	bool SendPointPress(const FJsonObject& Params, const FVector2D& Screen, const FVector2D& PixelsPerUnit,
		AcUiCommand::FUiActionResult& OutResult, FString& OutError, const FLocatePath& LocatePath = {},
		const TSharedPtr<SWidget>& ExpectedTarget = nullptr);

	/** Point-based hover through preprocessors and Slate, isolated from the desktop cursor. */
	bool SendPointHover(const FVector2D& Screen, bool& bOutHandled, FString& OutError);

	/**
	 * The one injection path, all in this one game-thread call so no real pointer event can
	 * interleave: a synthetic hover at the press, the press (count=2: the press, release and
	 * double click, in the order Windows delivers WM_LBUTTONDBLCLK), the steps (a drag), the
	 * release at the last point, then a synthetic move to the real cursor position (read before the
	 * first event, never set), which is the event Slate synthesizes itself every frame. Each step is
	 * a synthetic move, which skips the input preprocessors and drag detection (so a UMG drag and
	 * drop never starts) and which Slate does not hand to a captor, so the op hands the step to
	 * whatever holds the mouse itself (the panel's drag, Chat's tear-off). No platform window is
	 * passed, so Slate takes no OS capture. Without LocatePath the events go
	 * through the application's own entry points (FSlateApplication::Process*), and a right press
	 * along PressPath; a test passes LocatePath to route every event along its own window instead.
	 * The events run under an FAcUiToolingLayoutScope, so a move, resize or tear-off they make is
	 * never recorded in the layout profile (except Plan.bPersist: an Edit HUD drag the session decides). If they leave keyboard focus on GameViewport,
	 * restore the prior focus before the final move, provided its widget is still visible and
	 * enabled. Focus deliberately taken by another control or prompt is kept. Execute calls it
	 * only once no precondition refuses.
	 */
	FDelivery Inject(const FPlan& Plan, const FWidgetPath& PressPath, const FLocatePath& LocatePath,
		const TSharedPtr<SWidget>& GameViewport = nullptr);
#endif
}
