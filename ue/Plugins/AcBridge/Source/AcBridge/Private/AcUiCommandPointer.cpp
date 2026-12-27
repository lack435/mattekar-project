#include "AcUiCommandPointer.h"

#include "AcEditHudDomain.h"

#include "AcBridgeLog.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

const TCHAR* AcUiPointer::FindRefusal(const FPreconditions& P)
{
	struct FCheck
	{
		bool bFails;
		const TCHAR* Reason;
	};
	const FCheck Checks[] = {
		{P.bUnsupportedPlatform, TEXT("unsupported_platform")},
		{P.bNotGameThread, TEXT("not_game_thread")},
		{P.bProcessingInput, TEXT("processing_input")},
		{P.bMenuOpen, TEXT("menu_open")},
		{P.bOriginalView, TEXT("original_view")},
		{P.bNoGameViewport, TEXT("no_game_viewport")},
		{P.bMouseCaptured, TEXT("mouse_captured")},
		{P.bMouseButtonDown, TEXT("mouse_button_down")},
		{P.bHighPrecisionMouse, TEXT("high_precision_mouse")},
		{P.bDragDropping, TEXT("drag_drop_active")},
		{P.bViewportHidesCursor, TEXT("viewport_hides_cursor")},
		{P.bViewportCursorHidden, TEXT("viewport_cursor_hidden")},
		{P.bViewportPermanentCapture, TEXT("viewport_permanent_capture")},
		{P.bCameraGesture, TEXT("camera_gesture_active")},
		{P.bOsStateUnreadable, TEXT("os_state_unreadable")},
		{P.bOsCaptureHeld, TEXT("os_capture_held")},
		{P.bNotOverHud, TEXT("not_over_hud")},
		{P.bPathMissesTarget, TEXT("path_misses_target")},
		{P.bPathOutsideGameWindow, TEXT("path_outside_game_window")},
	};
	for (const FCheck& Check : Checks)
	{
		if (Check.bFails)
		{
			return Check.Reason;
		}
	}
	return nullptr;
}

AcUiPointer::FOsPointerDiff AcUiPointer::CompareOsPointerState(const FOsPointerState& Before,
	const FOsPointerState& After)
{
	FOsPointerDiff Diff;
	Diff.bUserInput = Before.LastInputTick != After.LastInputTick;
	Diff.bCursor = !Diff.bUserInput && Before.Cursor != After.Cursor;
	Diff.bCapture = Before.Capture != After.Capture;
	Diff.bClip = Before.Clip != After.Clip;
	Diff.bForeground = Before.Foreground != After.Foreground;
	return Diff;
}

#if !UE_BUILD_SHIPPING

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcActionBar.h"
#include "AcChat.h"
#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "AcLegacyViewDomain.h"
#include "AcPreWorldScreen.h"
#include "AcLobbyScreen.h"
#include "AcSettingsWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiScrollIntoView.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarMapSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Containers/Ticker.h"
#include "Components/Button.h"
#include "Components/PanelWidget.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/WidgetPath.h"
#include "Misc/ScopeExit.h"
#include "Slate/SObjectWidget.h"
#include "Slate/SceneViewport.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

/** Read-only Win32 queries; the only write is the capture release in RestoreOsPointerState. */
AcUiPointer::FOsPointerState AcUiPointer::ReadOsPointerState()
{
	FOsPointerState State;
#if PLATFORM_WINDOWS
	POINT Cursor = {};
	RECT Clip = {};
	LASTINPUTINFO LastInput = {};
	LastInput.cbSize = sizeof(LastInput);
	State.bValid = ::GetCursorPos(&Cursor) != 0 && ::GetClipCursor(&Clip) != 0 &&
		::GetLastInputInfo(&LastInput) != 0;
	State.LastInputTick = LastInput.dwTime;
	State.Cursor = FIntPoint(Cursor.x, Cursor.y);
	State.Clip = FIntRect(Clip.left, Clip.top, Clip.right, Clip.bottom);
	State.Capture = static_cast<uint64>(reinterpret_cast<UPTRINT>(::GetCapture()));
	State.Foreground = static_cast<uint64>(reinterpret_cast<UPTRINT>(::GetForegroundWindow()));
#endif
	return State;
}

namespace
{
	/** Layout units a drag may ask for on either axis. */
	constexpr double GAcUiMaxDragUnits = 10000.0;
	/** Synthetic moves between a drag's press and release (the release carries the drop point). */
	constexpr int32 GAcUiDragSteps = 4;

	/**
	 * Undo a capture this thread took during the op: ::ReleaseCapture only ever releases the
	 * calling thread's, so it cannot touch another app. Everything else is reported only. A clip
	 * is system-global and nothing on this op's path can set one (no reply here asks to lock the
	 * mouse), so a changed clip is almost surely another app's, and putting ours back would both
	 * clobber it and itself be a cursor-clip call. The cursor and the foreground window are never
	 * moved or raised either.
	 */
	TArray<FString> RestoreOsPointerState(const AcUiPointer::FOsPointerState& Before,
		const AcUiPointer::FOsPointerDiff& Diff)
	{
		TArray<FString> Restored;
#if PLATFORM_WINDOWS
		if (Diff.bCapture && Before.Capture == 0 && ::ReleaseCapture() != 0)
		{
			Restored.Add(TEXT("capture"));
		}
#endif
		return Restored;
	}

	TArray<TSharedPtr<FJsonValue>> UiPointJson(const FIntPoint& Point)
	{
		return {MakeShared<FJsonValueNumber>(Point.X), MakeShared<FJsonValueNumber>(Point.Y)};
	}

	/** Whole pixels, or layout units to a tenth (printed as such; the writer would print 17 digits). */
	TArray<TSharedPtr<FJsonValue>> UiPointJson(const FVector2D& Point, bool bTenths = false)
	{
		if (!bTenths)
		{
			return UiPointJson(FIntPoint(FMath::RoundToInt(Point.X), FMath::RoundToInt(Point.Y)));
		}
		return {MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%.1f"), Point.X)),
			MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%.1f"), Point.Y))};
	}

	/**
	 * The widget a click or a widget drag presses, and every composite it was reached through, or
	 * the reason it cannot be pressed (widget_missing, widget_not_visible).
	 */
	const TCHAR* ResolveUiPressWidget(UUserWidget& Surface, const FString& WidgetName, UWidget*& OutWidget,
		TArray<UWidget*>& OutChain)
	{
		// A tree widget (MagicNext), the window frame's own control (WindowClose, Tab0, ...), or a
		// composite's control by its qualified name (MagicEffectFilter/Tab2; IAcUiKitChrome). A shell
		// (the pre-world screen) has no frame.
		OutChain.Reset();
		const UAcHudPanel* Panel = Cast<UAcHudPanel>(&Surface);
		OutWidget = Surface.WidgetTree != nullptr ? AcUiKitChrome::Resolve(*Surface.WidgetTree,
			Panel != nullptr ? Panel->GetWindowFrame() : nullptr, WidgetName, &OutChain) : nullptr;
		if (OutWidget == nullptr)
		{
			return TEXT("widget_missing");
		}
		// A composite's control is shown only while the composite is (its own parent is none).
		OutChain.Add(OutWidget);
		for (const UWidget* Link : OutChain)
		{
			for (const UWidget* Each = Link; Each != nullptr; Each = Each->GetParent())
			{
				if (!Each->IsVisible())
				{
					return TEXT("widget_not_visible");
				}
			}
		}
		return nullptr;
	}

	const TCHAR* FindUiDisabledLink(const TArray<UWidget*>& Chain)
	{
		for (const UWidget* Link : Chain)
		{
			for (const UWidget* Each = Link; Each != nullptr; Each = Each->GetParent())
			{
				if (!Each->GetIsEnabled())
				{
					return TEXT("widget_disabled");
				}
			}
		}
		return nullptr;
	}

	/** Aim the press at Widget's cached centre; the widget is also the captor a click expects. */
	const TCHAR* AimUiPressAtCentre(const UWidget& Widget, AcUiPointer::FPlan& OutPlan)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		const FVector2D Size = FVector2D(Geometry.GetLocalSize());
		OutPlan.Target = Widget.GetCachedWidget();
		if (!OutPlan.Target.IsValid() || Size.X <= 0.0 || Size.Y <= 0.0)
		{
			return TEXT("no_geometry");
		}
		OutPlan.Captor = OutPlan.Target;
		if (const UAcUiButton* Button = Cast<UAcUiButton>(&Widget))
		{
			// A kit button may sit in a box of its own (a Classic title-bar control's square): its Slate button holds the mouse.
			if (const TSharedPtr<SWidget> Pressable = Button->GetSlateButton())
			{
				OutPlan.Captor = Pressable;
			}
		}
		OutPlan.Points.Add(FVector2D(Geometry.LocalToAbsolute(Size * 0.5)));
		return nullptr;
	}

