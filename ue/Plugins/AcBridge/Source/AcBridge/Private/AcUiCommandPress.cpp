#include "AcUiCommand.h"

#if !UE_BUILD_SHIPPING

#include "AcHudPanel.h"
#include "AcInputActionCatalog.h"
#include "AcRetailWindowSurface.h"
#include "AcScreenshot.h"
#include "AcUiCommandPointer.h"
#include "AcUiPanelRegistry.h"
#include "Blueprint/UserWidget.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Framework/Commands/InputChord.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

// #5387: `ac_ui press x=<units> y=<units> [button=<mouse button>] [count=1|2]`. A button pressed at a point, through
// FSlateApplication::ProcessMouseButtonDownEvent and ProcessMouseButtonUpEvent (the input preprocessors, then the widgets
// under the point), for a surface whose controls have no widget of their own to name: retail's windows on Original
// View's retail UI host draw their buttons into one image. Like wheel, the events carry their own position: the OS
// cursor, its clip and Slate's cursor position stay as they were (os_cursor_unchanged, os_settled_unchanged).
// #5403: `ac_ui hover x=<units> y=<units>`, the pointer moved there with no button held, as the player's move goes: a
// retail window's tooltip starts after its rest. `ac_ui type value=<text> key=<name>`: the text typed, then the named
// key pressed, through Slate's key events to whatever holds the keyboard (a hosted retail box being edited).
// #7392: `press ... frame=<stem>` also writes the composited game viewport (as ac.Screenshot ui) when the result
// settles: with settle_frames=1 that is what the first frame drawn after the press showed (frame_path).

namespace
{
	// The point op still goes through Slate and its input preprocessors, but no reply may reach the desktop.
	class FPointCursor final : public ICursor
	{
	public:
		FVector2D GetPosition() const override { return Position; }
		void SetPosition(int32 X, int32 Y) override { Position = FVector2D(X, Y); }
		void SetType(EMouseCursor::Type InType) override { Type = InType; }
		EMouseCursor::Type GetType() const override { return Type; }
		void GetSize(int32& OutWidth, int32& OutHeight) const override { OutWidth = 0; OutHeight = 0; }
		void Show(bool) override {}
		void Lock(const RECT* const) override {}
		void SetTypeShape(EMouseCursor::Type, void*) override {}
	private:
		FVector2D Position = FVector2D::ZeroVector;
		EMouseCursor::Type Type = EMouseCursor::Default;
	};

	class FScopedPointPlatform final
	{
	public:
		FScopedPointPlatform()
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			Platform = Slate.GetPlatformApplication();
			Position = Slate.GetCursorPos();
			const TSharedRef<FPointCursor> SyntheticCursor = MakeShared<FPointCursor>();
			SyntheticCursor->SetPosition(FMath::RoundToInt(Position.X), FMath::RoundToInt(Position.Y));
			// GenericApplication's capture and high-precision methods are no-ops. Its null window-under-cursor
			// also makes Slate hit-test the event position instead of the unrelated physical cursor position.
			Slate.OverridePlatformApplication(MakeShared<GenericApplication>(SyntheticCursor));
		}

		~FScopedPointPlatform()
		{
			// Finish all temporary pointer state while the platform is still synthetic. A widget may retain
			// capture or a lock even after button-up; neither may leak into Slate's next hardware-cursor tick.
			FSlateApplication& Slate = FSlateApplication::Get();
			Slate.ProcessReply(FWidgetPath(), FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock(),
				nullptr, nullptr, Slate.GetUserIndexForMouse());
			// Reset the platform movement baseline too, then consume capture's deferred cursor query
			// before restoring the real cursor. Neither operation may escape this synthetic scope.
			Slate.SetCursorPos(Position);
			Slate.QueryCursor();
			Slate.OverridePlatformApplication(Platform);
		}
		FScopedPointPlatform(const FScopedPointPlatform&) = delete;
		FScopedPointPlatform& operator=(const FScopedPointPlatform&) = delete;
	private:
		TSharedPtr<GenericApplication> Platform;
		FVector2D Position = FVector2D::ZeroVector;
	};
}

