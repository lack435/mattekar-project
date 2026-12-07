#include "AcUiCommandPointer.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

static TArray<FString> UiPointerConsoleTokens(const TCHAR* Line)
{
	TArray<FString> Tokens;
	FString(Line).ParseIntoArrayWS(Tokens);
	return Tokens;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerConsoleArgsTest,
	"Mattekar.UI.Pointer.ConsoleArgs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerConsoleArgsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FJsonObject Params;
	FString Text;
	TestTrue(TEXT("click takes the panel id and the widget name"),
		AcUiCommand::ParseConsoleArgs(UiPointerConsoleTokens(TEXT("click Inventory 7")), Params));
	TestTrue(TEXT("a widget name stays a string, even a numeric one"),
		Params.TryGetStringField(TEXT("widget"), Text) && Text == TEXT("7") &&
		Params.Values.FindRef(TEXT("widget"))->Type == EJson::String);

	TestTrue(TEXT("drag takes the id, the handle and two deltas"), AcUiCommand::ParseConsoleArgs(
		UiPointerConsoleTokens(TEXT("drag Vitals title 120 -60 settle_frames=0")), Params));
	double Dx = 0.0;
	double Dy = 0.0;
	TestTrue(TEXT("the handle is a string"),
		Params.TryGetStringField(TEXT("handle"), Text) && Text == TEXT("title"));
	TestTrue(TEXT("dx and dy are numbers, signs kept"),
		Params.TryGetNumberField(TEXT("dx"), Dx) && Dx == 120.0 &&
		Params.TryGetNumberField(TEXT("dy"), Dy) && Dy == -60.0);
	TestTrue(TEXT("a key=value may follow the positional tokens"), Params.HasField(TEXT("settle_frames")));

	TestTrue(TEXT("click takes button and count as keys"), AcUiCommand::ParseConsoleArgs(
		UiPointerConsoleTokens(TEXT("click Magic Tab1 button=right count=2")), Params));
	double Count = 0.0;
	TestTrue(TEXT("the button is a string and the count a number"),
		Params.TryGetStringField(TEXT("button"), Text) && Text == TEXT("right") &&
		Params.TryGetNumberField(TEXT("count"), Count) && Count == 2.0);
	TestTrue(TEXT("a widget drag names its widget as a key"), AcUiCommand::ParseConsoleArgs(
		UiPointerConsoleTokens(TEXT("drag Chat widget 0 -80 widget=ChatTabs/Tab1")), Params));
	TestTrue(TEXT("the handle is widget, and the widget its name"),
		Params.TryGetStringField(TEXT("handle"), Text) && Text == TEXT("widget") &&
		Params.TryGetStringField(TEXT("widget"), Text) && Text == TEXT("ChatTabs/Tab1"));
	TestTrue(TEXT("tooltip takes the panel id and the widget name"), AcUiCommand::ParseConsoleArgs(
		UiPointerConsoleTokens(TEXT("tooltip Magic WindowClose")), Params));
	TestTrue(TEXT("both positional"), Params.TryGetStringField(TEXT("id"), Text) && Text == TEXT("Magic") &&
		Params.TryGetStringField(TEXT("widget"), Text) && Text == TEXT("WindowClose"));

	TestFalse(TEXT("click takes no third positional token"), AcUiCommand::ParseConsoleArgs(
		UiPointerConsoleTokens(TEXT("click Inventory Button Extra")), Params));
	TestFalse(TEXT("a positional token after a key=value is refused"), AcUiCommand::ParseConsoleArgs(
		UiPointerConsoleTokens(TEXT("click Inventory settle_frames=0 Button")), Params));
	TestFalse(TEXT("a positional field repeated as key=value is refused"), AcUiCommand::ParseConsoleArgs(
		UiPointerConsoleTokens(TEXT("click Inventory Button widget=Other")), Params));
	TestFalse(TEXT("other actions keep one positional token"), AcUiCommand::ParseConsoleArgs(
		UiPointerConsoleTokens(TEXT("open Inventory Button")), Params));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerRefusalsTest,
	"Mattekar.UI.Pointer.Refusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerRefusalsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using FPreconditions = AcUiPointer::FPreconditions;
	TestNull(TEXT("nothing refuses when every precondition holds"),
		AcUiPointer::FindRefusal(FPreconditions()));
	// Each state that could let the engine reach the OS cursor, focus or capture, or route the
	// press elsewhere, refuses alone.
	struct FCase
	{
		bool FPreconditions::* Field;
		const TCHAR* Reason;
	};
	const FCase Cases[] = {
		{&FPreconditions::bUnsupportedPlatform, TEXT("unsupported_platform")},
		{&FPreconditions::bNotGameThread, TEXT("not_game_thread")},
		{&FPreconditions::bProcessingInput, TEXT("processing_input")},
		{&FPreconditions::bMenuOpen, TEXT("menu_open")},
		{&FPreconditions::bOriginalView, TEXT("original_view")},
		{&FPreconditions::bNoGameViewport, TEXT("no_game_viewport")},
		{&FPreconditions::bMouseCaptured, TEXT("mouse_captured")},
		{&FPreconditions::bMouseButtonDown, TEXT("mouse_button_down")},
		{&FPreconditions::bHighPrecisionMouse, TEXT("high_precision_mouse")},
		{&FPreconditions::bDragDropping, TEXT("drag_drop_active")},
		{&FPreconditions::bViewportHidesCursor, TEXT("viewport_hides_cursor")},
		{&FPreconditions::bViewportCursorHidden, TEXT("viewport_cursor_hidden")},
		{&FPreconditions::bViewportPermanentCapture, TEXT("viewport_permanent_capture")},
		{&FPreconditions::bCameraGesture, TEXT("camera_gesture_active")},
		{&FPreconditions::bOsStateUnreadable, TEXT("os_state_unreadable")},
		{&FPreconditions::bOsCaptureHeld, TEXT("os_capture_held")},
		{&FPreconditions::bNotOverHud, TEXT("not_over_hud")},
		{&FPreconditions::bPathMissesTarget, TEXT("path_misses_target")},
		{&FPreconditions::bPathOutsideGameWindow, TEXT("path_outside_game_window")},
	};
	for (const FCase& Case : Cases)
	{
		FPreconditions Preconditions;
		Preconditions.*Case.Field = true;
		const TCHAR* Reason = AcUiPointer::FindRefusal(Preconditions);
		TestEqual(FString::Printf(TEXT("%s refuses"), Case.Reason),
			FString(Reason != nullptr ? Reason : TEXT("none")), FString(Case.Reason));
	}
	FPreconditions Both;
	Both.bMouseButtonDown = true;
	Both.bPathMissesTarget = true;
	TestEqual(TEXT("a held button is reported before where the press would land"),
		FString(AcUiPointer::FindRefusal(Both)), FString(TEXT("mouse_button_down")));

	AcUiPointer::FOsPointerState Before;
	Before.bValid = true;
	Before.Cursor = FIntPoint(100, 200);
	Before.Clip = FIntRect(0, 0, 1920, 1080);
	TestFalse(TEXT("an identical state has no difference"),
		AcUiPointer::CompareOsPointerState(Before, Before).Any());
	AcUiPointer::FOsPointerState Moved = Before;
	Moved.Cursor = FIntPoint(101, 200);
	const AcUiPointer::FOsPointerDiff CursorDiff = AcUiPointer::CompareOsPointerState(Before, Moved);
	TestTrue(TEXT("a moved cursor is only a cursor difference"),
		CursorDiff.bCursor && !CursorDiff.bCapture && !CursorDiff.bClip && !CursorDiff.bForeground);
	AcUiPointer::FOsPointerState Clipped = Before;
	Clipped.Clip = FIntRect(10, 10, 500, 500);
	Clipped.Capture = 0x1234;
	const AcUiPointer::FOsPointerDiff ClipDiff = AcUiPointer::CompareOsPointerState(Before, Clipped);
	TestTrue(TEXT("a clip and a capture are both reported"), ClipDiff.bClip && ClipDiff.bCapture && !ClipDiff.bCursor);

	// #3489: real input between the reads explains a moved cursor, but never this thread's capture,
	// a clip or a new foreground window.
	AcUiPointer::FOsPointerState UserMoved = Moved;
	UserMoved.LastInputTick = Before.LastInputTick + 16;
	const AcUiPointer::FOsPointerDiff UserDiff = AcUiPointer::CompareOsPointerState(Before, UserMoved);
	TestTrue(TEXT("user input is reported"), UserDiff.bUserInput);
	TestFalse(TEXT("a cursor move under user input is not the op's"), UserDiff.Any());
	AcUiPointer::FOsPointerState UserRest = Clipped;
	UserRest.Foreground = 0x5678;
	UserRest.LastInputTick = UserMoved.LastInputTick;
	const AcUiPointer::FOsPointerDiff UserRestDiff = AcUiPointer::CompareOsPointerState(Before, UserRest);
	TestTrue(TEXT("user input does not excuse a clip, a capture or a focus change"),
		UserRestDiff.bClip && UserRestDiff.bCapture && UserRestDiff.bForeground);
	return true;
}