	/** The steps from the press to the release; the release is the last point. */
	void AddUiDragSteps(const FVector2D& Press, const FVector2D& Release, AcUiPointer::FPlan& OutPlan)
	{
		OutPlan.Points.Reset();
		for (int32 Step = 0; Step <= GAcUiDragSteps; ++Step)
		{
			OutPlan.Points.Add(FMath::Lerp(Press, Release, static_cast<double>(Step) / GAcUiDragSteps));
		}
	}

	/** The surface's click target (a panel's, or a shell's), or the reason it cannot be pressed. */
	const TCHAR* PlanUiClick(UUserWidget& Surface, const AcUiPointer::FRequest& Request, AcUiPointer::FPlan& OutPlan)
	{
		if (UAcChatWidget* Chat = Cast<UAcChatWidget>(&Surface))
		{
			if (const UWidget* Line = Chat->FindLogLine(Request.WidgetName))
			{
				return AcUiPointer::PlanChatSpeakerClick(*Chat, *Line, Request, OutPlan);
			}
		}
		UWidget* Widget = nullptr;
		TArray<UWidget*> Chain;
		if (const TCHAR* Refusal = ResolveUiPressWidget(Surface, Request.WidgetName, Widget, Chain))
		{
			return Refusal;
		}
		// A widget that passes the pointer through (a column header) takes no click of either button.
		if (Widget->GetVisibility() == ESlateVisibility::HitTestInvisible)
		{
			return TEXT("not_clickable");
		}
		// A left click proves it landed by the button's capture: a button (or a kit check box) that
		// clicks on the release it captured for. A press-click or precise-tap control never captures,
		// so a press that missed it could not be told apart.
		const UButton* Button = Cast<UButton>(Widget);
		const UAcUiCheckBox* CheckBox = Cast<UAcUiCheckBox>(Widget);
		const EButtonClickMethod::Type ClickMethod = Button != nullptr ? Button->GetClickMethod()
			: CheckBox != nullptr ? CheckBox->GetClickMethod() : EButtonClickMethod::PreciseClick;
		if (Request.Button == AcUiPointer::EButton::Left &&
			ClickMethod != EButtonClickMethod::DownAndUp && ClickMethod != EButtonClickMethod::MouseUp)
		{
			return TEXT("not_clickable");
		}
		// The op applies each widget's reply to a right press itself, and a handler may capture the
		// mouse, take focus, or open a popup before it returns (the map surface pans), which the OS
		// checks afterwards cannot undo. So a right click goes only to a kit control: a button, tab,
		// segment, list row or check box, whose Slate widget ignores the right button, or an item slot,
		// whose right press opens its window's kit menu (never focused, no capture; ADR 0046 P3-20d).
		const bool bKitButton = Widget->IsA<UAcUiButton>() || Widget->IsA<UAcUiKitButton>() ||
			Widget->IsA<UAcUiListRow>() || CheckBox != nullptr || Widget->IsA<UAcUiItemSlot>();
		if (Request.Button == AcUiPointer::EButton::Right && !bKitButton)
		{
			return TEXT("right_click_unsafe_target");
		}
		if (const TCHAR* Refusal = FindUiDisabledLink(Chain))
		{
			return Refusal;
		}
		// An entry of the open kit menu is the one press an open menu allows (ReadPreconditions).
		OutPlan.bInsideTopmostMenu = Chain.ContainsByPredicate([](const UWidget* Link)
		{
			const UAcUiContextMenu* Menu = Cast<UAcUiContextMenu>(Link);
			return Menu != nullptr && Menu->IsTopmost();
		});
		// A right press is routed no further up than the target itself, so no ancestor (a scroll
		// box, the panel) acts on it; a left click is Slate's own routing, cut at the panel (or shell).
		OutPlan.CutAt = Request.Button == AcUiPointer::EButton::Right ? Widget->GetCachedWidget()
			: Surface.GetCachedWidget();
		return AimUiPressAtCentre(*Widget, OutPlan);
	}

	/** The panel's drag handle press and release, or the reason it cannot be dragged. */
	const TCHAR* PlanUiTitleDrag(UAcHudPanel& Panel, const FVector2D& DeltaUnits, bool bBypassSnap,
		AcUiPointer::FPlan& OutPlan)
	{
		if (!Panel.IsHudLayoutUnlocked() && !Panel.GetHudPanelDiagnostics().bAlwaysMovable)
		{
			return TEXT("layout_locked");
		}
		FVector2D Press = FVector2D::ZeroVector;
		float Scale = 0.0f;
		OutPlan.Captor = Panel.GetCachedWidget();
		if (!Panel.FindLayoutDragPoint(Press, OutPlan.Target, Scale) || !OutPlan.Captor.IsValid())
		{
			return TEXT("no_geometry");
		}
		if (!Panel.IsLayoutDragHandleHit(Press))
		{
			return TEXT("not_drag_handle");
		}
		const FVector2D Release = Press + DeltaUnits * Scale;
		AddUiDragSteps(Press, Release, OutPlan);
		// UpdateDrag's clamp: the frame's top-left stays inside its canvas, and a HUD element in Edit HUD snaps
		// (ADR 0046 P5-2) unless the drag holds the bypass. A drag moves only once the pointer travels the drag
		// distance, and the steps travel furthest at the release.
		OutPlan.bBypassSnap = bBypassSnap;
		const FAcHudPanelLayoutFacts Facts = Panel.MeasureLayoutFacts();
		if (Facts.bHasLiveRect)
		{
			OutPlan.bHasExpected = true;
			if (!UAcHudPanel::HasTravelledLayoutDragDistance(Press, Release))
			{
				OutPlan.Expected = Facts.LiveRectLocal.Min;
			}
			else
			{
				// The size the drag clamps by: a docked frame the drag takes gets its own size back first
				// (UAcHudPanel::HasLayoutInteractionMoved), larger than the docked rect painted now.
				const FVector2D Size = Panel.IsDockPlaced() ? Panel.GetDockOwnSize() : Facts.LiveRectLocal.GetSize();
				Panel.ResolveLayoutDragTopLeft(Facts.LiveRectLocal.Min + DeltaUnits, Facts.LiveParentSize, Size,
					bBypassSnap, OutPlan.Snap);
				OutPlan.Expected = OutPlan.Snap.TopLeft;
				OutPlan.bHasSnap = Panel.IsEditHudSnapping();
			}
		}
		return nullptr;
	}

	/**
	 * The panel's resize grip press and release, and the size the resize leaves (#2528: its grip's corner, scale and
	 * snap included), or the refusal.
	 */
	const TCHAR* PlanUiGripDrag(UAcHudPanel& Panel, const FVector2D& DeltaUnits, AcUiPointer::FPlan& OutPlan)
	{
		const FAcHudPanelDiagnostics Diagnostics = Panel.GetHudPanelDiagnostics();
		if (!Diagnostics.bResizable)
		{
			return TEXT("not_resizable");
		}
		if (!Panel.IsHudLayoutUnlocked() && !Diagnostics.bAlwaysMovable)
		{
			return TEXT("layout_locked");
		}
		FAcHudPanelResizeFacts Facts;
		OutPlan.Captor = Panel.GetCachedWidget();
		if (!Panel.FindLayoutResizePoint(Facts, OutPlan.Target) || !OutPlan.Captor.IsValid())
		{
			return TEXT("no_geometry");
		}
		if (!Panel.IsLayoutResizeHandleHit(Facts.PressScreen))
		{
			return TEXT("not_drag_handle");
		}
		const FVector2D Release = Facts.PressScreen + DeltaUnits * Facts.LayoutScale;
		AddUiDragSteps(Facts.PressScreen, Release, OutPlan);
		// A resize starts only once the pointer travels the drag distance from the press
		// (HasLayoutInteractionMoved), and the steps travel furthest at the release.
		OutPlan.bHasExpectedSize = true;
		OutPlan.StartSize = Facts.StartSize;
		OutPlan.ExpectedSize = !UAcHudPanel::HasTravelledLayoutDragDistance(Facts.PressScreen, Release) ? Facts.StartSize
			: Panel.ResolveResizeSize(Facts, DeltaUnits);
		return nullptr;
	}