bool AcUiPointer::CanIsolateSlatePointer(FSlateApplication& Slate, const TCHAR* Operation, FString& OutError)
{
	if (!IsInGameThread() || Slate.IsProcessingInput() || Slate.HasAnyMouseCaptor() ||
		Slate.GetPressedMouseButtons().Num() > 0 || Slate.IsUsingHighPrecisionMouseMovment() || Slate.IsDragDropping())
	{
		OutError = FString::Printf(TEXT("%s refuses while another pointer gesture or input dispatch is active"), Operation);
		return false;
	}
	// Slate's public API exposes its cursor position and the platform cursor object.
	// A separate faux cursor at the same coordinates can pass this check. Restoring
	// the platform then replaces that faux cursor with the platform cursor.
	const TSharedPtr<ICursor> PlatformCursor = Slate.GetPlatformCursor();
	if (!PlatformCursor || !FVector2D(Slate.GetCursorPos()).Equals(PlatformCursor->GetPosition(), 0.01))
	{
		OutError = FString::Printf(TEXT("%s refuses while Slate and platform cursor positions differ or no platform cursor exists"), Operation);
		return false;
	}
#if PLATFORM_WINDOWS
	const AcUiPointer::FOsPointerState OsBefore = AcUiPointer::ReadOsPointerState();
	const FPlatformRect Desktop = Slate.GetCachedDisplayMetricsByRef().VirtualDisplayRect;
	if (!OsBefore.bValid || OsBefore.Capture != 0 ||
		OsBefore.Clip != FIntRect(Desktop.Left, Desktop.Top, Desktop.Right, Desktop.Bottom))
	{
		// Do not clear an existing cursor lock when the temporary Slate gesture is cleaned up.
		OutError = FString::Printf(TEXT("%s refuses while the OS pointer is captured, clipped or unreadable"), Operation);
		return false;
	}
#endif
	return true;
}

bool AcUiPointer::RunIsolatedFocus(AcUiCommand::FUiActionResult& OutResult, TFunctionRef<bool()> Run)
{
	const FOsPointerState Before = ReadOsPointerState();
	{
		// Slate processes OnFocusReceived replies, including mouse positioning, capture and lock.
		// Finish their cursor work on the synthetic platform, then report against the real one.
		const FScopedPointPlatform SyntheticPlatform;
		if (!Run())
		{
			return false;
		}
	}
	ReportOsPointerState(Before, OutResult);
	return true;
}

/** The screen point for x, y in layout units, and the start of the op's result. */
static bool ResolveUiPoint(UWorld& World, const FJsonObject& Params, const TCHAR* Op, FAcUiSnapshot& OutSnapshot,
	FVector2D& OutScreen, AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	double X = 0.0;
	double Y = 0.0;
	if (!Params.TryGetNumberField(TEXT("x"), X) || !Params.TryGetNumberField(TEXT("y"), Y))
	{
		OutError = FString::Printf(TEXT("%s needs x and y, in the viewport's layout units (rect_units), as hit takes them"),
			Op);
		return false;
	}
	FVector2D Origin = FVector2D::ZeroVector;
	if (!AcUiPanels::Snapshot(World, OutSnapshot) || !AcUiPanels::GetViewportOriginAbsolute(World, Origin) ||
		OutSnapshot.ViewportUnits.X <= 0.0 || OutSnapshot.ViewportUnits.Y <= 0.0)
	{
		OutError = TEXT("the game viewport has no layout (is the editor minimized?)");
		return false;
	}
	if (X < 0.0 || Y < 0.0 || X > OutSnapshot.ViewportUnits.X || Y > OutSnapshot.ViewportUnits.Y)
	{
		OutError = FString::Printf(TEXT("the point (%g, %g) is outside the viewport's %.1f x %.1f layout units"),
			X, Y, OutSnapshot.ViewportUnits.X, OutSnapshot.ViewportUnits.Y);
		return false;
	}
	const FVector2D PointPx(X * OutSnapshot.ViewportPx.X / OutSnapshot.ViewportUnits.X,
		Y * OutSnapshot.ViewportPx.Y / OutSnapshot.ViewportUnits.Y);
	OutScreen = Origin + PointPx;
	OutResult.Json = MakeShared<FJsonObject>();
	OutResult.Json->SetStringField(TEXT("op"), Op);
	OutResult.Json->SetNumberField(TEXT("x"), X);
	OutResult.Json->SetNumberField(TEXT("y"), Y);
	TArray<TSharedPtr<FJsonValue>> PointPxJson;
	PointPxJson.Add(MakeShared<FJsonValueNumber>(FMath::RoundToInt(PointPx.X)));
	PointPxJson.Add(MakeShared<FJsonValueNumber>(FMath::RoundToInt(PointPx.Y)));
	OutResult.Json->SetArrayField(TEXT("point_px"), PointPxJson);
	OutResult.Json->SetBoolField(TEXT("over_hud"), UAcHudPanel::IsPointerOverHud(OutScreen));
	return true;
}