#if !UE_BUILD_SHIPPING

#include "AcCharacterSheet.h"
#include "AcCharacterSheetTestAccess.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"
#include "AcUiPointerTestWindow.h"
#include "AcHudPanel.h"
#include "AcMagicWidget.h"
#include "AcJumpBar.h"
#include "AcUiTooltipPreview.h"
#include "AcUiWindowManager.h"
#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SVirtualWindow.h"

// ADR 0046 P3 (13a, 13b). The plans run on real panels presented on a game viewport overlay the
// test owns (FHudLayoutTestViewport); there Execute refuses no_game_viewport once the plan's fields
// are written, since the overlay has no SViewport, so nothing is sent from those calls. Delivery
// runs the one injection path (AcUiPointer::Inject) with each event routed along an offscreen
// window's own hit test instead of the application's windows: nothing here has a platform window,
// and the window takes no keyboard focus.

namespace
{
	using AcUiPointerTests::FUiPointerTestWindow;
	using AcUiPointerTests::MakeUiPointerTestContent;
	using AcUiPointerTests::UiPointerTestCentre;
	using AcUiPointerTests::ExecuteUiPointerTestLine;
	using AcUiPointerTests::ReadUiPointerTestField;

	/** Force ac.HudLayoutUnlocked for one test and put the player's value back. */
	struct FUiPointerTestLayoutLock
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
		int32 Prior = Variable != nullptr ? Variable->GetInt() : -1;
		EConsoleVariableFlags SetBy = Variable != nullptr
			? static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;

		explicit FUiPointerTestLayoutLock(int32 Value) { Set(Value); }
		~FUiPointerTestLayoutLock() { Set(Prior); }

		void Set(int32 Value) const
		{
			if (Variable != nullptr)
			{
				Variable->Set(Value, SetBy);
			}
		}
	};


	FVector2D ReadUiPointerTestPair(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
		if (!Json.IsValid() || !Json->TryGetArrayField(Field, Pair) || Pair->Num() != 2)
		{
			return FVector2D(-1.0, -1.0);
		}
		return FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber());
	}

	/** Takes presses of one button, capturing if asked, and records what it sees, in order. */
	class SUiPointerTestTarget : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SUiPointerTestTarget)
			: _Button(EKeys::LeftMouseButton)
			, _Capture(false)
		{}
			SLATE_ARGUMENT(FKey, Button)
			SLATE_ARGUMENT(bool, Capture)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Button = InArgs._Button;
			bCapture = InArgs._Capture;
			ChildSlot
			[
				SNew(SBox).WidthOverride(120.0f).HeightOverride(40.0f)
			];
		}

		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() != Button)
			{
				return FReply::Unhandled();
			}
			Seen.Add(TEXT("down"));
			// A drag detection request, as a UMG drag source makes: synthetic moves never trigger it.
			return bCapture ? FReply::Handled().CaptureMouse(AsShared()).DetectDrag(AsShared(), Button)
				: FReply::Handled();
		}

		virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			if (!HasMouseCapture())
			{
				return FReply::Unhandled();
			}
			Seen.Add(TEXT("move"));
			return FReply::Handled();
		}

		virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() != Button)
			{
				return FReply::Unhandled();
			}
			Seen.Add(TEXT("up"));
			ReleasePoint = FVector2D(Event.GetScreenSpacePosition());
			return HasMouseCapture() ? FReply::Handled().ReleaseMouseCapture() : FReply::Handled();
		}

		virtual FReply OnDragDetected(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			Seen.Add(TEXT("drag_detected"));
			return FReply::Unhandled();
		}

		TArray<FString> Seen;
		FVector2D ReleasePoint = FVector2D::ZeroVector;

	private:
		FKey Button;
		bool bCapture = false;
	};

	/** An SButton with a double-click handler, as the action bar's spell button (AcActionBar.cpp). */
	class SUiPointerTestDoubleClickButton : public SButton
	{
	public:
		void Construct(const SButton::FArguments& InArgs, TArray<FString>* InSeen)
		{
			Seen = InSeen;
			SButton::Construct(InArgs);
		}

		virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				Seen->Add(TEXT("double"));
				return FReply::Handled();
			}
			return SButton::OnMouseButtonDoubleClick(Geometry, Event);
		}

	private:
		TArray<FString>* Seen = nullptr;
	};

	/** A button that takes no keyboard focus (as every kit control) and records its clicks in Seen. */
	TSharedRef<SButton> MakeUiPointerTestButton(TArray<FString>& Seen, bool bDoubleClickHandler)
	{
		SButton::FArguments Args;
		Args.IsFocusable(false).OnClicked_Lambda([&Seen]()
		{
			Seen.Add(TEXT("click"));
			return FReply::Handled();
		});
		if (!bDoubleClickHandler)
		{
			return SArgumentNew(Args, SButton);
		}
		return SArgumentNew(Args, SUiPointerTestDoubleClickButton, &Seen);
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerRestoresFocusTest,
	"Mattekar.UI.Pointer.RestoresIncidentalGameViewportFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerRestoresFocusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const uint32 UserIndex = Slate.GetUserIndexForMouse();
	const TWeakPtr<SWidget> SavedFocus = Slate.GetUserFocusedWidget(UserIndex);
	const TSharedRef<SEditableTextBox> Entry = SNew(SEditableTextBox).Text(FText::FromString(TEXT("draft")));
	// Focus receivers in a virtual window, with no SceneViewport or platform window that
	// could capture the mouse. The reply models Slate handing a kit button's focus to game.
	const TSharedRef<SButton> GameViewport = SNew(SButton);
	const TSharedRef<SButton> Prompt = SNew(SButton);
	TSharedPtr<SWidget> ClickFocus = GameViewport;
	TFunction<void()> OnClick;
	int32 Clicks = 0;
	const TSharedRef<SButton> Button = SNew(SButton).IsFocusable(false).OnClicked_Lambda([&]()
	{
		++Clicks;
		if (OnClick)
		{
			OnClick();
		}
		return FReply::Handled().SetUserFocus(ClickFocus.ToSharedRef(), EFocusCause::SetDirectly);
	});
	const TSharedRef<SVerticalBox> Content = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Entry]
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(40.0f)[Button]]
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(40.0f)[GameViewport]]
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(40.0f)[Prompt]];
	const FUiPointerTestWindow Window(MakeUiPointerTestContent(
		SNew(SBox).WidthOverride(200.0f)[Content]), FIntPoint(500, 400));
	Slate.RegisterVirtualWindow(Window.Window);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterVirtualWindow(Window.Window);
		if (const TSharedPtr<SWidget> Previous = SavedFocus.Pin())
		{
			Slate.SetUserFocus(UserIndex, Previous, EFocusCause::SetDirectly);
		}
		else
		{
			Slate.ClearUserFocus(UserIndex, EFocusCause::SetDirectly);
		}
	};
	const auto Click = [&]()
	{
		Window.Paint();
		AcUiPointer::FPlan Plan;
		Plan.Target = Button;
		Plan.Captor = Button;
		Plan.Points.Add(UiPointerTestCentre(*Button));
		return AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate(), GameViewport);
	};
	Window.Paint();
	TestTrue(TEXT("the prior entry can take Slate focus"), Slate.SetUserFocus(UserIndex, Entry));
	const TSharedPtr<SWidget> EntryFocus = Slate.GetUserFocusedWidget(UserIndex);
	TestTrue(TEXT("the text box focuses its editable child"), EntryFocus.IsValid() &&
		EntryFocus != GameViewport && EntryFocus != Prompt);
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const AcUiPointer::FDelivery Delivery = Click();
		TestTrue(TEXT("the click still delivers and releases capture"), Delivery.bCapturedAfterPress &&
			Delivery.bReleaseHandled && Delivery.bCaptorReleased);
		TestTrue(TEXT("successive clicks leave focus in the prior entry"),
			Slate.GetUserFocusedWidget(UserIndex) == EntryFocus);
	}
	TestEqual(TEXT("both clicks ran"), Clicks, 2);
	TestEqual(TEXT("the draft is unchanged"), Entry->GetText().ToString(), FString(TEXT("draft")));

	Slate.ClearUserFocus(UserIndex, EFocusCause::SetDirectly);
	Click();
	TestFalse(TEXT("no prior focus is restored as no focus"), Slate.GetUserFocusedWidget(UserIndex).IsValid());

	Slate.SetUserFocus(UserIndex, Entry);
	ClickFocus = Prompt;
	Click();
	TestTrue(TEXT("a prompt's deliberate focus is kept"), Slate.GetUserFocusedWidget(UserIndex) == Prompt);

	ClickFocus = GameViewport;
	Slate.SetUserFocus(UserIndex, Entry);
	OnClick = [&]() { Entry->SetVisibility(EVisibility::Collapsed); };
	Click();
	TestTrue(TEXT("a now-hidden entry is not refocused"), Slate.GetUserFocusedWidget(UserIndex) == GameViewport);

	Entry->SetVisibility(EVisibility::Visible);
	Window.Paint();
	Slate.SetUserFocus(UserIndex, Entry);
	OnClick = [&]() { Content->RemoveSlot(Entry); };
	Click();
	TestTrue(TEXT("a removed entry is not refocused even if still alive"),
		Slate.GetUserFocusedWidget(UserIndex) == GameViewport);
	return true;
}