	/**
	 * The capture gestures a widget drag may run. Inject opens the inactive-application input gate,
	 * and Slate applies whatever the gesture's handlers reply, so a widget that asks for raw input,
	 * a mouse lock or a cursor move (a spin box, a colour wheel, a mod's LockMouseToWidget or
	 * SetMousePos) could reach the real cursor before anything was checked. Only a gesture read to
	 * reply with a plain widget capture is allowed: a tab of the native Chat's kit strip (ChatTabs,
	 * whose SAcUiTabButton captures as SButton does and keeps that one capture for the whole drag: a tab
	 * out into its own window, into a gap of any chat window's strip, or a window moved by its first tab), not a subclass's. The window that follows
	 * the drag is made mid-gesture, hit-test invisible, and never takes the capture. #2590: the native spell bar's
	 * tab numbers (SpellTabs) the same, while Split mode makes them draggable (a tab into a split window, onto any
	 * window's strip, or a split window moved by its first tab).
	 */
	bool IsUiToolingSafeWidgetDrag(const UAcHudPanel& Panel, const UWidget& Widget)
	{
		const UAcUiKitButton* Tab = Cast<UAcUiKitButton>(&Widget);
		const UAcUiTabStrip* Strip = Tab != nullptr ? Tab->GetStrip() : nullptr;
		if (Strip == nullptr || !Strip->AreTabsDraggable())
		{
			return false;
		}
		return (Panel.GetClass() == UAcChatWidget::StaticClass() && Strip->GetFName() == FName(TEXT("ChatTabs"))) ||
			(Panel.GetClass() == UAcActionBarWidget::StaticClass() && Strip->GetFName() == FName(TEXT("SpellTabs")));
	}

	/**
	 * A widget's own capture gesture (a Chat tab dragged out of its strip): the press at its centre, the
	 * steps and the release DeltaUnits away. Whatever the widget's gesture captures with holds the
	 * mouse, so there is no one captor to expect.
	 */
	const TCHAR* PlanUiWidgetDrag(UAcHudPanel& Panel, const AcUiPointer::FRequest& Request,
		AcUiPointer::FPlan& OutPlan)
	{
		if (UAcChatWidget* Chat = Cast<UAcChatWidget>(&Panel))
		{
			if (const UWidget* Line = Chat->FindLogLine(Request.WidgetName))
			{
				return AcUiPointer::PlanChatLogSelectDrag(*Chat, *Line, Request, OutPlan);
			}
		}
		UWidget* Widget = nullptr;
		TArray<UWidget*> Chain;
		if (const TCHAR* Refusal = ResolveUiPressWidget(Panel, Request.WidgetName, Widget, Chain))
		{
			return Refusal;
		}
		if (!IsUiToolingSafeWidgetDrag(Panel, *Widget))
		{
			return TEXT("widget_drag_unsafe_target");
		}
		if (const TCHAR* Refusal = FindUiDisabledLink(Chain))
		{
			return Refusal;
		}
		if (const TCHAR* Refusal = AimUiPressAtCentre(*Widget, OutPlan))
		{
			return Refusal;
		}
		OutPlan.Captor.Reset();
		const float Scale = Widget->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
		const FVector2D Press = OutPlan.Points[0];
		AddUiDragSteps(Press, Press + Request.DeltaUnits * Scale, OutPlan);
		return nullptr;
	}

	/** The panel that owns the leaf of a hit path, for reporting what a press would reach. */
	TSharedRef<FJsonObject> DescribeHit(const FWidgetPath& Path)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		if (!Path.IsValid())
		{
			Json->SetField(TEXT("widget"), MakeShared<FJsonValueNull>());
			Json->SetField(TEXT("panel"), MakeShared<FJsonValueNull>());
			return Json;
		}
		Json->SetStringField(TEXT("widget"), Path.GetLastWidget()->GetTypeAsString());
		static const FName ObjectWidgetType(TEXT("SObjectWidget"));
		for (int32 Index = Path.Widgets.Num() - 1; Index >= 0; --Index)
		{
			const TSharedRef<SWidget>& Widget = Path.Widgets[Index].Widget;
			if (Widget->GetType() == ObjectWidgetType)
			{
				const FName Id = AcUiPanels::IdForSurface(
					StaticCastSharedRef<SObjectWidget>(Widget)->GetWidgetObject());
				if (!Id.IsNone())
				{
					Json->SetStringField(TEXT("panel"), Id.ToString());
					return Json;
				}
			}
		}
		Json->SetField(TEXT("panel"), MakeShared<FJsonValueNull>());
		return Json;
	}

	/**
	 * Read every precondition; OutPath is the hit test at the press point, and OutOs the OS
	 * pointer state the op must leave as it found it.
	 */
	AcUiPointer::FPreconditions ReadPreconditions(UWorld& World, const AcUiPointer::FPlan& Plan, FWidgetPath& OutPath,
		AcUiPointer::FOsPointerState& OutOs)
	{
		AcUiPointer::FPreconditions P;
		P.bUnsupportedPlatform = !PLATFORM_WINDOWS;
		P.bNotGameThread = !IsInGameThread();
		if (P.bUnsupportedPlatform || P.bNotGameThread || !FSlateApplication::IsInitialized())
		{
			P.bNoGameViewport = true;
			return P;
		}
		FSlateApplication& Slate = FSlateApplication::Get();
		P.bProcessingInput = Slate.IsProcessingInput();
		// Any menu refuses a press, but the open kit menu's own entries (ADR 0046 P3-20d).
		P.bMenuOpen = Slate.AnyMenusVisible() ||
			(UAcUiContextMenu::GetOpenMenu() != nullptr && !Plan.bInsideTopmostMenu);
		const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
		const UAcLegacyViewDomain* Legacy = Bridge != nullptr ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
		const UGameInstance* GameInstance = World.GetGameInstance();
		const UMattekarMapSubsystem* Map = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
		P.bOriginalView = (Legacy && Legacy->GetNativePresentationMode() != EAcLegacyViewMode::Remastered) ||
			(Map && !Map->IsPresentationAllowed());
		UGameViewportClient* Client = World.GetGameViewport();
		const TSharedPtr<SViewport> Viewport = Client != nullptr ? Client->GetGameViewportWidget() : nullptr;
		P.bNoGameViewport = !Viewport.IsValid();
		P.bMouseCaptured = Slate.HasAnyMouseCaptor();
		P.bMouseButtonDown = Slate.GetPressedMouseButtons().Num() > 0;
		P.bHighPrecisionMouse = Slate.IsUsingHighPrecisionMouseMovment();
		P.bDragDropping = Slate.IsDragDropping();
		P.bViewportHidesCursor = Client != nullptr && Client->HideCursorDuringCapture();
		// The config above only leads to the state that moves the cursor; this reads the state.
		// OnCursorQuery answers None first thing while the cursor is hidden for a capture. It
		// also answers None while the viewport has focus and the game hides its cursor, which
		// the private flag cannot be told apart from, so that refuses too (a panel open or
		// focused moves keyboard focus off the viewport).
		FSceneViewport* SceneViewport = Client != nullptr ? Client->GetGameViewport() : nullptr;
		P.bViewportCursorHidden = SceneViewport != nullptr && Viewport.IsValid() &&
			SceneViewport->OnCursorQuery(Viewport->GetCachedGeometry(), FPointerEvent()).GetCursorType() ==
				EMouseCursor::None;
		const EMouseCaptureMode Capture = Client != nullptr ? Client->GetMouseCaptureMode() : EMouseCaptureMode::NoCapture;
		P.bViewportPermanentCapture = Capture == EMouseCaptureMode::CapturePermanently ||
			Capture == EMouseCaptureMode::CapturePermanently_IncludingInitialMouseDown;
		const UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
		P.bCameraGesture = Input != nullptr && (Input->IsCameraOrbitHeld() || Input->IsMouseLook());
		OutOs = AcUiPointer::ReadOsPointerState();
		P.bOsStateUnreadable = !OutOs.bValid;
		P.bOsCaptureHeld = OutOs.Capture != 0;
		OutPath = Slate.LocateWindowUnderMouse(Plan.Points[0], Slate.GetInteractiveTopLevelWindows(), false,
			Slate.GetUserIndexForMouse());
		const TSharedPtr<SWindow> GameWindow = Viewport.IsValid()
			? Slate.FindWidgetWindow(Viewport.ToSharedRef()) : nullptr;
		AcUiPointer::ReadPressPreconditions(Plan, OutPath, GameWindow.Get(), P);
		return P;
	}

	FPointerEvent MakeUiPointerEvent(const FVector2D& Position, const FVector2D& Last, const FKey& Held,
		const FKey& Effecting, bool bAltDown = false)
	{
		// The constructor FSlateApplication::OnMouseDown/Up use, with every modifier up but a drag's snap
		// bypass (left Alt, ADR 0046 P5-2) when asked for.
		TSet<FKey> Pressed;
		if (Held.IsValid())
		{
			Pressed.Add(Held);
		}
		const FModifierKeysState Modifiers(false, false, false, false, bAltDown, false, false, false, false);
		return FPointerEvent(FSlateApplication::Get().GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex,
			Position, Last, Pressed, Effecting, 0.0f, Modifiers);
	}

	/** A synthetic move: the application's (no preprocessors, no drag detection), or along a test's path. */
	void SendUiMove(const FPointerEvent& Event, const AcUiPointer::FLocatePath& LocatePath)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		if (LocatePath)
		{
			Slate.RoutePointerMoveEvent(LocatePath(Event.GetScreenSpacePosition()), Event, true);
			return;
		}
		Slate.ProcessMouseMoveEvent(Event, true);
	}

	void SendUiPress(const FPointerEvent& Event, const AcUiPointer::FLocatePath& LocatePath)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		if (LocatePath)
		{
			Slate.RoutePointerDownEvent(LocatePath(Event.GetScreenSpacePosition()), Event);
			return;
		}
		Slate.ProcessMouseButtonDownEvent(nullptr, Event);
	}

	bool SendUiRelease(const FPointerEvent& Event, const AcUiPointer::FLocatePath& LocatePath)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		if (LocatePath)
		{
			return Slate.RoutePointerUpEvent(LocatePath(Event.GetScreenSpacePosition()), Event).IsEventHandled();
		}
		return Slate.ProcessMouseButtonUpEvent(Event);
	}

	bool SendUiDoubleClick(const FPointerEvent& Event, const AcUiPointer::FLocatePath& LocatePath)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		if (LocatePath)
		{
			return Slate.RoutePointerDoubleClickEvent(LocatePath(Event.GetScreenSpacePosition()), Event).IsEventHandled();
		}
		return Slate.ProcessMouseButtonDoubleClickEvent(nullptr, Event);
	}

	/**
	 * A step of a captured gesture, to its captor alone, as Slate routes a real move while a widget
	 * holds the mouse. Slate drops a synthetic move at the captor (it calls no OnMouseMove), and a
	 * real one would also run the input preprocessors and drag detection (a UMG drag and drop, whose
	 * decorator is an OS window), so the op hands the move to the captor itself; Slate applies the
	 * reply. False when nothing holds the mouse.
	 */
	bool SendUiCaptorMove(const FPointerEvent& Event)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const TSharedPtr<FSlateUser> User = Slate.GetCursorUser();
		const FWidgetPath Path = User.IsValid() ? User->GetCaptorPath(Event.GetPointerIndex(),
			FWeakWidgetPath::EInterruptedPathHandling::ReturnInvalid, &Event) : FWidgetPath();
		if (!Path.IsValid())
		{
			return false;
		}
		FScopedSwitchWorldHack SwitchWorld(Path);
		FPointerEvent Routed = Event;
		Routed.SetEventPath(Path);
		const FArrangedWidget& Captor = Path.Widgets.Last();
		const FReply Reply = Captor.Widget->OnMouseMove(Captor.Geometry, Routed);
		Slate.ProcessReply(Path, Reply, &Path, &Routed, Routed.GetUserIndex());
		return Reply.IsEventHandled();
	}

	/**
	 * Route one right button event along Path as Slate's own routing does, but from the leaf up to
	 * the widget at Cut (the target itself) and no further: a press tunnels its preview from Cut
	 * down to the leaf, then bubbles. Each reply is applied by Slate itself (ProcessReply), which is
	 * why only kit targets, which ignore the right button, are allowed. True when one handled it.
	 */
	bool RouteUiCutButtonEvent(const FWidgetPath& Path, int32 Cut, FPointerEvent Event, bool bPress)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		FScopedSwitchWorldHack SwitchWorld(Path);
		Event.SetEventPath(Path);
		const auto Apply = [&Slate, &Path, &Event](const FReply& Reply)
		{
			Slate.ProcessReply(Path, Reply, &Path, &Event, Event.GetUserIndex());
			return Reply.IsEventHandled();
		};
		if (bPress)
		{
			for (int32 Index = Cut; Index < Path.Widgets.Num(); ++Index)
			{
				const FArrangedWidget& Arranged = Path.Widgets[Index];
				if (Apply(Arranged.Widget->OnPreviewMouseButtonDown(Arranged.Geometry, Event)))
				{
					return true;
				}
			}
		}
		for (int32 Index = Path.Widgets.Num() - 1; Index >= Cut; --Index)
		{
			const FArrangedWidget& Arranged = Path.Widgets[Index];
			if (Apply(bPress ? Arranged.Widget->OnMouseButtonDown(Arranged.Geometry, Event)
				: Arranged.Widget->OnMouseButtonUp(Arranged.Geometry, Event)))
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * A right press and release at the press point, routed by the op along the hit path cut at the
	 * target. In play an unhandled right press bubbles on to the game viewport, which takes it as
	 * Mouse Look with raw input and the OS capture, so it must never get that far.
	 */
	void InjectUiRightClick(const AcUiPointer::FPlan& Plan, const FWidgetPath& PressPath,
		const AcUiPointer::FLocatePath& LocatePath, AcUiPointer::FDelivery& Delivery)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const FVector2D Press = Plan.Points[0];
		const FWidgetPath Path = LocatePath ? LocatePath(Press) : PressPath;
		int32 Cut = INDEX_NONE;
		for (int32 Index = 0; Plan.CutAt.IsValid() && Index < Path.Widgets.Num(); ++Index)
		{
			if (&Path.Widgets[Index].Widget.Get() == Plan.CutAt.Get())
			{
				Cut = Index;
				break;
			}
		}
		if (Cut == INDEX_NONE)
		{
			return;
		}
		Delivery.bRouted = true;
		Delivery.bPressHandled = RouteUiCutButtonEvent(Path, Cut,
			MakeUiPointerEvent(Press, Press, EKeys::RightMouseButton, EKeys::RightMouseButton), true);
		Delivery.bCapturedAfterPress = Slate.HasAnyMouseCaptor();
		Delivery.bHoveredAtRelease = Plan.Target->IsHovered();
		const FPointerEvent Release = MakeUiPointerEvent(Press, Press, EKeys::Invalid, EKeys::RightMouseButton);
		// A widget that took the mouse on the press gets the release alone, as Slate routes it.
		Delivery.bReleaseHandled = Slate.HasAnyMouseCaptor()
			? Slate.RoutePointerUpEvent(Path, Release).IsEventHandled()
			: RouteUiCutButtonEvent(Path, Cut, Release, false);
		Delivery.bCaptorReleased = !Slate.HasAnyMouseCaptor();
	}

	/** Whether the captor the plan expects (any, for a widget's gesture) holds the mouse. */
	bool IsUiCaptorHolding(const AcUiPointer::FPlan& Plan)
	{
		return Plan.Captor.IsValid() ? Plan.Captor->HasMouseCapture() : FSlateApplication::Get().HasAnyMouseCaptor();
	}
}