bool AcUiCommand::ExecutePress(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError)
{
	FAcUiSnapshot Snapshot;
	FVector2D Screen = FVector2D::ZeroVector;
	if (!ResolveUiPoint(World, Params, TEXT("press"), Snapshot, Screen, OutResult, OutError))
	{
		return false;
	}
	TSharedPtr<SWidget> ExpectedTarget;
	if (Params.HasField(TEXT("expected_surface")))
	{
		FString SurfacePath;
		if (!Params.TryGetStringField(TEXT("expected_surface"), SurfacePath) || SurfacePath.IsEmpty())
		{
			OutError = TEXT("expected_surface needs a live UUserWidget object path");
			return false;
		}
		UUserWidget* Surface = FindObject<UUserWidget>(nullptr, *SurfacePath);
		ExpectedTarget = Surface && Surface->GetWorld() == &World ? Surface->GetCachedWidget() : nullptr;
		if (!ExpectedTarget.IsValid())
		{
			OutError = TEXT("expected_surface is unavailable in this game world");
			return false;
		}
		OutResult.Json->SetStringField(TEXT("expected_surface"), SurfacePath);
	}
	FString FrameStem;
	if (Params.HasField(TEXT("frame")))
	{
		if (!Params.TryGetStringField(TEXT("frame"), FrameStem) || FrameStem.IsEmpty())
		{
			OutError = TEXT("frame needs a file stem");
			return false;
		}
		FrameStem = AcScreenshot::SanitizeFileStem(FrameStem);
	}
	const AcUiPointer::FOsPointerState OsBefore = AcUiPointer::ReadOsPointerState();
	if (!AcUiPointer::SendPointPress(Params, Screen,
		FVector2D(Snapshot.ViewportPx.X / Snapshot.ViewportUnits.X, Snapshot.ViewportPx.Y / Snapshot.ViewportUnits.Y),
		OutResult, OutError, {}, ExpectedTarget))
	{
		return false;
	}
	AcUiPointer::ReportOsPointerState(OsBefore, OutResult);
	if (!FrameStem.IsEmpty())
	{
		OutResult.Json->SetNumberField(TEXT("press_frame"), static_cast<double>(GFrameCounter));
		OutResult.OnSettled = [OsSettled = MoveTemp(OutResult.OnSettled), FrameStem](FJsonObject& Json)
		{
			if (OsSettled)
			{
				OsSettled(Json);
			}
			FString Path;
			FString Error;
			if (AcScreenshot::CaptureGameViewport(GEngine != nullptr ? GEngine->GameViewport.Get() : nullptr,
				*AcScreenshot::FindMode(TEXT("ui")), FrameStem, Path, Error))
			{
				Json.SetStringField(TEXT("frame_path"), FPaths::ConvertRelativePathToFull(Path));
			}
			else
			{
				Json.SetStringField(TEXT("frame_error"), Error);
			}
			Json.SetNumberField(TEXT("frame_counter"), static_cast<double>(GFrameCounter));
		};
	}
	return true;
}

static bool IsExpectedPointReceiver(const FWidgetPath& Path, const SWidget& ExpectedTarget)
{
	static const FName ObjectWidgetType(TEXT("SObjectWidget"));
	for (int32 Index = Path.Widgets.Num() - 1; Index >= 0; --Index)
	{
		const TSharedRef<SWidget>& Widget = Path.Widgets[Index].Widget;
		if (&Widget.Get() == &ExpectedTarget)
		{
			return true;
		}
		// A nested UUserWidget (for example the selected window's popup) is
		// a different receiving surface even though the parent is in the path.
		if (Widget->GetType() == ObjectWidgetType)
		{
			return false;
		}
	}
	return false;
}