// A right click plans like a left one but on any widget; it is routed no further than the target's
// panel, so a tab that ignores the right button reports the press unhandled, and a widget that
// takes the right button sees the press and the release.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerRightClickPlanTest,
	"Mattekar.UI.Pointer.RightClickPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerRightClickPlanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Magic);
	// More learned spells than a page holds: the search, filters, rows and paging all show.
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicSpellValue> Spells;
	for (int32 Index = 0; Index < 210; ++Index)
	{
		FAcMagicSpellValue& Spell = Spells.AddDefaulted_GetRef();
		Spell.SpellId = 1000 + Index;
		Spell.School = 1 + Index % 5;
		Spell.Level = 1 + Index % 8;
		Spell.bLearned = true;
		Spell.Name = FString::Printf(TEXT("Test spell %d"), Index);
	}
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells));
	Magic->SetMagicDomain(Domain);
	Magic->SetMagicOpen(true);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	UWorld& World = *Viewport.World;
	FString Error;

	const TSharedPtr<FJsonObject> Right = ExecuteUiPointerTestLine(World, TEXT("click Magic Tab1 button=right"), Error);
	TestEqual(TEXT("a right click reports its button"), ReadUiPointerTestField(Right, TEXT("button")),
		FString(TEXT("right")));
	TestTrue(TEXT("and plans a press"), Right.IsValid() && Right->HasField(TEXT("press_px")));
	TestEqual(TEXT("this overlay has no game viewport, so nothing is sent"), ReadUiPointerTestField(Right, TEXT("reason")),
		FString(TEXT("no_game_viewport")));
	// The title passes the pointer through: it takes no click of either button.
	for (const TCHAR* Line : {TEXT("click Magic WindowTitle"), TEXT("click Magic WindowTitle button=right")})
	{
		TestEqual(FString::Printf(TEXT("'%s' is not clickable"), Line), ReadUiPointerTestField(
			ExecuteUiPointerTestLine(World, Line, Error), TEXT("reason")), FString(TEXT("not_clickable")));
	}
	// A right press goes only to a kit button or tab: another widget's handler could capture the
	// mouse or open a popup before the op could check anything.
	TestEqual(TEXT("a right press refuses a text field, whose right press opens its own menu"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("click Magic MagicSearch button=right"), Error), TEXT("reason")),
		FString(TEXT("right_click_unsafe_target")));
	TestEqual(TEXT("a kit button takes one"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("click Magic MagicNext button=right"), Error), TEXT("reason")),
		FString(TEXT("no_game_viewport")));
	// ADR 0046 P3-05: kit list rows and check boxes are kit controls too, and a check box takes a
	// left click (it captures the press as a button does); a column header passes the pointer through.
	for (const TCHAR* Line : {TEXT("click Magic MagicSpellRow0 button=right"), TEXT("click Magic MagicSchool1 button=right"),
		TEXT("click Magic MagicSchool1"), TEXT("click Magic MagicSpellRow0")})
	{
		TestEqual(FString::Printf(TEXT("'%s' plans"), Line), ReadUiPointerTestField(
			ExecuteUiPointerTestLine(World, Line, Error), TEXT("reason")), FString(TEXT("no_game_viewport")));
	}
	for (const TCHAR* Line : {TEXT("click Magic MagicSpellHeader"), TEXT("click Magic MagicSpellHeader button=right")})
	{
		TestEqual(FString::Printf(TEXT("a column header takes no click: '%s'"), Line), ReadUiPointerTestField(
			ExecuteUiPointerTestLine(World, Line, Error), TEXT("reason")), FString(TEXT("not_clickable")));
	}
	TestNull(TEXT("a right double click is malformed"),
		ExecuteUiPointerTestLine(World, TEXT("click Magic Tab1 button=right count=2"), Error).Get());
	TestNull(TEXT("and so is a middle button"),
		ExecuteUiPointerTestLine(World, TEXT("click Magic Tab1 button=middle"), Error).Get());

	AcUiPointer::FRequest Request;
	Request.WidgetName = TEXT("Tab1");
	Request.Button = AcUiPointer::EButton::Right;
	AcUiPointer::FPlan Plan;
	if (!TestNull(TEXT("the right click plans on the tab"), AcUiPointer::PlanRequest(*Magic, Request, Plan)))
	{
		return false;
	}
	const UAcUiTabStrip* FrameTabs = Magic->GetWindowFrame()->GetTabStrip();
	TestTrue(TEXT("and bubbles no further than the tab itself"),
		Plan.CutAt.IsValid() && Plan.CutAt == FrameTabs->GetTabButton(1)->GetCachedWidget());
	const UAcUiTabStrip* Tabs = Magic->GetWindowFrame()->GetTabStrip();
	const int32 SelectedBefore = Tabs->GetSelectedIndex();
	const AcUiPointer::FDelivery Ignored = AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
	TestTrue(TEXT("the press reached the tab"), Ignored.bRouted);
	TestFalse(TEXT("a tab ignores the right press"), Ignored.bPressHandled);
	TestFalse(TEXT("and the right release"), Ignored.bReleaseHandled);
	TestTrue(TEXT("nothing took the mouse"), !Ignored.bCapturedAfterPress && Ignored.bCaptorReleased &&
		!FSlateApplication::Get().HasAnyMouseCaptor());
	TestEqual(TEXT("and the tab did not switch"), Tabs->GetSelectedIndex(), SelectedBefore);

	TSharedPtr<SUiPointerTestTarget> Target;
	const TSharedRef<SOverlay> Content = MakeUiPointerTestContent(
		SAssignNew(Target, SUiPointerTestTarget).Button(EKeys::RightMouseButton).Capture(true));
	const FUiPointerTestWindow TargetWindow(Content, FIntPoint(400, 300));
	TargetWindow.Paint();
	AcUiPointer::FPlan Handled;
	Handled.Button = AcUiPointer::EButton::Right;
	Handled.Target = Target;
	Handled.Captor = Target;
	Handled.CutAt = Content;
	Handled.Points.Add(UiPointerTestCentre(*Target));
	const AcUiPointer::FDelivery Taken =
		AcUiPointer::Inject(Handled, TargetWindow.PathAt(Handled.Points[0]), TargetWindow.Locate());
	TestTrue(TEXT("a widget that takes the right button handles the press"), Taken.bPressHandled &&
		Taken.bCapturedAfterPress);
	TestTrue(TEXT("and the release, which lets it go"), Taken.bReleaseHandled && Taken.bCaptorReleased);
	TestEqual(TEXT("it saw one press and one release"), FString::Join(Target->Seen, TEXT(",")),
		FString(TEXT("down,up")));
	return true;
}

// count=2 sends what Windows sends for a double click: press, release, double click, release.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerDoubleClickDeliversTest,
	"Mattekar.UI.Pointer.DoubleClickDelivers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerDoubleClickDeliversTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	const auto DoubleClick = [](bool bDoubleClickHandler, TArray<FString>& Seen)
	{
		const TSharedRef<SButton> Button = MakeUiPointerTestButton(Seen, bDoubleClickHandler);
		const FUiPointerTestWindow Window(MakeUiPointerTestContent(
			SNew(SBox).WidthOverride(120.0f).HeightOverride(40.0f)[Button]), FIntPoint(400, 300));
		Window.Paint();
		AcUiPointer::FPlan Plan;
		Plan.Count = 2;
		Plan.Target = Button;
		Plan.Captor = Button;
		Plan.Points.Add(UiPointerTestCentre(*Button));
		return AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
	};

	TArray<FString> Seen;
	const AcUiPointer::FDelivery Delivery = DoubleClick(true, Seen);
	TestEqual(TEXT("a button with a double-click handler sees one click, then one double click"),
		FString::Join(Seen, TEXT(",")), FString(TEXT("click,double")));
	TestTrue(TEXT("the first press was captured by the button and clicked it on the release over it"),
		Delivery.bCapturedAfterPress && Delivery.bReleaseHandled && Delivery.bHoveredAtRelease);
	TestTrue(TEXT("the double click was handled"), Delivery.bDoubleClickHandled);
	TestTrue(TEXT("and nothing holds the mouse after the second release"), Delivery.bCaptorReleased &&
		!FSlateApplication::Get().HasAnyMouseCaptor());

	TArray<FString> PlainSeen;
	const AcUiPointer::FDelivery Plain = DoubleClick(false, PlainSeen);
	TestEqual(TEXT("a plain button takes the double click as a second press: two clicks"),
		FString::Join(PlainSeen, TEXT(",")), FString(TEXT("click,click")));
	TestTrue(TEXT("its double click and its second release are handled"), Plain.bDoubleClickHandled &&
		Plain.bFinalReleaseHandled && Plain.bCaptorReleased);
	return true;
}