void AcUiPointer::ReadPressPreconditions(const FPlan& Plan, const FWidgetPath& Path, const SWindow* GameWindow,
	FPreconditions& InOutPreconditions)
{
	InOutPreconditions.bNotOverHud = !UAcHudPanel::IsPointerOverHud(Plan.Points[0]);
	InOutPreconditions.bPathMissesTarget = !Path.IsValid() || !Path.ContainsWidget(Plan.Target.Get());
	InOutPreconditions.bPathOutsideGameWindow = !Path.IsValid() || GameWindow == nullptr ||
		GameWindow != &Path.GetWindow().Get();
}

void AcUiPointer::AddDragSteps(const FVector2D& Press, const FVector2D& Release, FPlan& OutPlan)
{
	AddUiDragSteps(Press, Release, OutPlan);
}

const TCHAR* AcUiPointer::PlanRequest(UAcHudPanel& Panel, const FRequest& Request, FPlan& OutPlan)
{
	OutPlan = FPlan();
	OutPlan.Surface = &Panel;
	OutPlan.Panel = &Panel;
	OutPlan.Button = Request.Button;
	OutPlan.Count = Request.Count;
	OutPlan.bDrag = Request.bDrag;
	if (!Request.bDrag)
	{
		return PlanUiClick(Panel, Request, OutPlan);
	}
	switch (Request.Handle)
	{
	case EHandle::Grip:
		return PlanUiGripDrag(Panel, Request.DeltaUnits, OutPlan);
	case EHandle::Widget:
		return PlanUiWidgetDrag(Panel, Request, OutPlan);
	default:
		return PlanUiTitleDrag(Panel, Request.DeltaUnits, Request.bBypassSnap, OutPlan);
	}
}

/** A shell's press (the pre-world, the lobby, the System Menu): no drag; a destructive control needs allow_destructive. */
template <typename ShellType>
static const TCHAR* PlanUiShellRequest(ShellType& Shell, const AcUiPointer::FRequest& Request,
	AcUiPointer::FPlan& OutPlan)
{
	OutPlan = AcUiPointer::FPlan();
	OutPlan.Surface = &Shell;
	OutPlan.Button = Request.Button;
	OutPlan.Count = Request.Count;
	if (Request.bDrag)
	{
		// No frame to move or resize, and no capture gesture tooling may run there.
		return TEXT("unsupported_panel");
	}
	if (!Request.bAllowDestructive && Shell.WidgetTree != nullptr)
	{
		const UWidget* Widget = AcUiKitChrome::Resolve(*Shell.WidgetTree, nullptr, Request.WidgetName);
		if (Widget != nullptr && Shell.IsDestructiveControl(*Widget))
		{
			return TEXT("destructive_control");
		}
	}
	return PlanUiClick(Shell, Request, OutPlan);
}