bool AcUiPointer::SendPointPress(const FJsonObject& Params, const FVector2D& Screen, const FVector2D& PixelsPerUnit,
	AcUiCommand::FUiActionResult& OutResult, FString& OutError, const FLocatePath& LocatePath,
	const TSharedPtr<SWidget>& ExpectedTarget)
{
	FString ButtonName = TEXT("left");
	const bool bValidButton = !Params.HasField(TEXT("button")) || Params.TryGetStringField(TEXT("button"), ButtonName);
	double Count = 1.0;
	const bool bValidCount = !Params.HasField(TEXT("count")) || Params.TryGetNumberField(TEXT("count"), Count);
	double DeltaX = 0.0;
	double DeltaY = 0.0;
	Params.TryGetNumberField(TEXT("dx"), DeltaX);
	Params.TryGetNumberField(TEXT("dy"), DeltaY);
	const FKey Button = ButtonName == TEXT("left") ? EKeys::LeftMouseButton :
		ButtonName == TEXT("right") ? EKeys::RightMouseButton : FKey(FName(*ButtonName));
	if (!bValidButton || !bValidCount ||
		(Button != EKeys::LeftMouseButton && Button != EKeys::RightMouseButton &&
			!AcInputActionCatalog::IsAuxiliaryMouseButton(Button)) ||
		(Count != 1.0 && Count != 2.0) ||
		(Count == 2.0 && (Button != EKeys::LeftMouseButton || DeltaX != 0.0 || DeltaY != 0.0)))
	{
		OutError = TEXT("press needs left, right, MiddleMouseButton, ThumbMouseButton or ThumbMouseButton2; ")
			TEXT("count must be 1 or 2, and a double click must be left and cannot drag");
		return false;
	}
	const TSharedRef<FJsonObject> Json = OutResult.Json.ToSharedRef();
	FSlateApplication& Slate = FSlateApplication::Get();
	if (!CanIsolateSlatePointer(Slate, TEXT("press"), OutError))
	{
		return false;
	}
	const uint32 UserIndex = Slate.GetUserIndexForMouse();

	bool bDownHandled = false;
	bool bUpHandled = false;
	bool bDoubleClickHandled = false;
	{
		const FScopedPointPlatform SyntheticPlatform;
		if (ExpectedTarget.IsValid())
		{
			const FWidgetPath Path = LocatePath ? LocatePath(Screen)
				: Slate.LocateWindowUnderMouse(Screen, Slate.GetInteractiveTopLevelWindows(), false, UserIndex);
			const bool bAdmitted = Path.IsValid() && IsExpectedPointReceiver(Path, *ExpectedTarget);
			Json->SetBoolField(TEXT("target_admitted"), bAdmitted);
			if (!bAdmitted)
			{
				OutError = TEXT("the point does not hit the expected surface (it may be covered)");
				return false;
			}
		}
		// As click does: while the editor is not the foreground app Slate would drop device input.
		const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
		Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
		ON_SCOPE_EXIT { Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive); };
		TSet<FKey> Pressed;
		Pressed.Add(Button);
		const FPointerEvent Down(UserIndex, FSlateApplication::CursorPointerIndex, Screen, Screen, Pressed,
			Button, 0.0f, FModifierKeysState());
		bDownHandled = LocatePath ? Slate.RoutePointerDownEvent(LocatePath(Screen), Down).IsEventHandled()
			: Slate.ProcessMouseButtonDownEvent(nullptr, Down);
		if (Count == 2.0)
		{
			const FPointerEvent FirstUp(UserIndex, FSlateApplication::CursorPointerIndex, Screen, Screen, TSet<FKey>(),
				Button, 0.0f, FModifierKeysState());
			if (LocatePath)
			{
				Slate.RoutePointerUpEvent(LocatePath(Screen), FirstUp);
			}
			else
			{
				Slate.ProcessMouseButtonUpEvent(FirstUp);
			}
			bDoubleClickHandled = LocatePath ? Slate.RoutePointerDoubleClickEvent(LocatePath(Screen), Down).IsEventHandled()
				: Slate.ProcessMouseButtonDoubleClickEvent(nullptr, Down);
		}
		// A drag (dx, dy in layout units): the held button moves there in steps before it is released there.
		FVector2D Release = Screen;
		if (DeltaX != 0.0 || DeltaY != 0.0)
		{
			const FVector2D DeltaPx(DeltaX * PixelsPerUnit.X, DeltaY * PixelsPerUnit.Y);
			constexpr int32 Steps = 8;
			FVector2D Last = Screen;
			for (int32 Step = 1; Step <= Steps; ++Step)
			{
				const FVector2D Here = Screen + DeltaPx * (static_cast<double>(Step) / Steps);
				const FPointerEvent Move(UserIndex, FSlateApplication::CursorPointerIndex, Here, Last, Pressed,
					EKeys::Invalid, 0.0f, FModifierKeysState());
				Slate.ProcessMouseMoveEvent(Move);
				Last = Here;
			}
			Release = Last;
			Json->SetNumberField(TEXT("dx"), DeltaX);
			Json->SetNumberField(TEXT("dy"), DeltaY);
		}
		const FPointerEvent Up(UserIndex, FSlateApplication::CursorPointerIndex, Release, Release, TSet<FKey>(),
			Button, 0.0f, FModifierKeysState());
		bUpHandled = LocatePath ? Slate.RoutePointerUpEvent(LocatePath(Release), Up).IsEventHandled()
			: Slate.ProcessMouseButtonUpEvent(Up);
	}
	Json->SetStringField(TEXT("button"), ButtonName);
	Json->SetNumberField(TEXT("count"), Count);
	Json->SetBoolField(TEXT("double_click_handled"), bDoubleClickHandled);
	Json->SetBoolField(TEXT("down_handled"), bDownHandled);
	Json->SetBoolField(TEXT("up_handled"), bUpHandled);
	Json->SetStringField(TEXT("result"), TEXT("pressed"));
	return true;
}

