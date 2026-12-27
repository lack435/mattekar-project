#include "AcUiCommandPointer.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AcUiPointerTestWindow.h"
#include "AcRetailWindowSurface.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Slate/SObjectWidget.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SLeafWidget.h"

namespace
{
	class SPointPressReceiver final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SPointPressReceiver) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&) {}
		FVector2D ComputeDesiredSize(float) const override { return FVector2D(100.0, 100.0); }
		bool SupportsKeyboardFocus() const override { return bWarpOnFocus; }
		FReply OnFocusReceived(const FGeometry&, const FFocusEvent&) override
		{
			return FReply::Handled().SetMousePos(FIntPoint(8000, 8000)).CaptureMouse(AsShared());
		}
		int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
			int32 LayerId, const FWidgetStyle&, bool) const override { return LayerId; }
		FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent& Event) override
		{
			Events += Event.GetEffectingButton() == EKeys::RightMouseButton ? TEXT("right-down;") : TEXT("left-down;");
			if (bWarpOnPress)
			{
				return FReply::Handled().UseHighPrecisionMouseMovement(AsShared()).SetMousePos(FIntPoint(8000, 8000));
			}
			return bCaptureOnPress ? FReply::Handled().CaptureMouse(AsShared()) : FReply::Handled();
		}
		FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override
		{
			Events += TEXT("up;");
			return FReply::Handled();
		}
		FReply OnMouseButtonDoubleClick(const FGeometry&, const FPointerEvent&) override
		{
			Events += TEXT("double;");
			return FReply::Handled();
		}
		FString TakeEvents()
		{
			FString Result = MoveTemp(Events);
			Events.Reset();
			return Result;
		}
		void CaptureOnPress() { bCaptureOnPress = true; }
		void WarpOnPress() { bWarpOnPress = true; }
		void WarpOnFocus() { bWarpOnFocus = true; }
	private:
		FString Events;
		bool bCaptureOnPress = false;
		bool bWarpOnPress = false;
		bool bWarpOnFocus = false;
	};

	// An outer platform spy makes a failing regression harmless to the person using this machine.
	class FPointPressDesktopCursor final : public ICursor
	{
	public:
		FVector2D GetPosition() const override { return Position; }
		void MoveOutsideSlate(const FVector2D& InPosition) { Position = InPosition; }
		void SetPosition(int32 X, int32 Y) override { Position = FVector2D(X, Y); ++Writes; }
		void SetType(EMouseCursor::Type) override { ++Writes; }
		EMouseCursor::Type GetType() const override { return EMouseCursor::Default; }
		void GetSize(int32& OutWidth, int32& OutHeight) const override { OutWidth = 0; OutHeight = 0; }
		void Show(bool) override { ++Writes; }
		void Lock(const RECT* const) override { ++Writes; }
		void SetTypeShape(EMouseCursor::Type, void*) override { ++Writes; }
		int32 GetWrites() const { return Writes; }
	private:
		FVector2D Position = FVector2D(123.0, 456.0);
		int32 Writes = 0;
	};

	class FPointPressDesktopApplication final : public GenericApplication
	{
	public:
		explicit FPointPressDesktopApplication(const TSharedRef<ICursor>& InCursor) : GenericApplication(InCursor) {}
		void SetCapture(const TSharedPtr<FGenericWindow>&) override { ++Writes; }
		void SetHighPrecisionMouseMode(bool, const TSharedPtr<FGenericWindow>&) override { ++Writes; }
		bool IsCursorDirectlyOverSlateWindow() const override { return false; }
		int32 GetWrites() const { return Writes; }
	private:
		int32 Writes = 0;
	};

	class FPointPressPlatformRequester final : public IInputProcessor
	{
	public:
		void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}
		bool HandleMouseButtonDownEvent(FSlateApplication& Slate, const FPointerEvent&) override
		{
			Events += TEXT("down;");
			RequestPlatformEffects(Slate);
			return true;
		}
		bool HandleMouseButtonUpEvent(FSlateApplication& Slate, const FPointerEvent&) override
		{
			Events += TEXT("up;");
			RequestPlatformEffects(Slate);
			return true;
		}
		bool HandleMouseButtonDoubleClickEvent(FSlateApplication& Slate, const FPointerEvent&) override
		{
			Events += TEXT("double;");
			RequestPlatformEffects(Slate);
			return true;
		}
		bool HandleMouseMoveEvent(FSlateApplication& Slate, const FPointerEvent&) override
		{
			Events += TEXT("move;");
			if (bRequestEffects)
			{
				RequestPlatformEffects(Slate);
			}
			return true;
		}
		const FString& GetEvents() const { return Events; }
		void Reset() { Events.Reset(); }
		void StopRequestingEffects() { bRequestEffects = false; }
	private:
		static void RequestPlatformEffects(FSlateApplication& Slate)
		{
			// Cover both a direct viewport-style warp and the platform operations used by Slate replies.
			Slate.SetCursorPos(FVector2D(8000.0, 8000.0));
			const TSharedPtr<GenericApplication> Platform = Slate.GetPlatformApplication();
			Platform->Cursor->Lock(nullptr);
			Platform->SetCapture(nullptr);
			Platform->SetHighPrecisionMouseMode(true, nullptr);
		}
		FString Events;
		bool bRequestEffects = true;
	};
}