// A double click is refused, and sends nothing, where its press would land on something else.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerDoubleClickRefusedOffTargetTest,
	"Mattekar.UI.Pointer.DoubleClickRefusedOffTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerDoubleClickRefusedOffTargetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Magic);
	Magic->SetMagicOpen(true);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	// A shown window registers its pointer blockers when it ticks.
	UAcHudPanel* Panel = Magic;
	Panel->NativeTick(Magic->GetCachedGeometry(), 0.0f);
	Window.Paint();

	AcUiPointer::FRequest Request;
	Request.WidgetName = TEXT("Tab1");
	Request.Count = 2;
	AcUiPointer::FPlan Plan;
	if (!TestNull(TEXT("a double click plans on the tab"), AcUiPointer::PlanRequest(*Magic, Request, Plan)))
	{
		return false;
	}
	const auto FindPressRefusal = [&Window, &Plan]()
	{
		AcUiPointer::FPreconditions Preconditions;
		AcUiPointer::ReadPressPreconditions(Plan, Window.PathAt(Plan.Points[0]), &Window.Window.Get(),
			Preconditions);
		const TCHAR* Reason = AcUiPointer::FindRefusal(Preconditions);
		return FString(Reason != nullptr ? Reason : TEXT("none"));
	};
	TestEqual(TEXT("at its tab the press lands on the tab"), FindPressRefusal(), FString(TEXT("none")));

	// A surface over the tab, as a window above Magic would be.
	Viewport.Layer->AddSlot(1000)
	[
		SNew(SBorder).Visibility(EVisibility::Visible)
	];
	Window.Paint();
	TestEqual(TEXT("covered, the double click is refused before anything is sent"), FindPressRefusal(),
		FString(TEXT("path_misses_target")));
	return true;
}

// The tooltip op renders a widget's tooltip offscreen and returns its words; a widget without one
// is refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerTooltipPreviewTest,
	"Mattekar.UI.Pointer.TooltipPreviewRendersContent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerTooltipPreviewTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the tooltip render checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Magic);
	Magic->SetMagicOpen(true);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	UWorld& World = *Viewport.World;
	FString Error;

	// The close control's accessible label is its tooltip, on the shared Mattekar surface.
	const TSharedPtr<FJsonObject> Close = ExecuteUiPointerTestLine(World, TEXT("tooltip Magic WindowClose"), Error);
	TestEqual(TEXT("the close control's tooltip is rendered"), ReadUiPointerTestField(Close, TEXT("result")),
		FString(TEXT("rendered")));
	TestEqual(TEXT("from the shared tooltip"), ReadUiPointerTestField(Close, TEXT("source")), FString(TEXT("shared")));
	TestEqual(TEXT("carrying the close control's words"), ReadUiPointerTestField(Close, TEXT("text")),
		FString(TEXT("Close Magic")));
	bool bShown = false;
	const TArray<TSharedPtr<FJsonValue>>* Runs = nullptr;
	if (Close.IsValid() && Close->TryGetArrayField(TEXT("runs"), Runs))
	{
		for (const TSharedPtr<FJsonValue>& Run : *Runs)
		{
			FString Text;
			bShown |= Run->AsObject()->TryGetStringField(TEXT("text"), Text) && Text == TEXT("Close Magic");
		}
	}
	TestTrue(TEXT("and the render shows them"), bShown);
	const FVector2D Size = ReadUiPointerTestPair(Close, TEXT("size_px"));
	TestTrue(FString::Printf(TEXT("at a real size (%s)"), *Size.ToString()), Size.X > 0.0 && Size.Y > 0.0);

	TestEqual(TEXT("a widget with no tooltip is refused"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("tooltip Magic WindowTitle"), Error), TEXT("reason")),
		FString(TEXT("no_tooltip")));
	TestEqual(TEXT("and so is one the panel does not have"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("tooltip Magic NoSuchWidget"), Error), TEXT("reason")),
		FString(TEXT("widget_missing")));
	TestNull(TEXT("a tooltip needs a widget"), ExecuteUiPointerTestLine(World, TEXT("tooltip Magic"), Error).Get());

	// A widget's own Slate tooltip (the UMG one), when it registered none with the shared surface.
	UButton* Plain = NewObject<UButton>(GetTransientPackage());
	const TSharedRef<SWidget> PlainSlate = Plain->TakeWidget();
	Plain->SetToolTipText(FText::FromString(TEXT("Plain words")));
	AcUiTooltipPreview::FPreview Preview;
	TestNull(TEXT("a Slate tooltip renders"), AcUiTooltipPreview::Render(*Plain, Preview));
	TestEqual(TEXT("from the widget itself"), FString(Preview.Source), FString(TEXT("slate")));
	TestTrue(FString::Printf(TEXT("showing its words (%s)"), *Preview.Text), Preview.Text.Contains(TEXT("Plain words")));
	return true;
}

// handle=grip presses the resize grip; the plan predicts the size the resize's clamp leaves, and
// the resize sets exactly that size.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerGripDragPlanTest,
	"Mattekar.UI.Pointer.GripDragPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerGripDragPlanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	// The sheet (ADR 0046 P3-21) resizes by its frame's grip; the layout starts unlocked for the
	// unframed window at the end.
	FUiPointerTestLayoutLock Unlocked(1);
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet =
		CreateWidget<UAcCharacterSheetWidget>(Viewport.World, UAcCharacterSheetWidget::StaticClass());
	if (!TestNotNull(TEXT("the character sheet is created"), Sheet))
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	WindowManager->Present(Sheet);
	Sheet->SetCharacterSheetOpen(true);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	UWorld& World = *Viewport.World;
	FString Error;

	const TSharedPtr<FJsonObject> Planned =
		ExecuteUiPointerTestLine(World, TEXT("drag CharacterSheet grip -300 -40"), Error);
	TestEqual(TEXT("a grip drag reports its handle"), ReadUiPointerTestField(Planned, TEXT("handle")),
		FString(TEXT("grip")));
	const FVector2D Start = ReadUiPointerTestPair(Planned, TEXT("start_size_units"));
	const FVector2D Expected = ReadUiPointerTestPair(Planned, TEXT("expected_size_units"));
	TestTrue(FString::Printf(TEXT("the drag asks for less than the sheet's 640 unit minimum width (from %s)"),
		*Start.ToString()), Start.X > 0.0 && Start.X - 300.0 < 640.0);
	TestTrue(FString::Printf(TEXT("the plan holds the width at the minimum and follows the height (%s)"),
		*Expected.ToString()), FMath::IsNearlyEqual(Expected.X, 640.0, 0.05) &&
		FMath::IsNearlyEqual(Expected.Y, Start.Y - 40.0, 0.05));
	TestEqual(TEXT("this overlay has no game viewport, so nothing is sent"),
		ReadUiPointerTestField(Planned, TEXT("reason")), FString(TEXT("no_game_viewport")));

	AcUiPointer::FRequest Request;
	Request.bDrag = true;
	Request.Handle = AcUiPointer::EHandle::Grip;
	Request.DeltaUnits = FVector2D(-300.0, -40.0);
	AcUiPointer::FPlan Plan;
	if (!TestNull(TEXT("the grip plans"), AcUiPointer::PlanRequest(*Sheet, Request, Plan)))
	{
		return false;
	}
	const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
	TestTrue(TEXT("the sheet took the press and let go on the release"), Delivery.bCapturedAfterPress &&
		Delivery.bReleaseHandled && Delivery.bCaptorReleased);
	FVector2D Size = FVector2D::ZeroVector;
	const bool bSized = Sheet->GetResizableSize(Size);
	TestTrue(FString::Printf(TEXT("the resize set the size the plan predicted (%s, predicted %s)"),
		*Size.ToString(), *Plan.ExpectedSize.ToString()), bSized && Size.Equals(Plan.ExpectedSize, 0.5));

	// The jump bar is a fixed size (every window is resizable on the kit): it has no grip (refused
	// before any geometry is read).
	UAcJumpBarWidget* JumpBar = CreateWidget<UAcJumpBarWidget>(Viewport.World, UAcJumpBarWidget::StaticClass());
	if (!TestNotNull(TEXT("the jump bar is created"), JumpBar))
	{
		return false;
	}
	ON_SCOPE_EXIT { JumpBar->RemoveFromParent(); };
	WindowManager->Present(JumpBar);
	JumpBar->SetChargeState(true, 0.5f);
	TestEqual(TEXT("a panel without a resizable root has no grip"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("drag JumpBar grip 5 5"), Error), TEXT("reason")),
		FString(TEXT("not_resizable")));
	JumpBar->SetChargeState(false, 0.0f);

	// Magic (ADR 0046 P3-05) resizes by its frame's grip, even with the HUD locked, and never below
	// its registry minimum.
	Unlocked.Set(0);
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	Window.Paint();
	const TSharedPtr<FJsonObject> Shrink = ExecuteUiPointerTestLine(World, TEXT("drag Magic grip -200 -200"), Error);
	const FVector2D MagicExpected = ReadUiPointerTestPair(Shrink, TEXT("expected_size_units"));
	TestTrue(FString::Printf(TEXT("a grip drag past Magic's minimum plans to hold it at 540x650 (%s)"),
		*MagicExpected.ToString()), MagicExpected.Equals(FVector2D(540.0, 650.0), 0.05));
	// A panel not on the window frame (Chat, a HUD element) resizes only with the HUD layout unlocked.
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>();
	ChatDomain->BindForTesting(Viewport.World, WindowManager);
	ChatDomain->EnsureWindowsForTesting();
	if (!TestNotNull(TEXT("the chat window is created"), ChatDomain->GetPrimaryWindow()))
	{
		return false;
	}
	ON_SCOPE_EXIT { ChatDomain->OnBridgeLost(); };
	TestEqual(TEXT("with the HUD locked an unframed panel keeps its size"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("drag Chat grip 5 5"), Error), TEXT("reason")),
		FString(TEXT("layout_locked")));
	return true;
}