bool AcUiCommand::ExecuteHover(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError)
{
	FAcUiSnapshot Snapshot;
	FVector2D Screen = FVector2D::ZeroVector;
	if (!ResolveUiPoint(World, Params, TEXT("hover"), Snapshot, Screen, OutResult, OutError))
	{
		return false;
	}
	const TSharedRef<FJsonObject> Json = OutResult.Json.ToSharedRef();
	const AcUiPointer::FOsPointerState OsBefore = AcUiPointer::ReadOsPointerState();
	bool bHandled = false;
	if (!AcUiPointer::SendPointHover(Screen, bHandled, OutError))
	{
		return false;
	}
	Json->SetBoolField(TEXT("move_handled"), bHandled);
	Json->SetStringField(TEXT("result"), TEXT("hovered"));
	AcUiPointer::ReportOsPointerState(OsBefore, OutResult);
	return true;
}

bool AcUiPointer::SendPointHover(const FVector2D& Screen, bool& bOutHandled, FString& OutError)
{
	bOutHandled = false;
	FSlateApplication& Slate = FSlateApplication::Get();
	if (!CanIsolateSlatePointer(Slate, TEXT("hover"), OutError))
	{
		return false;
	}
	const FScopedPointPlatform SyntheticPlatform;
	const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
	Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
	ON_SCOPE_EXIT { Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive); };
	// One move: Slate enters the widgets newly under the point and moves within them.
	const FPointerEvent Move(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, Screen,
		Slate.GetLastCursorPos(), TSet<FKey>(), EKeys::Invalid, 0.0f, FModifierKeysState());
	bOutHandled = Slate.ProcessMouseMoveEvent(Move);
	return true;
}

namespace
{
	struct FRetailPointerHold
	{
		TSharedPtr<FSlateVirtualUserHandle> User;
		TWeakObjectPtr<UAcRetailWindowSurface> Surface;
		FVector2D Screen = FVector2D::ZeroVector;
		AcUiPointer::FOsPointerState Desktop;
		double Deadline = 0.0;
	};
}

static TOptional<FRetailPointerHold> RetailPointerHold;

static void EndRetailPointerHold()
{
	if (!RetailPointerHold.IsSet())
	{
		return;
	}
	const FRetailPointerHold Hold = MoveTemp(RetailPointerHold.GetValue());
	RetailPointerHold.Reset();
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const uint32 UserIndex = Hold.User->GetUserIndex();
		if (const TSharedPtr<FSlateUser> User = Slate.GetUser(UserIndex))
		{
			// Capture loss cancels the hosted press. An up over the button would activate it.
			User->ReleaseAllCapture();
			const FPointerEvent Leave(UserIndex, FSlateApplication::CursorPointerIndex, Hold.Screen, Hold.Screen,
				TSet<FKey>(), EKeys::Invalid, 0.0f, FModifierKeysState());
			Slate.RoutePointerMoveEvent(FWidgetPath(), Leave, false);
		}
	}
}