const TCHAR* AcUiPointer::PlanPreWorldRequest(UAcPreWorldScreen& Screen, const FRequest& Request, FPlan& OutPlan)
{
	return PlanUiShellRequest(Screen, Request, OutPlan);
}

const TCHAR* AcUiPointer::PlanSystemMenuRequest(UAcSettingsWidget& Menu, const FRequest& Request, FPlan& OutPlan)
{
	return PlanUiShellRequest(Menu, Request, OutPlan);
}

namespace
{
	/** Undo only a synthetic pointer's incidental handoff to the game viewport (#1804). */
	void RestoreUiPointerFocus(uint32 UserIndex, const TSharedPtr<SWidget>& Before,
		const TSharedPtr<SWidget>& GameViewport)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		if (!GameViewport.IsValid() || Before == GameViewport ||
			Slate.GetUserFocusedWidget(UserIndex) != GameViewport || Slate.AnyMenusVisible())
		{
			return;
		}
		if (!Before.IsValid())
		{
			Slate.ClearUserFocus(UserIndex, EFocusCause::SetDirectly);
			return;
		}
		FWidgetPath Path;
		if (!Before->SupportsKeyboardFocus() || !Slate.GeneratePathToWidgetUnchecked(Before.ToSharedRef(), Path))
		{
			return; // The click may have closed or removed the previously focused surface.
		}
		for (int32 Index = 0; Index < Path.Widgets.Num(); ++Index)
		{
			if (!Path.Widgets[Index].Widget->IsEnabled())
			{
				return;
			}
		}
		Slate.SetUserFocus(UserIndex, Path, EFocusCause::SetDirectly);
	}
}

AcUiPointer::FDelivery AcUiPointer::Inject(const FPlan& Plan, const FWidgetPath& PressPath,
	const FLocatePath& LocatePath, const TSharedPtr<SWidget>& GameViewport)
{
	FSlateApplication& Slate = FSlateApplication::Get();
	const uint32 FocusUser = Slate.GetUserIndexForMouse();
	const TSharedPtr<SWidget> FocusBefore = Slate.GetUserFocusedWidget(FocusUser);
	// Tooling never writes the player's layout profile: a drag, resize or tear-off these events
	// make lasts this session only (UAcUiWindowManager::RecordPanelPlacement, RecordPanelDetached).
	// The one exception is an Edit HUD drag asked for with persist=true: the open session holds it, and
	// the player's Done or Cancel decides it.
	TOptional<FAcUiToolingLayoutScope> ToolingLayout;
	if (!Plan.bPersist)
	{
		ToolingLayout.Emplace();
	}
	// While the editor is not the foreground app ProcessReply drops CaptureMouse, so the
	// button could not click and a drag would stay latched. Scoped; no effect when active.
	// The same gate also passes a reply's SetMousePos, LockMouseToWidget and high-precision
	// capture, and it opens exactly while the user works in another app: the preconditions
	// refuse every state that leads to one of those (viewport_hides_cursor,
	// viewport_cursor_hidden, viewport_permanent_capture, high_precision_mouse).
	const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
	Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
	ON_SCOPE_EXIT { Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive); };

	FDelivery Delivery;
	const bool bMenusBefore = Slate.AnyMenusVisible() || UAcUiContextMenu::GetOpenMenu() != nullptr;
	// Slate's cursor position is a cache that the injected events overwrite
	// (FSlateUser::UpdatePointerPosition), so the real position is read before the first one.
	const FVector2D Real = FVector2D(Slate.GetCursorPos());
	const TArray<FVector2D>& Points = Plan.Points;
	const FVector2D Press = Points[0];
	const FKey Left = EKeys::LeftMouseButton;
	// A drag that asked for the snap bypass holds it through the press, the steps and the release.
	const bool bAlt = Plan.bBypassSnap;
	SendUiMove(MakeUiPointerEvent(Press, Press, EKeys::Invalid, EKeys::Invalid), LocatePath);
	if (Plan.Button == EButton::Right)
	{
		InjectUiRightClick(Plan, PressPath, LocatePath, Delivery);
	}
	else
	{
		Delivery.bRouted = true;
		SendUiPress(MakeUiPointerEvent(Press, Press, Left, Left, bAlt), LocatePath);
		Delivery.bCapturedAfterPress = IsUiCaptorHolding(Plan);
		for (int32 Index = 1; Index + 1 < Points.Num(); ++Index)
		{
			const FPointerEvent Step = MakeUiPointerEvent(Points[Index], Points[Index - 1], Left, EKeys::Invalid, bAlt);
			SendUiMove(Step, LocatePath);
			SendUiCaptorMove(Step);
		}
		const FVector2D Release = Points.Last();
		const FVector2D BeforeRelease = Points.Num() > 1 ? Points[Points.Num() - 2] : Press;
		Delivery.bHoveredAtRelease = Plan.Captor.IsValid() && Plan.Captor->IsHovered();
		Delivery.bReleaseHandled = SendUiRelease(MakeUiPointerEvent(Release, BeforeRelease, EKeys::Invalid, Left, bAlt),
			LocatePath);
		if (Plan.Count == 2)
		{
			// Windows folds the second press of a fast pair into WM_LBUTTONDBLCLK, after the first
			// release, and Slate routes it to OnMouseButtonDoubleClick; then the second release.
			Delivery.bDoubleClickHandled = SendUiDoubleClick(MakeUiPointerEvent(Release, Release, Left, Left),
				LocatePath);
			Delivery.bFinalReleaseHandled = SendUiRelease(MakeUiPointerEvent(Release, Release, EKeys::Invalid, Left),
				LocatePath);
		}
		Delivery.bCaptorReleased = !IsUiCaptorHolding(Plan);
	}
	Delivery.bMenuOpened = !bMenusBefore && (Slate.AnyMenusVisible() || UAcUiContextMenu::GetOpenMenu() != nullptr);
	RestoreUiPointerFocus(FocusUser, FocusBefore, GameViewport);
	SendUiMove(MakeUiPointerEvent(Real, Real, EKeys::Invalid, EKeys::Invalid), LocatePath);
	return Delivery;
}

namespace
{
	/** The Slate pointer state the op must also leave as it found it. */
	struct FSlatePointerState
	{
		bool bCaptor = false;
		int32 ButtonsDown = 0;
		bool bHighPrecision = false;
		bool bPanelInteraction = false;

		bool operator==(const FSlatePointerState& Other) const
		{
			return bCaptor == Other.bCaptor && ButtonsDown == Other.ButtonsDown &&
				bHighPrecision == Other.bHighPrecision && bPanelInteraction == Other.bPanelInteraction;
		}
	};

	FSlatePointerState ReadSlatePointerState(const AcUiPointer::FPlan& Plan)
	{
		const FSlateApplication& Slate = FSlateApplication::Get();
		FSlatePointerState State;
		State.bCaptor = Slate.HasAnyMouseCaptor();
		State.ButtonsDown = Slate.GetPressedMouseButtons().Num();
		State.bHighPrecision = Slate.IsUsingHighPrecisionMouseMovment();
		State.bPanelInteraction = Plan.Panel != nullptr && Plan.Panel->GetHudPanelDiagnostics().bInteractionActive;
		return State;
	}