// handle=widget presses a widget and runs its own capture gesture: it gets the press, each step
// and the release where the plan drops it; a UMG drag detection never fires on synthetic moves.
// Only a gesture tooling may run (a Chat tab dragged out of its strip) is planned: any other widget
// is refused before anything is sent, since its handlers' replies could reach the real cursor.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerWidgetDragPlanTest,
	"Mattekar.UI.Pointer.WidgetDragPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerWidgetDragPlanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	// The Chat window as its domain makes it: its tabs drag out of the strip.
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>();
	ChatDomain->BindForTesting(Viewport.World, WindowManager);
	ChatDomain->EnsureWindowsForTesting();
	UAcChatWidget* Chat = ChatDomain->GetPrimaryWindow();
	if (!TestTrue(TEXT("the magic and chat windows are created"), Magic && Chat))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		ChatDomain->OnBridgeLost();
	};
	WindowManager->Present(Magic);
	// A learned spell, so the spellbook shows its search field.
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicSpellValue> Spells;
	FAcMagicSpellValue& Spell = Spells.AddDefaulted_GetRef();
	Spell.SpellId = 1000;
	Spell.School = 1;
	Spell.Level = 1;
	Spell.bLearned = true;
	Spell.Name = TEXT("Test spell");
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells));
	Magic->SetMagicDomain(Domain);
	Magic->SetMagicOpen(true);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	UWorld& World = *Viewport.World;
	FString Error;

	const TSharedPtr<FJsonObject> Planned =
		ExecuteUiPointerTestLine(World, TEXT("drag Chat widget 30 -80 widget=ChatTabs/Tab1"), Error);
	TestEqual(TEXT("a widget drag reports its handle"), ReadUiPointerTestField(Planned, TEXT("handle")),
		FString(TEXT("widget")));
	TestEqual(TEXT("and its widget"), ReadUiPointerTestField(Planned, TEXT("widget")), FString(TEXT("ChatTabs/Tab1")));
	TestEqual(TEXT("the Combat tab plans (this overlay has no game viewport, so nothing is sent)"),
		ReadUiPointerTestField(Planned, TEXT("reason")), FString(TEXT("no_game_viewport")));
	const FVector2D Press = ReadUiPointerTestPair(Planned, TEXT("press_px"));
	const FVector2D Release = ReadUiPointerTestPair(Planned, TEXT("release_px"));
	const UAcUiTabStrip* Strip = Cast<UAcUiTabStrip>(Chat->WidgetTree->FindWidget(TEXT("ChatTabs")));
	const UWidget* CombatTab = Strip != nullptr ? Strip->GetTabButton(1) : nullptr;
	const TSharedPtr<SWidget> TabSlate = CombatTab != nullptr ? CombatTab->GetCachedWidget() : nullptr;
	TestTrue(FString::Printf(TEXT("pressed at the tab's centre (%s)"), *Press.ToString()),
		TabSlate.IsValid() && Press.Equals(UiPointerTestCentre(*TabSlate), 1.0));
	TestTrue(FString::Printf(TEXT("and released the delta away (%s)"), *Release.ToString()),
		(Release - Press).Equals(FVector2D(30.0, -80.0), 1.0));
	TestNull(TEXT("a widget drag needs its widget"),
		ExecuteUiPointerTestLine(World, TEXT("drag Chat widget 30 -80"), Error).Get());
	TestNull(TEXT("and only a widget drag takes one"),
		ExecuteUiPointerTestLine(World, TEXT("drag Magic title 30 -20 widget=Tab1"), Error).Get());
	TestEqual(TEXT("a widget the panel does not have"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("drag Magic widget 5 5 widget=NoSuchWidget"), Error), TEXT("reason")),
		FString(TEXT("widget_missing")));
	// Any other widget's press, even a kit tab that ignores drags, is refused before anything is sent.
	for (const TCHAR* Line : {TEXT("drag Magic widget 30 -20 widget=Tab1"), TEXT("drag Magic widget 30 -20 widget=MagicSearch"),
		TEXT("drag Chat widget 0 -80 widget=ChatScroll"), TEXT("drag Chat widget 0 -80 widget=ChatEntry")})
	{
		const TSharedPtr<FJsonObject> Refused = ExecuteUiPointerTestLine(World, Line, Error);
		TestEqual(FString::Printf(TEXT("'%s' is refused"), Line), ReadUiPointerTestField(Refused, TEXT("reason")),
			FString(TEXT("widget_drag_unsafe_target")));
		TestFalse(FString::Printf(TEXT("'%s' plans no press"), Line), Refused.IsValid() && Refused->HasField(TEXT("press_px")));
	}
	AcUiPointer::FRequest Request;
	Request.bDrag = true;
	Request.Handle = AcUiPointer::EHandle::Widget;
	Request.WidgetName = TEXT("ChatTabs/Tab1");
	Request.DeltaUnits = FVector2D(30.0, -80.0);
	AcUiPointer::FPlan TabPlan;
	TestNull(TEXT("the Combat tab plans"), AcUiPointer::PlanRequest(*Chat, Request, TabPlan));
	TestFalse(TEXT("with no one captor to expect: the gesture chooses"), TabPlan.Captor.IsValid());
	const AcUiPointer::FDelivery TornOff = AcUiPointer::Inject(TabPlan, Window.PathAt(TabPlan.Points[0]), Window.Locate());
	TestTrue(TEXT("the tab took the press and let go on the release"), TornOff.bCapturedAfterPress &&
		TornOff.bReleaseHandled && TornOff.bCaptorReleased);
	TestTrue(TEXT("the Combat tab is its own window now"), ChatDomain->IsTabDetached(AcChatTabs::CombatTabId) &&
		ChatDomain->FindTabWindow(AcChatTabs::CombatTabId) != nullptr);
	TestEqual(TEXT("and the Chat window's strip shows the rest"), ChatDomain->GetAttachedTabIds(),
		TArray<FString>{AcChatTabs::MainTabId});
	TestEqual(TEXT("the drag selected nothing"), ChatDomain->GetSelectedTabId(), FString(AcChatTabs::MainTabId));
	// The Chat window's last tab cannot drag out: the strip keeps one (its main tab's drag moves Chat, P3-27c).
	AcUiPointer::FRequest LastRequest = Request;
	LastRequest.WidgetName = TEXT("ChatTabs/Tab0");
	AcUiPointer::FPlan LastPlan;
	Window.Paint();
	if (TestNull(TEXT("the last tab plans"), AcUiPointer::PlanRequest(*Chat, LastRequest, LastPlan)))
	{
		AcUiPointer::Inject(LastPlan, Window.PathAt(LastPlan.Points[0]), Window.Locate());
		TestEqual(TEXT("but stays on the strip"), ChatDomain->GetAttachedTabIds(), TArray<FString>{AcChatTabs::MainTabId});
	}
	TestNull(TEXT("no window is left following a drag"), ChatDomain->GetTabDragPreview());
	// P3-27c: the same gesture dropped on the strip reorders: Combat, back on it, dragged before Chat.
	ChatDomain->ReattachTab(AcChatTabs::CombatTabId);
	Window.Paint();
	Window.Paint();
	const UWidget* ChatTab = Strip != nullptr ? Strip->GetTabButton(0) : nullptr;
	const UWidget* BackTab = Strip != nullptr ? Strip->GetTabButton(1) : nullptr;
	if (TestTrue(TEXT("Combat is back on the strip"), ChatTab != nullptr && BackTab != nullptr))
	{
		const FGeometry& ChatGeometry = ChatTab->GetCachedGeometry();
		const FVector2D Target(ChatGeometry.LocalToAbsolute(ChatGeometry.GetLocalSize() * FVector2D(0.1, 0.5)));
		AcUiPointer::FRequest Reorder = Request;
		Reorder.DeltaUnits = Target - UiPointerTestCentre(*BackTab->GetCachedWidget());
		AcUiPointer::FPlan ReorderPlan;
		if (TestNull(TEXT("a reorder plans"), AcUiPointer::PlanRequest(*Chat, Reorder, ReorderPlan)))
		{
			AcUiPointer::Inject(ReorderPlan, Window.PathAt(ReorderPlan.Points[0]), Window.Locate());
			TestEqual(TEXT("dropped before Chat, Combat moves there"), ChatDomain->GetAttachedTabIds(),
				TArray<FString>({AcChatTabs::CombatTabId, AcChatTabs::MainTabId}));
			TestTrue(TEXT("with no window following and no drag left open"), ChatDomain->GetTabDragPreview() == nullptr &&
				!ChatDomain->IsTabDragActive());
		}
	}

	TSharedPtr<SUiPointerTestTarget> Target;
	const FUiPointerTestWindow TargetWindow(MakeUiPointerTestContent(
		SAssignNew(Target, SUiPointerTestTarget).Capture(true)), FIntPoint(400, 300));
	TargetWindow.Paint();
	AcUiPointer::FPlan Plan;
	Plan.bDrag = true;
	Plan.Target = Target;
	const FVector2D From = UiPointerTestCentre(*Target);
	const FVector2D To = From + FVector2D(0.0, 80.0);
	for (int32 Step = 0; Step <= 4; ++Step)
	{
		Plan.Points.Add(FMath::Lerp(From, To, Step / 4.0));
	}
	const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, TargetWindow.PathAt(From), TargetWindow.Locate());
	TestTrue(TEXT("the widget's gesture took the press and let go on the release"), Delivery.bCapturedAfterPress &&
		Delivery.bReleaseHandled && Delivery.bCaptorReleased);
	TestEqual(TEXT("it saw the press, every step and the release, and no drag detection"),
		FString::Join(Target->Seen, TEXT(",")), FString(TEXT("down,move,move,move,up")));
	TestTrue(FString::Printf(TEXT("released where the plan drops it (%s)"), *Target->ReleasePoint.ToString()),
		Target->ReleasePoint.Equals(To, 0.01));
	return true;
}