static bool SkipUnavailableDesktopPointerTest(FAutomationTestBase& Test)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffScreen")))
	{
		Test.AddWarning(TEXT("SKIPPED: offscreen run uses NullApplication; real desktop pointer isolation does not apply"));
		return true;
	}
#if PLATFORM_WINDOWS
	if (!AcUiPointer::ReadOsPointerState().bValid)
	{
		Test.AddWarning(TEXT("SKIPPED: OS pointer state unreadable (locked or disconnected Windows desktop); real desktop pointer isolation does not apply"));
		return true;
	}
#endif
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointPressButtonsTest, "Mattekar.UI.Pointer.PointPressButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointPressButtonsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	if (SkipUnavailableDesktopPointerTest(*this))
	{
		return true;
	}
	const TSharedRef<SPointPressReceiver> Receiver = SNew(SPointPressReceiver);
	const AcUiPointerTests::FUiPointerTestWindow Window(Receiver, FIntPoint(100, 100));
	if (!TestTrue(TEXT("the point surface paints"), Window.Paint()))
	{
		return false;
	}
	const FVector2D Point(50.0, 50.0);
	const AcUiPointer::FOsPointerState Before = AcUiPointer::ReadOsPointerState();
	FJsonObject Params;
	AcUiCommand::FUiActionResult Result;
	Result.Json = MakeShared<FJsonObject>();
	FString Error;
	TestTrue(TEXT("the default press succeeds"), AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0),
		Result, Error, Window.Locate()));
	TestEqual(TEXT("default is one left click"), Receiver->TakeEvents(), FString(TEXT("left-down;up;")));
	Params.SetStringField(TEXT("button"), TEXT("right"));
	TestTrue(TEXT("a right press succeeds"), AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0),
		Result, Error, Window.Locate()));
	TestEqual(TEXT("the surface receives the right button"), Receiver->TakeEvents(), FString(TEXT("right-down;up;")));
	Params.SetStringField(TEXT("button"), TEXT("left"));
	Params.SetNumberField(TEXT("count"), 2);
	TestTrue(TEXT("a double click succeeds"), AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0),
		Result, Error, Window.Locate()));
	TestEqual(TEXT("double click follows Windows event order"), Receiver->TakeEvents(), FString(TEXT("left-down;up;double;up;")));
	TestTrue(TEXT("the double click was handled"), Result.Json->GetBoolField(TEXT("double_click_handled")));
	Params.SetStringField(TEXT("button"), TEXT("right"));
	TestFalse(TEXT("right double click refuses"), AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0),
		Result, Error, Window.Locate()));
	Params.SetStringField(TEXT("button"), TEXT("left"));
	Params.SetNumberField(TEXT("dx"), 20);
	TestFalse(TEXT("a double click cannot drag"), AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0),
		Result, Error, Window.Locate()));
	Params.RemoveField(TEXT("dx"));
	Params.SetNumberField(TEXT("count"), 1.5);
	TestFalse(TEXT("fractional count refuses"), AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0),
		Result, Error, Window.Locate()));
	Params.SetStringField(TEXT("count"), TEXT("invalid"));
	TestFalse(TEXT("malformed count refuses"), AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0),
		Result, Error, Window.Locate()));
	TestTrue(TEXT("invalid requests deliver nothing"), Receiver->TakeEvents().IsEmpty());
	FSlateApplication& Slate = FSlateApplication::Get();
	if (!TestFalse(TEXT("no existing gesture before the capture check"), Slate.HasAnyMouseCaptor()))
	{
		return false;
	}
	Receiver->CaptureOnPress();
	TSet<FKey> Pressed;
	Pressed.Add(EKeys::LeftMouseButton);
	const FPointerEvent Down(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, Point, Point,
		Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	Slate.RoutePointerDownEvent(Window.PathAt(Point), Down);
	Receiver->TakeEvents();
	TestTrue(TEXT("the test surface holds Slate capture"), Slate.HasAnyMouseCaptor());
	Params.SetNumberField(TEXT("count"), 2);
	TestFalse(TEXT("production double-click entry refuses an active capture"),
		AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0), Result, Error));
	TestTrue(TEXT("refusal preserves the capture"), Slate.HasAnyMouseCaptor());
	TestTrue(TEXT("capture refusal delivers nothing"), Receiver->TakeEvents().IsEmpty());
	Slate.ReleaseMouseCapture();
	TestFalse(TEXT("the OS pointer stayed untouched"), AcUiPointer::CompareOsPointerState(Before,
		AcUiPointer::ReadOsPointerState()).Any());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointPressTargetTest, "Mattekar.UI.Pointer.PointPressExpectedTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointPressTargetTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted target admission check is skipped"));
		return true;
	}
	if (SkipUnavailableDesktopPointerTest(*this))
	{
		return true;
	}
	const TSharedRef<SPointPressReceiver> Target = SNew(SPointPressReceiver);
	const TSharedRef<SPointPressReceiver> Cover = SNew(SPointPressReceiver);
	Cover->SetVisibility(EVisibility::Collapsed);
	const TSharedRef<SOverlay> Content = SNew(SOverlay)
		+ SOverlay::Slot()[Target]
		+ SOverlay::Slot()[Cover];
	const AcUiPointerTests::FUiPointerTestWindow Window(Content, FIntPoint(100, 100));
	if (!TestTrue(TEXT("the target hit grid paints"), Window.Paint()))
	{
		return false;
	}
	const AcUiPointer::FOsPointerState Before = AcUiPointer::ReadOsPointerState();
	FJsonObject Params;
	AcUiCommand::FUiActionResult Result;
	Result.Json = MakeShared<FJsonObject>();
	FString Error;
	const FVector2D Point(50.0, 50.0);
	TestTrue(TEXT("the selected target admits the press"), AcUiPointer::SendPointPress(
		Params, Point, FVector2D(1.0, 1.0), Result, Error, Window.Locate(), Target));
	TestTrue(TEXT("the reply records admission"), Result.Json->GetBoolField(TEXT("target_admitted")));
	TestEqual(TEXT("the target receives the click"), Target->TakeEvents(), FString(TEXT("left-down;up;")));
	Cover->SetVisibility(EVisibility::Visible);
	if (!TestTrue(TEXT("the covering widget paints"), Window.Paint()))
	{
		return false;
	}
	TestFalse(TEXT("a covered target refuses before input"), AcUiPointer::SendPointPress(
		Params, Point, FVector2D(1.0, 1.0), Result, Error, Window.Locate(), Target));
	TestFalse(TEXT("the reply records refusal"), Result.Json->GetBoolField(TEXT("target_admitted")));
	TestTrue(TEXT("the covered target receives nothing"), Target->TakeEvents().IsEmpty());
	TestTrue(TEXT("the covering widget receives nothing"), Cover->TakeEvents().IsEmpty());
	TestTrue(TEXT("the cover itself can be selected"), AcUiPointer::SendPointPress(
		Params, Point, FVector2D(1.0, 1.0), Result, Error, Window.Locate(), Cover));
	TestEqual(TEXT("the admitted cover receives the click"), Cover->TakeEvents(), FString(TEXT("left-down;up;")));
	TestFalse(TEXT("target checks leave the OS pointer untouched"), AcUiPointer::CompareOsPointerState(
		Before, AcUiPointer::ReadOsPointerState()).Any());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointPressNestedTargetTest, "Mattekar.UI.Pointer.PointPressNestedSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointPressNestedTargetTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the nested surface admission check is skipped"));
		return true;
	}
	if (SkipUnavailableDesktopPointerTest(*this))
	{
		return true;
	}
	const TSharedRef<SPointPressReceiver> Target = SNew(SPointPressReceiver);
	const TSharedRef<SPointPressReceiver> PopupReceiver = SNew(SPointPressReceiver);
	const TSharedRef<SObjectWidget> Popup = SNew(SObjectWidget, NewObject<UAcRetailWindowSurface>())
		[PopupReceiver];
	Popup->SetVisibility(EVisibility::Collapsed);
	const TSharedRef<SObjectWidget> Parent = SNew(SObjectWidget, NewObject<UAcRetailWindowSurface>())
		[SNew(SOverlay) + SOverlay::Slot()[Target] + SOverlay::Slot()[Popup]];
	const AcUiPointerTests::FUiPointerTestWindow Window(Parent, FIntPoint(100, 100));
	if (!TestTrue(TEXT("the parent surface paints"), Window.Paint()))
	{
		return false;
	}
	const FVector2D Point(50.0, 50.0);
	const AcUiPointer::FOsPointerState Before = AcUiPointer::ReadOsPointerState();
	FJsonObject Params;
	AcUiCommand::FUiActionResult Result;
	Result.Json = MakeShared<FJsonObject>();
	FString Error;
	TestTrue(TEXT("the exposed parent admits input"), AcUiPointer::SendPointPress(
		Params, Point, FVector2D(1.0, 1.0), Result, Error, Window.Locate(), Parent));
	TestEqual(TEXT("the parent's receiver gets the click"), Target->TakeEvents(), FString(TEXT("left-down;up;")));
	Popup->SetVisibility(EVisibility::Visible);
	if (!TestTrue(TEXT("the nested popup paints"), Window.Paint()))
	{
		return false;
	}
	TestTrue(TEXT("the parent remains an ancestor in the hit path"), Window.PathAt(Point).ContainsWidget(&Parent.Get()));
	TestFalse(TEXT("a nested popup refuses admission to its parent"), AcUiPointer::SendPointPress(
		Params, Point, FVector2D(1.0, 1.0), Result, Error, Window.Locate(), Parent));
	TestFalse(TEXT("nested refusal is reported"), Result.Json->GetBoolField(TEXT("target_admitted")));
	TestTrue(TEXT("the parent receives no click"), Target->TakeEvents().IsEmpty());
	TestTrue(TEXT("the nested popup receives no click"), PopupReceiver->TakeEvents().IsEmpty());
	TestTrue(TEXT("the nested popup can itself be selected"), AcUiPointer::SendPointPress(
		Params, Point, FVector2D(1.0, 1.0), Result, Error, Window.Locate(), Popup));
	TestEqual(TEXT("the selected popup gets the click"), PopupReceiver->TakeEvents(), FString(TEXT("left-down;up;")));
	TestFalse(TEXT("nested admission leaves the desktop unchanged"), AcUiPointer::CompareOsPointerState(
		Before, AcUiPointer::ReadOsPointerState()).Any());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointPressDesktopTest, "Mattekar.UI.Pointer.PointPressDesktopIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointPressDesktopTest::RunTest(const FString&)
{
	if (SkipUnavailableDesktopPointerTest(*this))
	{
		return true;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const AcUiPointer::FOsPointerState Before = AcUiPointer::ReadOsPointerState();
	const TSharedPtr<GenericApplication> OriginalPlatform = Slate.GetPlatformApplication();
	const TSharedRef<FPointPressDesktopCursor> DesktopCursor = MakeShared<FPointPressDesktopCursor>();
	const TSharedRef<FPointPressDesktopApplication> Desktop = MakeShared<FPointPressDesktopApplication>(DesktopCursor);
	const TSharedRef<FPointPressPlatformRequester> Requester = MakeShared<FPointPressPlatformRequester>();
	Slate.OverridePlatformApplication(Desktop);
	Slate.RegisterInputPreProcessor(Requester, 0);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterInputPreProcessor(Requester);
		// Restore the fixture's movement baseline without ever setting the real cursor position.
		if (OriginalPlatform->Cursor)
		{
			DesktopCursor->MoveOutsideSlate(OriginalPlatform->Cursor->GetPosition());
			Slate.SetCursorPos(DesktopCursor->GetPosition());
		}
		Slate.QueryCursor();
		Slate.OverridePlatformApplication(OriginalPlatform);
	};
	FJsonObject Params;
	AcUiCommand::FUiActionResult Result;
	Result.Json = MakeShared<FJsonObject>();
	FString Error;
	const FVector2D Point(50.0, 50.0);
	TestTrue(TEXT("production dispatch delivers a single press"),
		AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0), Result, Error));
	TestEqual(TEXT("preprocessors receive down and up"), Requester->GetEvents(), FString(TEXT("down;up;")));
	Requester->Reset();
	Params.SetNumberField(TEXT("count"), 2);
	TestTrue(TEXT("production dispatch delivers a double click"),
		AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0), Result, Error));
	TestEqual(TEXT("double click preserves preprocessor order"), Requester->GetEvents(), FString(TEXT("down;up;double;up;")));
	Requester->Reset();
	Params.SetNumberField(TEXT("count"), 1);
	Params.SetStringField(TEXT("button"), TEXT("right"));
	Params.SetNumberField(TEXT("dx"), 20);
	TestTrue(TEXT("production dispatch delivers a right drag"),
		AcUiPointer::SendPointPress(Params, Point, FVector2D(1.0, 1.0), Result, Error));
	TestEqual(TEXT("drag delivers eight moves"), Requester->GetEvents(),
		FString(TEXT("down;move;move;move;move;move;move;move;move;up;")));
	Requester->Reset();
	Requester->StopRequestingEffects();
	Slate.OnMouseMove();
	TestTrue(TEXT("an unmoved physical cursor does not acquire a synthetic movement delta"), Requester->GetEvents().IsEmpty());
	// A person can move the real cursor while the editor is inactive and receives no mouse-move event.
	// GetCursorPos must read that cursor's current position, rather than requiring a Slate tick first.
	DesktopCursor->MoveOutsideSlate(FVector2D(321.0, 654.0));
	FJsonObject MovedParams;
	TestTrue(TEXT("independent desktop motion does not cause a stale-position refusal"),
		AcUiPointer::SendPointPress(MovedParams, Point, FVector2D(1.0, 1.0), Result, Error));
	TestEqual(TEXT("a press preserves the independently moved desktop position"),
		DesktopCursor->GetPosition(), FVector2D(321.0, 654.0));
	Slate.UnregisterInputPreProcessor(Requester);
	if (FApp::CanEverRender())
	{
		const TSharedRef<SPointPressReceiver> Receiver = SNew(SPointPressReceiver);
		const AcUiPointerTests::FUiPointerTestWindow Window(Receiver, FIntPoint(100, 100));
		TestTrue(TEXT("the reply surface paints"), Window.Paint());
		Receiver->WarpOnPress();
		FJsonObject ReplyParams;
		TestTrue(TEXT("a widget reply can request a warp and capture"),
			AcUiPointer::SendPointPress(ReplyParams, Point, FVector2D(1.0, 1.0), Result, Error, Window.Locate()));
		TestEqual(TEXT("the widget still receives its click"), Receiver->TakeEvents(), FString(TEXT("left-down;up;")));
		TestFalse(TEXT("synthetic capture does not survive the gesture"), Slate.HasAnyMouseCaptor());
	}
	IConsoleVariable* SyntheticMoves = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.EnableSyntheticCursorMoves"));
	if (TestNotNull(TEXT("synthetic cursor movement can be disabled for the deferred-query check"), SyntheticMoves))
	{
		const int32 PriorMoves = SyntheticMoves->GetInt();
		SyntheticMoves->SetWithCurrentPriority(0);
		ON_SCOPE_EXIT { SyntheticMoves->SetWithCurrentPriority(PriorMoves); };
		Slate.Tick(ESlateTickType::PlatformAndInput);
		TestEqual(TEXT("the next cursor update has no deferred desktop write"), DesktopCursor->GetWrites(), 0);
	}
	Slate.UsePlatformCursorForCursorUser(false);
	const FVector2D FauxPosition(777.0, 888.0);
	Slate.SetCursorPos(FauxPosition);
	FJsonObject FauxParams;
	TestFalse(TEXT("a separate faux cursor refuses before dispatch"),
		AcUiPointer::SendPointPress(FauxParams, Point, FVector2D(1.0, 1.0), Result, Error));
	TestTrue(TEXT("the refusal explains the cursor mismatch"), Error.Contains(TEXT("cursor positions differ")));
	TestEqual(TEXT("refusal preserves the faux position"), FVector2D(Slate.GetCursorPos()), FauxPosition);
	Slate.SetCursorPos(FauxPosition + FVector2D(1.0, 1.0));
	TestEqual(TEXT("refusal leaves the faux cursor independent of hardware"), DesktopCursor->GetWrites(), 0);
	Slate.UsePlatformCursorForCursorUser(true);
	TestEqual(TEXT("no desktop cursor call, including a temporary warp"), DesktopCursor->GetWrites(), 0);
	TestEqual(TEXT("no desktop capture or high-precision call"), Desktop->GetWrites(), 0);
	TestTrue(TEXT("the prior platform is restored"), Slate.GetPlatformApplication() == Desktop);
	TestTrue(TEXT("the prior platform cursor is restored"), Slate.GetPlatformApplication()->Cursor == DesktopCursor);
	TestFalse(TEXT("the real OS pointer is unchanged after press"), AcUiPointer::CompareOsPointerState(Before,
		AcUiPointer::ReadOsPointerState()).Any());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiFocusDesktopTest, "Mattekar.UI.Pointer.ProgrammaticFocusDesktopIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiFocusDesktopTest::RunTest(const FString&)
{
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<GenericApplication> OriginalPlatform = Slate.GetPlatformApplication();
	const TWeakPtr<SWidget> PreviousFocus = Slate.GetKeyboardFocusedWidget();
	const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
	const TSharedRef<FPointPressDesktopCursor> DesktopCursor = MakeShared<FPointPressDesktopCursor>();
	const TSharedRef<FPointPressDesktopApplication> Desktop = MakeShared<FPointPressDesktopApplication>(DesktopCursor);
	const TSharedRef<SPointPressReceiver> Receiver = SNew(SPointPressReceiver);
	Receiver->WarpOnFocus();
	const AcUiPointerTests::FUiPointerTestWindow Window(Receiver, FIntPoint(200, 200));
	Slate.OverridePlatformApplication(Desktop);
	Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
	Slate.RegisterVirtualWindow(Window.Window);
	Window.Window->SlatePrepass(1.0f);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterVirtualWindow(Window.Window);
		if (const TSharedPtr<SWidget> Previous = PreviousFocus.Pin())
		{
			Slate.SetKeyboardFocus(Previous, EFocusCause::SetDirectly);
		}
		else
		{
			Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
		}
		Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive);
		if (OriginalPlatform->Cursor)
		{
			Slate.SetCursorPos(OriginalPlatform->Cursor->GetPosition());
		}
		Slate.QueryCursor();
		Slate.OverridePlatformApplication(OriginalPlatform);
	};

	const FVector2D OriginalPosition = DesktopCursor->GetPosition();
	AcUiCommand::FUiActionResult Result;
	Result.Json = MakeShared<FJsonObject>();
	const bool bSucceeded = AcUiPointer::RunIsolatedFocus(Result, [&]()
	{
		Slate.SetKeyboardFocus(Receiver, EFocusCause::SetDirectly);
		TestEqual(TEXT("Slate applies the requested cursor position inside the focus scope"),
			FVector2D(Slate.GetCursorPos()), FVector2D(8000.0, 8000.0));
		return true;
	});
	TestTrue(TEXT("focus succeeded"), bSucceeded);
	TestTrue(TEXT("keyboard focus reaches the requested control"), Slate.GetKeyboardFocusedWidget() == Receiver);
	TestFalse(TEXT("capture requested by the focus reply does not persist"), Slate.HasAnyMouseCaptor());
	TestTrue(TEXT("the prior platform is restored"), Slate.GetPlatformApplication() == Desktop);
	if (IConsoleVariable* SyntheticMoves = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.EnableSyntheticCursorMoves")))
	{
		const int32 PriorMoves = SyntheticMoves->GetInt();
		SyntheticMoves->SetWithCurrentPriority(0);
		ON_SCOPE_EXIT { SyntheticMoves->SetWithCurrentPriority(PriorMoves); };
		Slate.Tick(ESlateTickType::PlatformAndInput);
	}
	TestEqual(TEXT("the desktop position did not change"), DesktopCursor->GetPosition(), OriginalPosition);
	TestEqual(TEXT("no cursor write reached the desktop"), DesktopCursor->GetWrites(), 0);
	TestEqual(TEXT("no capture write reached the desktop"), Desktop->GetWrites(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointHoverDesktopTest, "Mattekar.UI.Pointer.PointHoverDesktopIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointHoverDesktopTest::RunTest(const FString&)
{
	if (SkipUnavailableDesktopPointerTest(*this))
	{
		return true;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const AcUiPointer::FOsPointerState Before = AcUiPointer::ReadOsPointerState();
	const TSharedPtr<GenericApplication> OriginalPlatform = Slate.GetPlatformApplication();
	const TSharedRef<FPointPressDesktopCursor> DesktopCursor = MakeShared<FPointPressDesktopCursor>();
	const TSharedRef<FPointPressDesktopApplication> Desktop = MakeShared<FPointPressDesktopApplication>(DesktopCursor);
	const TSharedRef<FPointPressPlatformRequester> Requester = MakeShared<FPointPressPlatformRequester>();
	Slate.OverridePlatformApplication(Desktop);
	Slate.RegisterInputPreProcessor(Requester, 0);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterInputPreProcessor(Requester);
		if (OriginalPlatform->Cursor)
		{
			DesktopCursor->MoveOutsideSlate(OriginalPlatform->Cursor->GetPosition());
			Slate.SetCursorPos(DesktopCursor->GetPosition());
		}
		Slate.QueryCursor();
		Slate.OverridePlatformApplication(OriginalPlatform);
	};
	const FVector2D Point(50.0, 50.0);
	bool bHandled = false;
	FString Error;
	TestTrue(TEXT("production hover dispatch succeeds"), AcUiPointer::SendPointHover(Point, bHandled, Error));
	TestTrue(TEXT("the preprocessor receives the hover"), bHandled);
	TestEqual(TEXT("one move is delivered"), Requester->GetEvents(), FString(TEXT("move;")));
	Requester->Reset();
	Requester->StopRequestingEffects();
	Slate.OnMouseMove();
	TestTrue(TEXT("the physical movement baseline is restored"), Requester->GetEvents().IsEmpty());
	IConsoleVariable* SyntheticMoves = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.EnableSyntheticCursorMoves"));
	if (TestNotNull(TEXT("synthetic moves can be disabled for the cursor update"), SyntheticMoves))
	{
		const int32 PriorMoves = SyntheticMoves->GetInt();
		SyntheticMoves->SetWithCurrentPriority(0);
		ON_SCOPE_EXIT { SyntheticMoves->SetWithCurrentPriority(PriorMoves); };
		Slate.Tick(ESlateTickType::PlatformAndInput);
	}
	TestEqual(TEXT("no desktop cursor write during or after hover"), DesktopCursor->GetWrites(), 0);
	TestEqual(TEXT("no desktop capture or high-precision write"), Desktop->GetWrites(), 0);
	Slate.UsePlatformCursorForCursorUser(false);
	const FVector2D FauxPosition(777.0, 888.0);
	Slate.SetCursorPos(FauxPosition);
	bHandled = true;
	TestFalse(TEXT("a separate faux cursor refuses hover"), AcUiPointer::SendPointHover(Point, bHandled, Error));
	TestFalse(TEXT("refusal reports no delivery"), bHandled);
	TestTrue(TEXT("refusal sends no move"), Requester->GetEvents().IsEmpty());
	TestEqual(TEXT("refusal preserves the faux cursor"), FVector2D(Slate.GetCursorPos()), FauxPosition);
	Slate.UsePlatformCursorForCursorUser(true);
	TestTrue(TEXT("the prior platform is restored"), Slate.GetPlatformApplication() == Desktop);
	TestFalse(TEXT("the real OS pointer is unchanged after hover"), AcUiPointer::CompareOsPointerState(Before,
		AcUiPointer::ReadOsPointerState()).Any());
	return true;
}

#endif