	TSharedRef<FJsonObject> OsReportJson(const AcUiPointer::FOsPointerState& Before,
		const AcUiPointer::FOsPointerState& After, const AcUiPointer::FOsPointerDiff& Diff,
		const TArray<FIntPoint>& Injected, const TArray<FString>& Restored)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetBoolField(TEXT("readable"), Before.bValid && After.bValid);
		Json->SetArrayField(TEXT("cursor_before"), UiPointJson(Before.Cursor));
		Json->SetArrayField(TEXT("cursor_after"), UiPointJson(After.Cursor));
		// A hint, not attribution: a move to an injected point would be ours, but the engine's
		// own moves (a hidden cursor put back) land on an earlier stored point, not on one of these.
		Json->SetBoolField(TEXT("cursor_at_injected_point"), Diff.bCursor && Injected.Contains(After.Cursor));
		Json->SetBoolField(TEXT("capture_unchanged"), !Diff.bCapture);
		Json->SetBoolField(TEXT("clip_unchanged"), !Diff.bClip);
		Json->SetBoolField(TEXT("foreground_unchanged"), !Diff.bForeground);
		Json->SetBoolField(TEXT("user_input"), Diff.bUserInput);
		TArray<TSharedPtr<FJsonValue>> RestoredJson;
		for (const FString& Name : Restored)
		{
			RestoredJson.Add(MakeShared<FJsonValueString>(Name));
		}
		Json->SetArrayField(TEXT("restored"), RestoredJson);
		return Json;
	}

	/** Read when the result settles: whether the OS pointer state is still Before's (os_settled_unchanged). */
	TFunction<void(FJsonObject&)> MakeUiOsSettledCheck(const AcUiPointer::FOsPointerState& Before)
	{
		return [Before](FJsonObject& SettledJson)
		{
			const AcUiPointer::FOsPointerState Settled = AcUiPointer::ReadOsPointerState();
			SettledJson.SetBoolField(TEXT("os_settled_unchanged"),
				Before.bValid && Settled.bValid && !AcUiPointer::CompareOsPointerState(Before, Settled).Any());
		};
	}

	TSharedRef<FJsonObject> UiDeliveryJson(const AcUiPointer::FPlan& Plan, const AcUiPointer::FDelivery& Delivery)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetBoolField(TEXT("captured_after_press"), Delivery.bCapturedAfterPress);
		Json->SetBoolField(TEXT("hovered_at_release"), Delivery.bHoveredAtRelease);
		Json->SetBoolField(TEXT("release_handled"), Delivery.bReleaseHandled);
		Json->SetBoolField(TEXT("captor_released"), Delivery.bCaptorReleased);
		if (Plan.Button == AcUiPointer::EButton::Right)
		{
			Json->SetBoolField(TEXT("routed"), Delivery.bRouted);
			Json->SetBoolField(TEXT("press_handled"), Delivery.bPressHandled);
		}
		if (Plan.Count == 2)
		{
			Json->SetBoolField(TEXT("double_click_handled"), Delivery.bDoubleClickHandled);
			Json->SetBoolField(TEXT("final_release_handled"), Delivery.bFinalReleaseHandled);
		}
		Json->SetBoolField(TEXT("menu_opened"), Delivery.bMenuOpened);
		return Json;
	}

	/**
	 * Whether the press landed. A left click is captured by its button and released over it (a
	 * double click also has its double click handled); a drag is captured by its handle (any widget,
	 * for a widget's gesture) and released. A right press need not be handled (a target may ignore
	 * the right button, which delivery reports): it only must have been sent and let go.
	 */
	bool IsUiPlanDelivered(const AcUiPointer::FPlan& Plan, const AcUiPointer::FDelivery& Delivery)
	{
		if (Plan.Button == AcUiPointer::EButton::Right)
		{
			return Delivery.bRouted && Delivery.bCaptorReleased;
		}
		const bool bLanded = Delivery.bCapturedAfterPress && Delivery.bReleaseHandled && Delivery.bCaptorReleased;
		if (Plan.bDrag)
		{
			return bLanded;
		}
		return bLanded && Delivery.bHoveredAtRelease && (Plan.Count < 2 || Delivery.bDoubleClickHandled);
	}

	/**
	 * Refuse, or inject and prove nothing outside Slate changed; fills the outcome fields. An op
	 * that sent events also compares the OS state again when the result settles (OnSettled), so
	 * an effect deferred to a later tick shows up as os_settled_unchanged:false.
	 */
	void RunPointerPlan(UWorld& World, const AcUiPointer::FPlan& Plan, const TCHAR* Verb,
		AcUiCommand::FUiActionResult& OutResult)
	{
		FJsonObject& Json = *OutResult.Json;
		FVector2D Origin = FVector2D::ZeroVector;
		AcUiPanels::GetViewportOriginAbsolute(World, Origin);
		Json.SetArrayField(TEXT("press_px"), UiPointJson(Plan.Points[0] - Origin));
		Json.SetArrayField(TEXT("release_px"), UiPointJson(Plan.Points.Last() - Origin));
		if (Plan.bHasExpected)
		{
			Json.SetArrayField(TEXT("expected_units"), UiPointJson(Plan.Expected, true));
		}
		if (Plan.bHasSnap)
		{
			// ADR 0046 P5-2: what the expected place snapped to on each axis (none with bypass_snap).
			const TSharedRef<FJsonObject> Snap = MakeShared<FJsonObject>();
			Snap->SetStringField(TEXT("x"), AcUiHudSnap::GetTargetName(Plan.Snap.X));
			Snap->SetStringField(TEXT("y"), AcUiHudSnap::GetTargetName(Plan.Snap.Y));
			Json.SetObjectField(TEXT("snap"), Snap);
		}
		if (Plan.bHasExpectedSize)
		{
			Json.SetArrayField(TEXT("start_size_units"), UiPointJson(Plan.StartSize, true));
			Json.SetArrayField(TEXT("expected_size_units"), UiPointJson(Plan.ExpectedSize, true));
		}
		FWidgetPath Path;
		AcUiPointer::FOsPointerState OsBefore;
		const AcUiPointer::FPreconditions Preconditions = ReadPreconditions(World, Plan, Path, OsBefore);
		Json.SetObjectField(TEXT("hit"), DescribeHit(Path));
		if (const TCHAR* Refusal = AcUiPointer::FindRefusal(Preconditions))
		{
			Json.SetStringField(TEXT("result"), TEXT("refused"));
			Json.SetStringField(TEXT("reason"), Refusal);
			return;
		}
		TArray<FIntPoint> Injected;
		for (const FVector2D& Point : Plan.Points)
		{
			Injected.Add(FIntPoint(FMath::RoundToInt(Point.X), FMath::RoundToInt(Point.Y)));
		}
		const FSlatePointerState SlateBefore = ReadSlatePointerState(Plan);
		const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Path, nullptr,
			World.GetGameViewport()->GetGameViewportWidget());
		const AcUiPointer::FOsPointerState OsAfter = AcUiPointer::ReadOsPointerState();
		const FSlatePointerState SlateAfter = ReadSlatePointerState(Plan);

		const AcUiPointer::FOsPointerDiff Diff = AcUiPointer::CompareOsPointerState(OsBefore, OsAfter);
		const TArray<FString> Restored = Diff.Any() ? RestoreOsPointerState(OsBefore, Diff) : TArray<FString>();
		const bool bOsReadable = OsBefore.bValid && OsAfter.bValid;
		const bool bOsUnchanged = bOsReadable && !Diff.bCursor && !Diff.bCapture && !Diff.bClip;
		Json.SetBoolField(TEXT("os_cursor_unchanged"), bOsUnchanged);
		Json.SetObjectField(TEXT("os"), OsReportJson(OsBefore, OsAfter, Diff, Injected, Restored));
		OutResult.OnSettled = MakeUiOsSettledCheck(OsBefore);
		Json.SetBoolField(TEXT("slate_unchanged"), SlateBefore == SlateAfter);
		Json.SetObjectField(TEXT("delivery"), UiDeliveryJson(Plan, Delivery));
		FVector2D Size = FVector2D::ZeroVector;
		if (Plan.bHasExpectedSize && Plan.Panel != nullptr && Plan.Panel->GetResizableSize(Size))
		{
			// The size the resize set, to compare with expected_size_units.
			Json.SetArrayField(TEXT("size_units"), UiPointJson(Size, true));
		}

		const TCHAR* Failure = !bOsReadable ? TEXT("os_state_unreadable")
			: (!bOsUnchanged || Diff.bForeground) ? TEXT("os_state_changed")
			: !(SlateBefore == SlateAfter) ? TEXT("slate_state_changed")
			: !IsUiPlanDelivered(Plan, Delivery) ? TEXT("not_delivered") : nullptr;
		if (Failure == nullptr)
		{
			Json.SetStringField(TEXT("result"), Verb);
			return;
		}
		Json.SetStringField(TEXT("result"), TEXT("failed"));
		Json.SetStringField(TEXT("reason"), Failure);
		UE_LOG(LogAcUi, Error, TEXT("ac_ui %s FAILED reason=%s cursor=(%d,%d)->(%d,%d) capture_changed=%d "
			"clip_changed=%d foreground_changed=%d restored=%s"), *Json.GetStringField(TEXT("op")), Failure,
			OsBefore.Cursor.X, OsBefore.Cursor.Y, OsAfter.Cursor.X, OsAfter.Cursor.Y, Diff.bCapture ? 1 : 0,
			Diff.bClip ? 1 : 0, Diff.bForeground ? 1 : 0, *FString::Join(Restored, TEXT(",")));
	}

	/** A number param in [-Max, Max]; false with the reason when missing or malformed. */
	bool ReadUiDeltaParam(const FJsonObject& Params, const TCHAR* Field, double& OutValue, FString& OutError)
	{
		if (!Params.TryGetNumberField(Field, OutValue) || !FMath::IsFinite(OutValue) ||
			FMath::Abs(OutValue) > GAcUiMaxDragUnits)
		{
			OutError = FString::Printf(TEXT("drag needs %s: a number of layout units from %.0f to %.0f"),
				Field, -GAcUiMaxDragUnits, GAcUiMaxDragUnits);
			return false;
		}
		return true;
	}

	/** The click's own fields: widget, button (left or right) and count (1, or 2 for left). */
	bool ReadUiClickRequest(const FJsonObject& Params, AcUiPointer::FRequest& OutRequest, FString& OutError)
	{
		if (!Params.TryGetStringField(TEXT("widget"), OutRequest.WidgetName) || OutRequest.WidgetName.IsEmpty())
		{
			OutError = TEXT("click needs widget: the name of a widget in the panel's own tree");
			return false;
		}
		FString Button = TEXT("left");
		if (Params.HasField(TEXT("button")) && (!Params.TryGetStringField(TEXT("button"), Button) ||
			(Button != TEXT("left") && Button != TEXT("right"))))
		{
			OutError = TEXT("button must be left or right");
			return false;
		}
		OutRequest.Button = Button == TEXT("right") ? AcUiPointer::EButton::Right : AcUiPointer::EButton::Left;
		double Count = 1.0;
		if (Params.HasField(TEXT("count")) && (!Params.TryGetNumberField(TEXT("count"), Count) ||
			(Count != 1.0 && Count != 2.0)))
		{
			OutError = TEXT("count must be 1 or 2 (a double click)");
			return false;
		}
		OutRequest.Count = static_cast<int32>(Count);
		if (OutRequest.Count == 2 && OutRequest.Button == AcUiPointer::EButton::Right)
		{
			OutError = TEXT("count=2 is a left double click; a right click takes count=1");
			return false;
		}
		const TSharedPtr<FJsonValue> Allow = Params.Values.FindRef(TEXT("allow_destructive"));
		if (Allow.IsValid() && Allow->Type != EJson::Boolean)
		{
			OutError = TEXT("allow_destructive must be true or false");
			return false;
		}
		OutRequest.bAllowDestructive = Allow.IsValid() && Allow->AsBool();
		// ADR 0046 P5-3: a click on the Edit HUD element menu's controls may record its change as the player's.
		const TSharedPtr<FJsonValue> Persist = Params.Values.FindRef(TEXT("persist"));
		if (Persist.IsValid() && Persist->Type != EJson::Boolean)
		{
			OutError = TEXT("persist must be true or false");
			return false;
		}
		OutRequest.bPersist = Persist.IsValid() && Persist->AsBool();
		return true;
	}

	/** The drag's own fields: handle (title, grip or widget, which names its widget), dx and dy. */
	bool ReadUiDragRequest(const FJsonObject& Params, AcUiPointer::FRequest& OutRequest, FString& OutError)
	{
		FString Handle = TEXT("title");
		if (Params.HasField(TEXT("handle")) && (!Params.TryGetStringField(TEXT("handle"), Handle) ||
			(Handle != TEXT("title") && Handle != TEXT("grip") && Handle != TEXT("widget"))))
		{
			OutError = TEXT("handle must be title (the panel's drag handle), grip (its resize grip) or widget "
				"(a widget's own press, moves and release, named by widget)");
			return false;
		}
		OutRequest.Handle = Handle == TEXT("grip") ? AcUiPointer::EHandle::Grip
			: Handle == TEXT("widget") ? AcUiPointer::EHandle::Widget : AcUiPointer::EHandle::Title;
		const bool bHasWidget = Params.HasField(TEXT("widget"));
		if (OutRequest.Handle == AcUiPointer::EHandle::Widget &&
			(!Params.TryGetStringField(TEXT("widget"), OutRequest.WidgetName) || OutRequest.WidgetName.IsEmpty()))
		{
			OutError = TEXT("drag handle=widget needs widget: the name of the widget to press");
			return false;
		}
		if (OutRequest.Handle != AcUiPointer::EHandle::Widget && bHasWidget)
		{
			OutError = TEXT("widget is for drag handle=widget only");
			return false;
		}
		const TSharedPtr<FJsonValue> Persist = Params.Values.FindRef(TEXT("persist"));
		if (Persist.IsValid() && Persist->Type != EJson::Boolean)
		{
			OutError = TEXT("persist must be true or false");
			return false;
		}
		OutRequest.bPersist = Persist.IsValid() && Persist->AsBool();
		if (OutRequest.bPersist && OutRequest.Handle != AcUiPointer::EHandle::Title)
		{
			OutError = TEXT("persist is for a title drag (handle=title) only");
			return false;
		}
		const TSharedPtr<FJsonValue> Bypass = Params.Values.FindRef(TEXT("bypass_snap"));
		if (Bypass.IsValid() && Bypass->Type != EJson::Boolean)
		{
			OutError = TEXT("bypass_snap must be true or false");
			return false;
		}
		OutRequest.bBypassSnap = Bypass.IsValid() && Bypass->AsBool();
		if (OutRequest.bBypassSnap && OutRequest.Handle != AcUiPointer::EHandle::Title)
		{
			OutError = TEXT("bypass_snap is for a title drag (handle=title) only");
			return false;
		}
		return ReadUiDeltaParam(Params, TEXT("dx"), OutRequest.DeltaUnits.X, OutError) &&
			ReadUiDeltaParam(Params, TEXT("dy"), OutRequest.DeltaUnits.Y, OutError);
	}
}