// Tooling never writes the player's layout profile: a title drag and a grip resize sent by the op
// move and size the windows for this session, but record nothing and queue no write. A Chat tab's
// tear-off, the gesture tooling runs, records neither its detached flag nor, a tick later, the
// detached window's drop point, and a tab tooling adds is not recorded either. The player's own
// commits still record.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerToolingLayoutTest,
	"Mattekar.UI.Pointer.ToolingNeverWritesTheLayoutProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerToolingLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	// The windows' own layout is unlocked for the test; the sheet resizes by its frame's grip.
	FUiPointerTestLayoutLock Unlocked(1);
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ToolingLayout"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	FAcLayoutProfileStore& Profiles = WindowManager->GetLayoutProfiles();
	Profiles.SetRoot(Root);
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000dd");
	Scope.bWritable = true;
	WindowManager->ActivateLayoutProfile(Scope, 0x50000003u);
	ON_SCOPE_EXIT { Profiles.Deactivate(); };
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcCharacterSheetWidget* Sheet =
		CreateWidget<UAcCharacterSheetWidget>(Viewport.World, UAcCharacterSheetWidget::StaticClass());
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>();
	ChatDomain->BindForTesting(Viewport.World, WindowManager);
	ChatDomain->EnsureWindowsForTesting();
	UAcChatWidget* Chat = ChatDomain->GetPrimaryWindow();
	if (!TestTrue(TEXT("the profile is writable and the windows are created"),
		Profiles.IsWritable() && Magic && Sheet && Chat))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		Sheet->RemoveFromParent();
		ChatDomain->OnBridgeLost();
	};
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	WindowManager->Present(Sheet);
	Sheet->SetCharacterSheetOpen(true);
	// The windows take their default placements (the cascade keeps Magic's title bar clear).
	for (UAcHudPanel* Panel : {static_cast<UAcHudPanel*>(Magic), static_cast<UAcHudPanel*>(Sheet)})
	{
		Panel->NativeTick(FGeometry::MakeRoot(FVector2D(1920.0, 1080.0), FSlateLayoutTransform()), 0.0f);
	}
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	const auto ExpectNothingRecorded = [this, &Profiles, &Root](const TCHAR* Id, const TCHAR* When)
	{
		TestNull(FString::Printf(TEXT("%s: nothing is recorded for %s"), When, Id), Profiles.Find(Id));
		TestFalse(FString::Printf(TEXT("%s: no write is queued"), When), Profiles.HasPendingWrite());
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
		TestEqual(FString::Printf(TEXT("%s: no profile file is written"), When), Files.Num(), 0);
	};

	// A title drag through the op's injection path.
	AcUiPointer::FRequest Move;
	Move.bDrag = true;
	Move.DeltaUnits = FVector2D(-200.0, 40.0);
	AcUiPointer::FPlan MovePlan;
	if (!TestNull(TEXT("Magic's title drag plans"), AcUiPointer::PlanRequest(*Magic, Move, MovePlan)))
	{
		return false;
	}
	const FAcHudPanelLayoutFacts BeforeMove = Magic->MeasureLayoutFacts();
	const AcUiPointer::FDelivery Moved = AcUiPointer::Inject(MovePlan, Window.PathAt(MovePlan.Points[0]), Window.Locate());
	TestTrue(TEXT("the title bar took the press and let go"), Moved.bCapturedAfterPress && Moved.bReleaseHandled &&
		Moved.bCaptorReleased);
	const FAcHudPanelLayoutFacts AfterMove = Magic->MeasureLayoutFacts();
	TestTrue(TEXT("the window moved for this session"), AfterMove.bHasSavedAnchor &&
		!(BeforeMove.bHasSavedAnchor && AfterMove.SavedAnchor.Equals(BeforeMove.SavedAnchor, 0.001)));
	ExpectNothingRecorded(TEXT("Magic"), TEXT("a tooling title drag"));

	// A grip resize through the same path.
	AcUiPointer::FRequest Resize;
	Resize.bDrag = true;
	Resize.Handle = AcUiPointer::EHandle::Grip;
	Resize.DeltaUnits = FVector2D(-120.0, -40.0);
	AcUiPointer::FPlan ResizePlan;
	if (!TestNull(TEXT("the sheet's grip plans"), AcUiPointer::PlanRequest(*Sheet, Resize, ResizePlan)))
	{
		return false;
	}
	const AcUiPointer::FDelivery Resized =
		AcUiPointer::Inject(ResizePlan, Window.PathAt(ResizePlan.Points[0]), Window.Locate());
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(TEXT("the grip took the press and let go"), Resized.bCapturedAfterPress && Resized.bReleaseHandled &&
		Resized.bCaptorReleased);
	TestTrue(FString::Printf(TEXT("the window was sized for this session (%s, from %s)"), *Size.ToString(),
		*ResizePlan.StartSize.ToString()), Sheet->GetResizableSize(Size) && !Size.Equals(ResizePlan.StartSize, 0.5));
	ExpectNothingRecorded(TEXT("CharacterSheet"), TEXT("a tooling resize"));

	// A Chat tab's tear-off: the domain records the detached flag through the window manager inside
	// the op, and the detached window records its drop point on its first tick, after it.
	const FVector2D Drop = FVector2D(Chat->GetCachedGeometry().GetAbsolutePosition()) + FVector2D(300.0, -200.0);
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		ChatDomain->DetachTab(AcChatTabs::CombatTabId, &Drop);
	}
	UAcChatWidget* Combat = ChatDomain->FindTabWindow(AcChatTabs::CombatTabId);
	if (!TestNotNull(TEXT("the tear-off opens the tab's window"), Combat))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	Combat->NativeTick(Combat->GetCachedGeometry(), 0.0f);
	TestTrue(TEXT("the detached window is placed at its drop point"), Combat->MeasureLayoutFacts().bHasSavedAnchor);
	TestFalse(TEXT("a tooling tear-off is not recorded"), WindowManager->IsPanelDetached(TEXT("Chat.Combat")));
	ExpectNothingRecorded(TEXT("Chat.Combat"), TEXT("a tooling tear-off"));
	// A tab tooling adds lasts the session only.
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		TestFalse(TEXT("tooling adds a tab"), ChatDomain->AddTab().IsEmpty());
	}
	TArray<FAcLayoutChatTab> RecordedTabs;
	TestFalse(TEXT("which is not recorded"), WindowManager->GetChatTabs(RecordedTabs));
	ExpectNothingRecorded(TEXT("Chat"), TEXT("a tooling tab add"));
	// P3-27c: the op's tab drag, dropped on the strip, reorders for the session only; dropped off it,
	// the window that followed the drag is the tab's one window, recorded nowhere.
	const FString AddedTab = ChatDomain->GetAttachedTabIds().Last();
	Window.Paint();
	Window.Paint();
	const UAcUiTabStrip* ChatStrip = Cast<UAcUiTabStrip>(Chat->WidgetTree->FindWidget(TEXT("ChatTabs")));
	if (TestTrue(TEXT("the added tab is on the strip"), ChatStrip != nullptr && ChatStrip->GetTabCount() == 2))
	{
		const FGeometry& FirstGeometry = ChatStrip->GetTabButton(0)->GetCachedGeometry();
		const FVector2D Target(FirstGeometry.LocalToAbsolute(FirstGeometry.GetLocalSize() * FVector2D(0.1, 0.5)));
		AcUiPointer::FRequest Reorder;
		Reorder.bDrag = true;
		Reorder.Handle = AcUiPointer::EHandle::Widget;
		Reorder.WidgetName = TEXT("ChatTabs/Tab1");
		Reorder.DeltaUnits = Target - UiPointerTestCentre(*ChatStrip->GetTabButton(1)->GetCachedWidget());
		AcUiPointer::FPlan ReorderPlan;
		if (TestNull(TEXT("a tooling reorder plans"), AcUiPointer::PlanRequest(*Chat, Reorder, ReorderPlan)))
		{
			AcUiPointer::Inject(ReorderPlan, Window.PathAt(ReorderPlan.Points[0]), Window.Locate());
			TestEqual(TEXT("the tooling drag reorders"), ChatDomain->GetAttachedTabIds()[0], AddedTab);
			TestFalse(TEXT("for the session only"), WindowManager->GetChatTabs(RecordedTabs));
			ExpectNothingRecorded(TEXT("Chat"), TEXT("a tooling reorder"));
		}
		Window.Paint();
		Window.Paint();
		// The strip's second tab (its first moves Chat): Main, after the reorder.
		AcUiPointer::FRequest TearOff = Reorder;
		TearOff.WidgetName = TEXT("ChatTabs/Tab1");
		TearOff.DeltaUnits = FVector2D(200.0, -300.0);
		AcUiPointer::FPlan TearOffPlan;
		const FString TornTab = AcChatTabs::MainTabId;
		UAcChatWidget* TornWindow = nullptr;
		if (TestNull(TEXT("a tooling tear-off plans"), AcUiPointer::PlanRequest(*Chat, TearOff, TearOffPlan)))
		{
			AcUiPointer::Inject(TearOffPlan, Window.PathAt(TearOffPlan.Points[0]), Window.Locate());
			TornWindow = ChatDomain->FindTabWindow(TornTab);
			TestTrue(TEXT("the tab is its own window, the one that followed the drag"), TornWindow != nullptr &&
				ChatDomain->GetTabDragPreview() == nullptr && !TornWindow->IsDragPreview());
			Window.Paint();
			Window.Paint();
			if (TornWindow != nullptr)
			{
				TornWindow->NativeTick(TornWindow->GetCachedGeometry(), 0.0f);
			}
			TestFalse(TEXT("a tooling tear-off is not recorded"), WindowManager->IsPanelDetached(UAcChatDomain::TabPanelId(TornTab)));
			ExpectNothingRecorded(*UAcChatDomain::TabPanelId(TornTab).ToString(), TEXT("a tooling drag's tear-off"));
		}
		// P3-27c: that window's tab (its main tab) dragged onto Combat's window's strip docks the whole window
		// there, for the session only.
		Window.Paint();
		Window.Paint();
		const UAcUiTabStrip* CombatStrip = Cast<UAcUiTabStrip>(Combat->WidgetTree->FindWidget(TEXT("ChatTabs")));
		const UAcUiTabStrip* TornStrip = TornWindow != nullptr ? Cast<UAcUiTabStrip>(TornWindow->WidgetTree->FindWidget(TEXT("ChatTabs"))) : nullptr;
		if (TestTrue(TEXT("both windows have their strips"), CombatStrip != nullptr && TornStrip != nullptr &&
			CombatStrip->GetTabButton(0) != nullptr && TornStrip->GetTabButton(0) != nullptr))
		{
			const FGeometry& CombatGeometry = CombatStrip->GetTabButton(0)->GetCachedGeometry();
			const FVector2D AfterCombat(CombatGeometry.LocalToAbsolute(CombatGeometry.GetLocalSize() * FVector2D(0.9, 0.5)));
			AcUiPointer::FRequest Dock = Reorder;
			Dock.WidgetName = TEXT("ChatTabs/Tab0");
			Dock.DeltaUnits = AfterCombat - UiPointerTestCentre(*TornStrip->GetTabButton(0)->GetCachedWidget());
			AcUiPointer::FPlan DockPlan;
			if (TestNull(TEXT("a tooling dock plans"), AcUiPointer::PlanRequest(*TornWindow, Dock, DockPlan)))
			{
				AcUiPointer::Inject(DockPlan, Window.PathAt(DockPlan.Points[0]), Window.Locate());
				TestEqual(TEXT("the tooling drag docks it after Combat"), ChatDomain->GetWindowTabIds(AcChatTabs::CombatTabId),
					TArray<FString>({AcChatTabs::CombatTabId, TornTab}));
				TestFalse(TEXT("for the session only"), WindowManager->GetChatTabs(RecordedTabs));
				ExpectNothingRecorded(TEXT("Chat"), TEXT("a tooling dock"));
				ExpectNothingRecorded(*UAcChatDomain::TabPanelId(TornTab).ToString(), TEXT("a tooling dock"));
			}
		}
	}

	// The player's own tear-off records both, and the player's own move records its place.
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		ChatDomain->ReattachTab(AcChatTabs::CombatTabId);
	}
	const FVector2D PlayerDrop = Drop + FVector2D(40.0, 0.0);
	ChatDomain->DetachTab(AcChatTabs::CombatTabId, &PlayerDrop);
	Combat = ChatDomain->FindTabWindow(AcChatTabs::CombatTabId);
	if (!TestNotNull(TEXT("the player's tear-off opens the tab's window"), Combat))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	Combat->NativeTick(Combat->GetCachedGeometry(), 0.0f);
	const FAcLayoutEntry* CombatEntry = Profiles.Find(TEXT("Chat.Combat"));
	TestTrue(TEXT("a player's tear-off records the detached window and its place"),
		WindowManager->IsPanelDetached(TEXT("Chat.Combat")) && CombatEntry != nullptr && CombatEntry->bHasAnchor);
	WindowManager->RecordPanelPlacement(TEXT("Magic"), FVector2D(0.3, 0.4), nullptr);
	TestNotNull(TEXT("a player's move records"), Profiles.Find(TEXT("Magic")));
	TestTrue(TEXT("and queues a write"), Profiles.HasPendingWrite());
	return true;
}