bool AcUiCommand::ExecutePointerHold(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult,
	FString& OutError)
{
	FString Operation;
	if (!Params.TryGetStringField(TEXT("op"), Operation) ||
		(Operation != TEXT("hover") && Operation != TEXT("press") && Operation != TEXT("cancel")))
	{
		OutError = TEXT("pointer_hold needs op=hover, press, or cancel");
		return false;
	}
	const AcUiPointer::FOsPointerState Desktop = AcUiPointer::ReadOsPointerState();
	if (Operation == TEXT("cancel"))
	{
		if (RetailPointerHold.IsSet() && RetailPointerHold->Surface.IsValid() &&
			RetailPointerHold->Surface->GetWorld() != &World)
		{
			OutError = TEXT("another game world owns the held pointer");
			return false;
		}
		const bool bWasHeld = RetailPointerHold.IsSet();
		EndRetailPointerHold();
		OutResult.Json = MakeShared<FJsonObject>();
		OutResult.Json->SetStringField(TEXT("result"), TEXT("cancelled"));
		OutResult.Json->SetBoolField(TEXT("was_held"), bWasHeld);
		AcUiPointer::ReportOsPointerState(Desktop, OutResult);
		return true;
	}
	if (RetailPointerHold.IsSet())
	{
		OutError = TEXT("cancel the existing pointer hold first");
		return false;
	}
	FString SurfacePath;
	if (!Params.TryGetStringField(TEXT("expected_surface"), SurfacePath) || SurfacePath.IsEmpty())
	{
		OutError = TEXT("pointer_hold needs the hosted retail surface's object path");
		return false;
	}
	UAcRetailWindowSurface* Surface = FindObject<UAcRetailWindowSurface>(nullptr, *SurfacePath);
	const TSharedPtr<SWidget> Target = Surface && Surface->GetWorld() == &World ? Surface->GetCachedWidget() : nullptr;
	if (!Target)
	{
		OutError = TEXT("the hosted retail surface is unavailable in this game world");
		return false;
	}
	FAcUiSnapshot Snapshot;
	FVector2D Screen = FVector2D::ZeroVector;
	if (!ResolveUiPoint(World, Params, *Operation, Snapshot, Screen, OutResult, OutError))
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	if (!AcUiPointer::CanIsolateSlatePointer(Slate, TEXT("pointer_hold"), OutError))
	{
		return false;
	}
	// A separate Slate user keeps the held path and capture across paints. The desktop cursor pump
	// continues to update the hardware user. Keep any reply to the initial dispatch inside the usual OS guard.
	constexpr int32 CrawlerVirtualUser = 31;
	const TSharedRef<FSlateVirtualUserHandle> User = Slate.FindOrCreateVirtualUser(CrawlerVirtualUser);
	const uint32 UserIndex = User->GetUserIndex();
	{
		const FScopedPointPlatform SyntheticPlatform;
		const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
		Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
		ON_SCOPE_EXIT { Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive); };
		const FWidgetPath Path = Slate.LocateWindowUnderMouse(Screen, Slate.GetInteractiveTopLevelWindows(), false, UserIndex);
		if (!Path.IsValid() || !IsExpectedPointReceiver(Path, *Target))
		{
			OutError = TEXT("the point does not hit the expected surface (it may be covered)");
			return false;
		}
		const FPointerEvent Move(UserIndex, FSlateApplication::CursorPointerIndex, Screen, Screen,
			TSet<FKey>(), EKeys::Invalid, 0.0f, FModifierKeysState());
		Slate.RoutePointerMoveEvent(Path, Move, false);
		if (Operation == TEXT("press"))
		{
			const FPointerEvent Down(UserIndex, FSlateApplication::CursorPointerIndex, Screen, Screen,
				TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
			Slate.RoutePointerDownEvent(Path, Down);
		}
	}
	RetailPointerHold.Emplace(FRetailPointerHold{User, Surface, Screen, Desktop, FPlatformTime::Seconds() + 10.0});
	FTSTicker::GetCoreTicker().AddTicker(TEXT("ac_ui pointer hold"), 0.0f, [WeakUser = TWeakPtr<FSlateVirtualUserHandle>(User)](float)
	{
		if (!RetailPointerHold.IsSet() || RetailPointerHold->User != WeakUser.Pin())
		{
			return false;
		}
		const AcUiPointer::FOsPointerDiff Diff =
			AcUiPointer::CompareOsPointerState(RetailPointerHold->Desktop, AcUiPointer::ReadOsPointerState());
		if (!RetailPointerHold->Surface.IsValid() || !RetailPointerHold->Surface->GetWorld() ||
			RetailPointerHold->Surface->GetWorld()->bIsTearingDown || Diff.Any() || Diff.bUserInput ||
			FPlatformTime::Seconds() >= RetailPointerHold->Deadline)
		{
			EndRetailPointerHold();
			return false;
		}
		return true;
	});
	OutResult.Json->SetStringField(TEXT("result"), TEXT("held"));
	OutResult.Json->SetBoolField(TEXT("target_admitted"), true);
	OutResult.Json->SetStringField(TEXT("expected_surface"), SurfacePath);
	OutResult.Json->SetNumberField(TEXT("hold_frame"), static_cast<double>(GFrameCounter));
	AcUiPointer::ReportOsPointerState(Desktop, OutResult);
	return true;
}