void AcUiPointer::ReportOsPointerState(const FOsPointerState& Before, AcUiCommand::FUiActionResult& InOutResult)
{
	const FOsPointerState After = ReadOsPointerState();
	const FOsPointerDiff Diff = CompareOsPointerState(Before, After);
	FJsonObject& Json = *InOutResult.Json;
	Json.SetBoolField(TEXT("os_cursor_unchanged"),
		Before.bValid && After.bValid && !Diff.bCursor && !Diff.bCapture && !Diff.bClip);
	Json.SetObjectField(TEXT("os"), OsReportJson(Before, After, Diff, TArray<FIntPoint>(), TArray<FString>()));
	InOutResult.OnSettled = MakeUiOsSettledCheck(Before);
}

/** #2190: a left click on the Effects tab's Pin button, whose pin edit a persist=true click records as the player's. */
static bool IsUiPersistablePinClick(FName PanelId, const AcUiPointer::FRequest& Request)
{
	return !Request.bDrag && Request.Button == AcUiPointer::EButton::Left && PanelId == FName(TEXT("Magic")) &&
		Request.WidgetName == TEXT("MagicEffectPin");
}

/** A shell in the viewport and shown (it has no HUD visibility of its own: ShowHUD does not hide it). */
static bool IsUiShellShown(const UUserWidget& Shell)
{
	return Shell.IsInViewport() && Shell.IsVisible();
}

bool AcUiPointer::Execute(UWorld& World, const FString& Action, FName PanelId, const FJsonObject& Params,
	AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	FRequest Request;
	Request.bDrag = Action == TEXT("drag");
	if (!(Request.bDrag ? ReadUiDragRequest(Params, Request, OutError) : ReadUiClickRequest(Params, Request, OutError)))
	{
		return false;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), PanelId.ToString());
	Json->SetStringField(TEXT("op"), Action);
	// What the op moves is placed for this session only (Inject's FAcUiToolingLayoutScope), unless an Edit HUD
	// drag asked to persist (set below once it is accepted).
	Json->SetBoolField(TEXT("persisted"), false);
	if (!Request.bDrag)
	{
		Json->SetStringField(TEXT("widget"), Request.WidgetName);
		Json->SetStringField(TEXT("button"), Request.Button == EButton::Right ? TEXT("right") : TEXT("left"));
		Json->SetNumberField(TEXT("count"), Request.Count);
	}
	else
	{
		Json->SetStringField(TEXT("handle"), Request.Handle == EHandle::Grip ? TEXT("grip")
			: Request.Handle == EHandle::Widget ? TEXT("widget") : TEXT("title"));
		if (Request.Handle == EHandle::Widget)
		{
			Json->SetStringField(TEXT("widget"), Request.WidgetName);
		}
		Json->SetArrayField(TEXT("delta_units"), UiPointJson(Request.DeltaUnits, true));
		Json->SetBoolField(TEXT("bypass_snap"), Request.bBypassSnap);
	}
	OutResult.Json = Json;
	OutResult.StatePanelId = PanelId;
	OutResult.bKeyboardFocus = true;

	UAcHudPanel* Panel = nullptr;
	AcUiPanels::ForEachLivePanel(World, [&Panel, PanelId](UAcHudPanel& Candidate)
	{
		if (Panel == nullptr && Candidate.GetHudPanelId() == PanelId)
		{
			Panel = &Candidate;
		}
	});
	FPlan Plan;
	const TCHAR* Refusal = nullptr;
	if (Panel == nullptr)
	{
		// A shell is a live surface but not a panel with a frame: the pre-world screen takes clicks
		// (#2295), and the System Menu with its Settings pages (ADR 0046 P5-4).
		UUserWidget* Surface = AcUiPanels::FindLiveSurface(World, PanelId);
		UAcPreWorldScreen* PreWorld = Cast<UAcPreWorldScreen>(Surface);
		UAcSettingsWidget* Menu = Cast<UAcSettingsWidget>(Surface);
		UAcLobbyScreen* Lobby = Cast<UAcLobbyScreen>(Surface);
		if (PreWorld != nullptr || Menu != nullptr || Lobby != nullptr)
		{
			if (!Request.bDrag)
			{
				Json->SetBoolField(TEXT("allow_destructive"), Request.bAllowDestructive);
			}
			// A shell's press never records anything as the player's (a Settings toggle edits the draft, which only
			// Apply commits), so persist=true is refused here as on any panel outside Edit HUD.
			Refusal = !IsUiShellShown(*Surface) ? TEXT("panel_not_visible")
				: Request.bPersist ? TEXT("persist_needs_edit_hud")
				: PreWorld != nullptr ? PlanPreWorldRequest(*PreWorld, Request, Plan)
				: Lobby != nullptr ? PlanUiShellRequest(*Lobby, Request, Plan)
				: PlanSystemMenuRequest(*Menu, Request, Plan);
		}
		else
		{
			Refusal = Surface != nullptr ? TEXT("unsupported_panel") : TEXT("panel_missing");
		}
	}
	else if (!Panel->IsInViewport() ||
		!AcHudVisibility::IsEffectivelyVisibleForWorld(Panel->IsVisible(), &World))
	{
		Refusal = TEXT("panel_not_visible");
	}
	else if (Request.bPersist && !(UAcEditHudDomain::IsEditingIn(&World) && (IsUiPersistablePinClick(PanelId, Request) ||
		(!Panel->GetHudPanelDiagnostics().bAlwaysMovable && (Request.bDrag || PanelId == AcUiPanels::EditHudPanelId)))))
	{
		// Only a HUD element's drag, a click in the Edit HUD toolbar's element menu (P5-3), or the Effects tab's Pin
		// button (#2190: the pinned effects are a HUD element's profile entry), only inside an Edit HUD session
		// (which Done or Cancel then decides).
		Refusal = TEXT("persist_needs_edit_hud");
	}
	else
	{
		Refusal = PlanRequest(*Panel, Request, Plan);
		Plan.bPersist = Request.bPersist;
	}
	if (Refusal == nullptr && Plan.bPersist)
	{
		Json->SetBoolField(TEXT("persisted"), true);
	}
	if (Refusal != nullptr)
	{
		Json->SetStringField(TEXT("result"), TEXT("refused"));
		Json->SetStringField(TEXT("reason"), Refusal);
		return true;
	}
	RunPointerPlan(World, Plan, Request.bDrag ? TEXT("dragged") : TEXT("clicked"), OutResult);
	return true;
}