// A title drag moves the window only once the pointer travels the drag distance, and the plan's
// expected_units says so: a nudge short of it plans no move, and the window does not move.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerTitleDragTriggerTest,
	"Mattekar.UI.Pointer.TitleDragShortOfTheDragDistancePlansNoMove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerTitleDragTriggerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	const float Trigger = FSlateApplication::Get().GetDragTriggerDistance();
	const FVector2D From(400.0, 300.0);
	TestFalse(TEXT("short of the drag distance is not a move"),
		UAcHudPanel::HasTravelledLayoutDragDistance(From, From + FVector2D(Trigger - 0.1, 0.0)));
	TestTrue(TEXT("the drag distance is"), UAcHudPanel::HasTravelledLayoutDragDistance(From, From + FVector2D(0.0, Trigger)));

	FHudLayoutTestViewport Viewport;
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Magic);
	Magic->SetMagicOpen(true);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	// Twice, so the frame has settled where the second paint puts it.
	Window.Paint();
	Window.Paint();
	UWorld& World = *Viewport.World;
	FString Error;
	const FAcHudPanelLayoutFacts Before = Magic->MeasureLayoutFacts();
	if (!TestTrue(TEXT("the frame is laid out"), Before.bHasLiveRect))
	{
		return false;
	}
	const FVector2D TopLeft = Before.LiveRectLocal.Min;
	const FVector2D Nudged = ReadUiPointerTestPair(ExecuteUiPointerTestLine(World, TEXT("drag Magic title 2 1"), Error),
		TEXT("expected_units"));
	TestTrue(FString::Printf(TEXT("a nudge short of the drag distance plans no move (%s, at %s)"), *Nudged.ToString(),
		*TopLeft.ToString()), Nudged.Equals(TopLeft, 0.1));
	const FVector2D Dragged = ReadUiPointerTestPair(ExecuteUiPointerTestLine(World, TEXT("drag Magic title -60 40"), Error),
		TEXT("expected_units"));
	TestTrue(FString::Printf(TEXT("a drag past it plans the move (%s)"), *Dragged.ToString()),
		Dragged.Equals(TopLeft + FVector2D(-60.0, 40.0), 0.1));

	// The panel does what the plan says: the nudge sent through the injection path moves nothing.
	AcUiPointer::FRequest Request;
	Request.bDrag = true;
	Request.DeltaUnits = FVector2D(2.0, 1.0);
	AcUiPointer::FPlan Plan;
	if (!TestNull(TEXT("the nudge plans"), AcUiPointer::PlanRequest(*Magic, Request, Plan)))
	{
		return false;
	}
	const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
	TestTrue(TEXT("the title bar took the press and let go"), Delivery.bCapturedAfterPress && Delivery.bReleaseHandled &&
		Delivery.bCaptorReleased);
	Window.Paint();
	const FVector2D After = Magic->MeasureLayoutFacts().LiveRectLocal.Min;
	TestTrue(FString::Printf(TEXT("and the window stays where the plan said (%s)"), *After.ToString()),
		After.Equals(Plan.Expected, 0.5));
	return true;
}