/**
 * One key pressed and released as a keyboard delivers it: the key down, its character (when it has one), the key up.
 * Returns how many of those events a widget took.
 */
static int32 SendUiKey(FSlateApplication& Slate, const FKey& Key, TCHAR Character)
{
	const uint32 User = Slate.GetUserIndexForKeyboard();
	const uint32 Code = static_cast<uint32>(Character);
	int32 Handled = Slate.ProcessKeyDownEvent(FKeyEvent(Key, FModifierKeysState(), User, false, Code, 0)) ? 1 : 0;
	if (Character != 0)
	{
		Handled += Slate.ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), User, false)) ? 1 : 0;
	}
	Handled += Slate.ProcessKeyUpEvent(FKeyEvent(Key, FModifierKeysState(), User, false, Code, 0)) ? 1 : 0;
	return Handled;
}

bool AcUiCommand::ExecuteType(const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError)
{
	FString Text;
	FString KeyName;
	Params.TryGetStringField(TEXT("value"), Text);
	Params.TryGetStringField(TEXT("key"), KeyName);
	const FKey NamedKey = KeyName.IsEmpty() ? FKey() : FKey(FName(*KeyName));
	if (Text.IsEmpty() && KeyName.IsEmpty())
	{
		OutError = TEXT("type needs value (the text to type) or key (a named key: Enter, Escape, BackSpace, ...)");
		return false;
	}
	if (!KeyName.IsEmpty() && !NamedKey.IsValid())
	{
		OutError = FString::Printf(TEXT("'%s' is not a key name (Enter, Escape, BackSpace, Tab, ...)"), *KeyName);
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<SWidget> Focused = Slate.GetKeyboardFocusedWidget();
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("type"));
	Json->SetStringField(TEXT("focused_before"), Focused.IsValid() ? Focused->GetTypeAsString() : FString());
	OutResult.Json = Json;
	int32 Handled = 0;
	{
		// As press does: while the editor is not the foreground app Slate would drop device input.
		const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
		Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
		ON_SCOPE_EXIT { Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive); };
		for (const TCHAR Character : Text)
		{
			// A digit or letter's own key (its virtual key code is its upper-case character), else the character alone.
			const FKey CharacterKey = FInputKeyManager::Get().GetKeyFromCodes(FChar::ToUpper(Character), Character);
			Handled += SendUiKey(Slate, CharacterKey, Character);
		}
		if (NamedKey.IsValid())
		{
			// Windows sends Enter and BackSpace a character too, and a text box edits on the character: BackSpace
			// deletes on its character 8, never its key down.
			const TCHAR Character = NamedKey == EKeys::Enter ? TEXT('\r')
				: NamedKey == EKeys::BackSpace ? static_cast<TCHAR>(8) : 0;
			Handled += SendUiKey(Slate, NamedKey, Character);
		}
	}
	const TSharedPtr<SWidget> After = Slate.GetKeyboardFocusedWidget();
	Json->SetStringField(TEXT("value"), Text);
	Json->SetStringField(TEXT("key"), KeyName);
	Json->SetNumberField(TEXT("handled"), Handled);
	Json->SetStringField(TEXT("focused_after"), After.IsValid() ? After->GetTypeAsString() : FString());
	Json->SetStringField(TEXT("result"), TEXT("typed"));
	return true;
}

#endif // !UE_BUILD_SHIPPING