/** A scroll offset in layout units, to a tenth. */
static double UiScrollOffsetJson(float Offset)
{
	return FMath::RoundToDouble(Offset * 10.0) / 10.0;
}

bool AcUiPointer::ExecuteScroll(UWorld& World, FName PanelId, const FJsonObject& Params,
	AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	FString WidgetName;
	if (!Params.TryGetStringField(TEXT("widget"), WidgetName) || WidgetName.IsEmpty())
	{
		OutError = TEXT("scroll needs widget: the name of a widget in the panel's own tree");
		return false;
	}
	FString To = TEXT("view");
	if (Params.HasField(TEXT("to")) && (!Params.TryGetStringField(TEXT("to"), To) ||
		(To != TEXT("view") && To != TEXT("start"))))
	{
		OutError = TEXT("to must be view (scroll the widget into view) or start (scroll its scroll box to the top)");
		return false;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), PanelId.ToString());
	Json->SetStringField(TEXT("op"), TEXT("scroll"));
	Json->SetStringField(TEXT("widget"), WidgetName);
	Json->SetStringField(TEXT("to"), To);
	OutResult.Json = Json;
	OutResult.StatePanelId = PanelId;

	UAcHudPanel* Panel = nullptr;
	AcUiPanels::ForEachLivePanel(World, [&Panel, PanelId](UAcHudPanel& Candidate)
	{
		if (Panel == nullptr && Candidate.GetHudPanelId() == PanelId)
		{
			Panel = &Candidate;
		}
	});
	const TCHAR* Refusal = nullptr;
	UWidget* Widget = nullptr;
	TSharedPtr<SScrollBox> Box;
	// A panel, the pre-world screen (#2295), whose roster and creator pages scroll, or the System Menu,
	// whose Settings pages do (P5-4).
	UUserWidget* Surface = Panel;
	if (Panel == nullptr)
	{
		Surface = AcUiPanels::FindLiveSurface(World, PanelId);
		const bool bShell = Cast<UAcPreWorldScreen>(Surface) != nullptr || Cast<UAcSettingsWidget>(Surface) != nullptr ||
			Cast<UAcLobbyScreen>(Surface) != nullptr;
		Refusal = bShell ? (IsUiShellShown(*Surface) ? nullptr : TEXT("panel_not_visible"))
			: Surface != nullptr ? TEXT("unsupported_panel") : TEXT("panel_missing");
	}
	else if (!Panel->IsInViewport() ||
		!AcHudVisibility::IsEffectivelyVisibleForWorld(Panel->IsVisible(), &World))
	{
		Refusal = TEXT("panel_not_visible");
	}
	if (Refusal == nullptr)
	{
		TArray<UWidget*> Chain;
		Refusal = ResolveUiPressWidget(*Surface, WidgetName, Widget, Chain);
		if (Refusal == nullptr)
		{
			Box = AcUiScrollIntoView::FindScrollBox(Widget->GetCachedWidget(), Surface->GetCachedWidget());
			Refusal = Box.IsValid() ? nullptr : TEXT("not_in_scroll_box");
		}
	}
	if (Refusal != nullptr)
	{
		Json->SetStringField(TEXT("result"), TEXT("refused"));
		Json->SetStringField(TEXT("reason"), Refusal);
		return true;
	}
	// No pointer event: the scroll box's own offset, applied on its next tick (no animation), so the
	// result reads the offset and the widget's place once the settle frames have passed.
	Json->SetNumberField(TEXT("offset_before"), UiScrollOffsetJson(Box->GetScrollOffset()));
	const TSharedPtr<SWidget> Target = Widget->GetCachedWidget();
	const bool bIntoView = To == TEXT("view");
	if (bIntoView)
	{
		// Centred where the box allows: room around the control for what it then shows (a question
		// asked in its place grows downward). Not clamped now: text the box never painted (below the
		// fold) settles its height only once shown, so the end moves, and the box clamps what it shows
		// to its end every tick. Once layout has had its frames (whether the MCP tool or the console,
		// which completes at once, asked), the offset itself is clamped to the end, so a wheel turn
		// afterwards moves the box at once.
		AcUiScrollIntoView::CentreTarget(*Box, Target.ToSharedRef());
		const uint64 ClampFrame = GFrameCounter + static_cast<uint64>(FMath::Max(OutResult.SettleFrames, 2));
		FTSTicker::GetCoreTicker().AddTicker(TEXT("ac_ui scroll clamp"), 0.0f,
			[WeakBox = TWeakPtr<SScrollBox>(Box), ClampFrame](float)
			{
				const TSharedPtr<SScrollBox> ClampBox = WeakBox.Pin();
				if (!ClampBox.IsValid())
				{
					return false;
				}
				if (GFrameCounter < ClampFrame)
				{
					return true;
				}
				AcUiScrollIntoView::ClampToEnd(*ClampBox);
				return false;
			});
	}
	else
	{
		Box->ScrollToStart();
	}
	Json->SetStringField(TEXT("result"), TEXT("scrolled"));
	OutResult.OnSettled = [WeakBox = TWeakPtr<SScrollBox>(Box), WeakTarget = TWeakPtr<SWidget>(Target), bIntoView](
		FJsonObject& SettledJson)
	{
		const TSharedPtr<SScrollBox> SettledBox = WeakBox.Pin();
		const TSharedPtr<SWidget> SettledTarget = WeakTarget.Pin();
		if (!SettledBox.IsValid() || !SettledTarget.IsValid())
		{
			return;
		}
		// What the box shows: its offset, within the end the content now has (read only: the console
		// completes before layout, and the clamp above waits for it).
		const float End = SettledBox->GetScrollOffsetOfEnd();
		SettledJson.SetNumberField(TEXT("offset_after"), UiScrollOffsetJson(FMath::Min(SettledBox->GetScrollOffset(), End)));
		SettledJson.SetNumberField(TEXT("offset_end"), UiScrollOffsetJson(End));
		if (bIntoView)
		{
			// Whole inside the scroll box, to half a pixel: a press at its centre is not clipped.
			const FSlateRect BoxRect = SettledBox->GetTickSpaceGeometry().GetLayoutBoundingRect().ExtendBy(FMargin(0.5f));
			const FSlateRect TargetRect = SettledTarget->GetTickSpaceGeometry().GetLayoutBoundingRect();
			SettledJson.SetBoolField(TEXT("in_view"), TargetRect.GetArea() > 0.0f &&
				FSlateRect::IsRectangleContained(BoxRect, TargetRect));
		}
	};
	return true;
}

#endif // !UE_BUILD_SHIPPING