// #2201: a control below a scroll box's fold (the Property tab's Abandon) is out of a click's reach until
// ac_ui scroll brings it into view, with no pointer event; to=start puts the box back at its top. A widget
// outside any scroll box, or one that does not exist, is refused with nothing changed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerScrollIntoViewTest,
	"Mattekar.UI.Pointer.ScrollBringsAControlBelowTheFoldIntoView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerScrollIntoViewTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted scroll checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcTitleModel* Titles = NewObject<UAcTitleModel>(GetTransientPackage());
	UAcHousingModel* Housing = NewObject<UAcHousingModel>(GetTransientPackage());
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	FAcCharacterSheetWidgetTestAccess::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	FillHouse(*Housing);
	// Enough guests that the Danger zone is well below the fold of the sheet's default size.
	TArray<FAcHousingGuestValue> Guests;
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Guests.Add(Guest(0x50000100 + Index, *FString::Printf(TEXT("Guest %d"), Index), false));
	}
	FAcUiModelTestAccess::SetHousingAccess(*Housing, false, true, false, Guests);
	Sheet->SelectTab(EAcCharacterSheetTab::Property);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	UWorld& World = *Viewport.World;

	const auto RunScroll = [this, &World, &Window](const TCHAR* Line) -> TSharedPtr<FJsonObject>
	{
		FJsonObject Params;
		AcUiCommand::FUiActionResult Result;
		FString Error;
		if (!AcUiCommand::ParseConsoleArgs(UiPointerConsoleTokens(Line), Params) ||
			!AcUiCommand::Execute(World, Params, Result, Error))
		{
			AddError(FString::Printf(TEXT("%s: %s"), Line, *Error));
			return nullptr;
		}
		// The settle frames: the box applies the offset on its next tick (in a paint here), and the
		// paint after places the widget, whose text above it may settle its height only once shown.
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Window.Paint();
		}
		if (Result.OnSettled)
		{
			Result.OnSettled(*Result.Json);
		}
		return Result.Json;
	};
	const auto ReadNumber = [](const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		double Value = -1.0;
		return Json.IsValid() && Json->TryGetNumberField(Field, Value) ? Value : -1.0;
	};
	const auto ReadBool = [](const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		bool bValue = false;
		return Json.IsValid() && Json->TryGetBoolField(Field, bValue) && bValue;
	};

	// Whether Abandon lies wholly inside the sheet's scroll box, as painted (its buttons are off here,
	// with no bridge, so no press is planned: the geometry is the check).
	const UWidget* Abandon = Sheet->WidgetTree->FindWidget(TEXT("CharacterAbandon"));
	const UWidget* ScrollBox = Sheet->WidgetTree->FindWidget(TEXT("CharacterSheetScroll"));
	if (!TestTrue(TEXT("the sheet has Abandon and its scroll box"), Abandon != nullptr && ScrollBox != nullptr))
	{
		return false;
	}
	const auto IsAbandonInView = [Abandon, ScrollBox]()
	{
		const FSlateRect Box = ScrollBox->GetCachedGeometry().GetLayoutBoundingRect().ExtendBy(FMargin(0.5f));
		return FSlateRect::IsRectangleContained(Box, Abandon->GetCachedGeometry().GetLayoutBoundingRect());
	};
	FString Error;
	TestFalse(TEXT("Abandon starts below the fold"), IsAbandonInView());

	const TSharedPtr<FJsonObject> Scrolled = RunScroll(TEXT("scroll CharacterSheet CharacterAbandon"));
	TestEqual(TEXT("scroll reports its op"), ReadUiPointerTestField(Scrolled, TEXT("result")), FString(TEXT("scrolled")));
	TestEqual(TEXT("from the top"), ReadNumber(Scrolled, TEXT("offset_before")), 0.0);
	TestTrue(TEXT("the box scrolled down"), ReadNumber(Scrolled, TEXT("offset_after")) > 0.0);
	TestTrue(TEXT("and says Abandon is in view"), ReadBool(Scrolled, TEXT("in_view")));
	TestTrue(FString::Printf(TEXT("as painted (Abandon %s, box %s, offset %.1f of %.1f)"),
		*Abandon->GetCachedGeometry().GetLayoutBoundingRect().ToString(),
		*ScrollBox->GetCachedGeometry().GetLayoutBoundingRect().ToString(),
		ReadNumber(Scrolled, TEXT("offset_after")), ReadNumber(Scrolled, TEXT("offset_end"))), IsAbandonInView());
	TestTrue(TEXT("within the box's end"),
		ReadNumber(Scrolled, TEXT("offset_after")) <= ReadNumber(Scrolled, TEXT("offset_end")));

	const TSharedPtr<FJsonObject> Start = RunScroll(TEXT("scroll CharacterSheet CharacterAbandon to=start"));
	TestTrue(TEXT("to=start begins from the scrolled box"), ReadNumber(Start, TEXT("offset_before")) > 0.0);
	TestEqual(TEXT("and puts it at its top"), ReadNumber(Start, TEXT("offset_after")), 0.0);
	TestFalse(TEXT("to=start does not report in_view"), Start.IsValid() && Start->HasField(TEXT("in_view")));

	TestEqual(TEXT("a widget outside any scroll box is refused"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("scroll CharacterSheet WindowClose"), Error), TEXT("reason")),
		FString(TEXT("not_in_scroll_box")));
	TestEqual(TEXT("a widget the panel does not have is refused"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("scroll CharacterSheet NoSuchWidget"), Error), TEXT("reason")),
		FString(TEXT("widget_missing")));
	TestNull(TEXT("to takes view or start only"),
		ExecuteUiPointerTestLine(World, TEXT("scroll CharacterSheet CharacterAbandon to=end"), Error).Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerCursorMoveCountsTest,
	"Mattekar.UI.Pointer.CursorMoveCounts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #3489: the user-input excuse rests on a program's cursor move not counting as input. If it ever
// did, the guard would go blind to the engine moving the cursor (FSceneViewport::OnMouseMove takes
// this same platform-cursor path). Moves the real cursor one pixel and back, unless the user has
// moved it since. Each move's window is microseconds wide, so the user's input lands in one only by
// chance; an input tick on every attempt means the move itself counts, which fails.
bool FAcUiPointerCursorMoveCountsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedPtr<ICursor> Cursor = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetPlatformCursor() : nullptr;
	if (!Cursor.IsValid())
	{
		AddWarning(TEXT("No platform cursor: skipped"));
		return true;
	}
	constexpr int32 Attempts = 5;
	for (int32 Attempt = 0; Attempt < Attempts; ++Attempt)
	{
		const AcUiPointer::FOsPointerState Before = AcUiPointer::ReadOsPointerState();
		if (!Before.bValid)
		{
			AddWarning(TEXT("OS pointer state unreadable (locked or secure desktop): skipped"));
			return true;
		}
		const FIntPoint Target(Before.Cursor.X + 1, Before.Cursor.Y);
		Cursor->SetPosition(Target.X, Target.Y);
		const AcUiPointer::FOsPointerState After = AcUiPointer::ReadOsPointerState();
		if (AcUiPointer::ReadOsPointerState().Cursor == Target)
		{
			Cursor->SetPosition(Before.Cursor.X, Before.Cursor.Y);
		}
		if (After.Cursor == Before.Cursor)
		{
			AddWarning(TEXT("The cursor did not move (clipped, or a remote session): skipped"));
			return true;
		}
		const AcUiPointer::FOsPointerDiff Diff = AcUiPointer::CompareOsPointerState(Before, After);
		if (!Diff.bUserInput)
		{
			TestTrue(TEXT("a program's cursor move is a cursor difference"), Diff.bCursor);
			return true;
		}
		FPlatformProcess::Sleep(0.01f);
	}
	AddError(TEXT("Every cursor move advanced the last-input tick: a program's move now counts as input"));
	return true;
}

#endif // !UE_BUILD_SHIPPING

#endif // WITH_DEV_AUTOMATION_TESTS
