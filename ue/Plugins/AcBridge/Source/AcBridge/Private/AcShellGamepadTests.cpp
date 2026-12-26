#include "AcShellGamepad.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"
#include "AcInventoryHelpers.h"
#include "AcLobbyScreen.h"
#include "AcPreWorldScreen.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcOnScreenKeyboard.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/SAcUiPlateButton.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCanvas.h"

// #9506, #3782: the gamepad before the world, pressed through the pad layer and then Slate's own routing, as the
// game's input is. The screens are hosted in a virtual window, so their controls take Slate's focus as a player's would.

namespace AcShellGamepadTests
{
	class FScopedPad final
	{
	public:
		explicit FScopedPad(bool bOn)
			: Variable(*IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Gamepad")))
			, Previous(Variable.GetInt())
		{
			Variable.SetWithCurrentPriority(bOn ? 1 : 0);
			// Whatever session an earlier test left behind.
			AcGamepad::SetSessionBackend(true);
		}
		~FScopedPad()
		{
			AcGamepad::SetSessionBackend({});
			Variable.SetWithCurrentPriority(Previous);
		}

	private:
		IConsoleVariable& Variable;
		int32 Previous = 0;
	};

	/** Slate asks a widget for its mark in private. */
	class FFocusMark : public SWidget
	{
	public:
		static bool Has(const SWidget& Widget) { return (Widget.*(&FFocusMark::GetFocusBrush))() != nullptr; }
	};

	/** The layer with a device of the test's own, and no game viewport to ask for the keyboard. */
	class FTestLayer final : public FAcShellGamepad
	{
	public:
		FTestLayer() : FAcShellGamepad(nullptr) {}

		EAcInputDevice Device = EAcInputDevice::Gamepad;

		/** A key as Slate delivers it: the layer first, then the focused control. Whether the layer kept it. */
		bool Press(const FKey& Key)
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			const FKeyEvent Event(Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0);
			if (HandleKeyDownEvent(Slate, Event))
			{
				HandleKeyUpEvent(Slate, Event);
				return true;
			}
			FAcUiSlateTestHost::PressKey(Key);
			return false;
		}
		void Frame() { Tick(1.0f / 60.0f, FSlateApplication::Get(), FSlateApplication::Get().GetPlatformCursor().ToSharedRef()); }

	private:
		EAcInputDevice GetDevice() const override { return Device; }
		float GetStickDeadZone() const override { return 0.2f; }
		bool MayTakeFocus() const override { return true; }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShellPadStickTest, "Mattekar.Input.Gamepad.StickMovesAsDPad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShellPadStickTest::RunTest(const FString&)
{
	FAcStickDirection Stick;
	bool bRepeat = false;
	TestFalse(TEXT("a slight push does nothing"), Stick.Update(FVector2D(0.2, 0.0), 0.016f, bRepeat).IsValid());
	TestEqual(TEXT("a firm one is a press"), Stick.Update(FVector2D(0.9, 0.1), 0.016f, bRepeat), EKeys::Gamepad_DPad_Right);
	TestFalse(TEXT("the first of them"), bRepeat);
	TestFalse(TEXT("held a moment, no more"), Stick.Update(FVector2D(0.9, 0.1), 0.1f, bRepeat).IsValid());
	TestEqual(TEXT("held on, it repeats"), Stick.Update(FVector2D(0.9, 0.1), 0.6f, bRepeat), EKeys::Gamepad_DPad_Right);
	TestTrue(TEXT("and says so"), bRepeat);
	bRepeat = false;
	Stick.Update(FVector2D::ZeroVector, 0.016f, bRepeat);
	TestEqual(TEXT("up is up"), Stick.Update(FVector2D(0.1, 0.9), 0.016f, bRepeat), EKeys::Gamepad_DPad_Up);
	TestFalse(TEXT("let go in between, a press again"), bRepeat);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShellPadWordsTest, "Mattekar.Input.Gamepad.HintsNameTheDevice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShellPadWordsTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	const FScopedPad Pad(true);
	UObject* Listener = NewObject<UAcUiButton>();
	int32 Changes = 0;
	AcShellGamepad::FollowDevice(*Listener, [&Changes]() { ++Changes; });
	ON_SCOPE_EXIT { AcShellGamepad::FollowDevice(*Listener, []() {}); };
	const auto Words = []()
	{
		return AcShellGamepad::ForDevice(FText::FromString(TEXT("Click")), FText::FromString(TEXT("Press A"))).ToString();
	};
	FTestLayer Layer;
	Layer.Device = EAcInputDevice::MouseKeyboard;
	Layer.Frame();
	Changes = 0;
	TestEqual(TEXT("the mouse"), Words(), FString(TEXT("Click")));
	Layer.Device = EAcInputDevice::Gamepad;
	Layer.Frame();
	Layer.Frame();
	TestTrue(TEXT("the pad, told once"), Words() == TEXT("Press A") && Changes == 1);
	TestTrue(TEXT("a loot slot's hint is the pad's"), AcInventoryHelpers::LootSlotActionHint().ToString().StartsWith(TEXT("Press A")));
	IConsoleVariable& Switch = *IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Gamepad"));
	Switch.SetWithCurrentPriority(0);
	TestEqual(TEXT("switched off, the mouse's at once"), Words(), FString(TEXT("Click")));
	TestTrue(TEXT("a loot slot's too"), AcInventoryHelpers::LootSlotActionHint().ToString().StartsWith(TEXT("Double-click")));
	Layer.Frame();
	TestEqual(TEXT("and told so"), Changes, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOnScreenKeyboardTest, "Mattekar.UI.Kit.OnScreenKeyboard.Typing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOnScreenKeyboardTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	FSlateApplication& Slate = FSlateApplication::Get();
	ON_SCOPE_EXIT { AcOnScreenKeyboard::Close(); };
	const TSharedRef<SEditableText> Name = SNew(SEditableText);
	const TSharedRef<SEditableText> Port = SNew(SEditableText)
		.OnIsTypedCharValid_Lambda([](TCHAR Typed) { return FChar::IsDigit(Typed); });
	const TSharedRef<SEditableText> Secret = SNew(SEditableText).IsPassword(true);
	FString Sent;
	const TSharedRef<SEditableText> Line = SNew(SEditableText).Text(FText::FromString(TEXT("Hello")))
		.OnTextCommitted_Lambda([&Sent](const FText& Text, ETextCommit::Type Commit)
		{
			if (Commit == ETextCommit::OnEnter)
			{
				Sent = Text.ToString();
			}
		});
	FAcUiSlateTestHost Host(SNew(SVerticalBox) + SVerticalBox::Slot()[Name] + SVerticalBox::Slot()[Port] +
		SVerticalBox::Slot()[Secret] + SVerticalBox::Slot()[Line]);
	const auto Press = [&Slate](std::initializer_list<FKey> Keys)
	{
		for (const FKey& Key : Keys)
		{
			AcOnScreenKeyboard::HandlePadKey(Slate, FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0));
		}
	};
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;

	int32 Finished = 0;
	AcOnScreenKeyboard::FOptions Options;
	Options.bCapitalizeNames = true;
	Options.OnDone = [&Finished]() { ++Finished; };
	Slate.SetKeyboardFocus(Name);
	AcOnScreenKeyboard::Open(Name, nullptr, Options);
	TestEqual(TEXT("a name starts on a capital"), AcOnScreenKeyboard::GetHighlighted(), FString(TEXT("G")));
	Press({A});
	TestEqual(TEXT("and goes on in small letters"), AcOnScreenKeyboard::GetHighlighted(), FString(TEXT("g")));
	Press({EKeys::Gamepad_DPad_Right, A, EKeys::Gamepad_FaceButton_Top});
	TestEqual(TEXT("a letter to the right, and Y's space"), Name->GetText().ToString(), FString(TEXT("Gh ")));
	Press({A});
	TestEqual(TEXT("the next word is a capital too"), Name->GetText().ToString(), FString(TEXT("Gh H")));
	Press({EKeys::Gamepad_FaceButton_Left, EKeys::Gamepad_FaceButton_Left});
	TestEqual(TEXT("X deletes"), Name->GetText().ToString(), FString(TEXT("Gh")));
	Press({EKeys::Gamepad_LeftShoulder, A});
	TestEqual(TEXT("LB moves the caret back"), Name->GetText().ToString(), FString(TEXT("Ghh")));
	Press({EKeys::Gamepad_RightShoulder, EKeys::Gamepad_RightTrigger, EKeys::Gamepad_DPad_Up, A, EKeys::Gamepad_RightTrigger});
	TestEqual(TEXT("RB forward, and RT's symbols"), Name->GetText().ToString(), FString(TEXT("Ghh^")));
	Press({EKeys::Gamepad_LeftTrigger, EKeys::Gamepad_LeftTrigger, A, A});
	TestEqual(TEXT("LT twice locks the capitals"), Name->GetText().ToString(), FString(TEXT("Ghh^YY")));
	Press({EKeys::Gamepad_Special_Right});
	TestFalse(TEXT("Start shuts it"), AcOnScreenKeyboard::IsOpen());
	TestEqual(TEXT("as done"), Finished, 1);
	TestTrue(TEXT("the field keeps the focus"), Slate.GetKeyboardFocusedWidget() == Name);

	AcOnScreenKeyboard::Open(Name, nullptr, Options);
	Press({EKeys::Gamepad_FaceButton_Right});
	TestTrue(TEXT("B shuts it without"), !AcOnScreenKeyboard::IsOpen() && Finished == 1);

	int32 Past = 0;
	AcOnScreenKeyboard::FOptions Chat;
	Chat.OnPastTop = [&Past]() { ++Past; return true; };
	AcOnScreenKeyboard::Open(Name, nullptr, Chat);
	Press({EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Up});
	TestEqual(TEXT("up from the top row is its caller's"), Past, 1);
	TestEqual(TEXT("and stays there"), AcOnScreenKeyboard::GetHighlighted(), FString(TEXT("5")));
	Press({EKeys::Gamepad_RightThumbstick});
	AcOnScreenKeyboard::Scroll(1.0f, 0.1f);
	TestTrue(TEXT("the right stick is nobody's until its caller asks"), AcOnScreenKeyboard::IsOpen());
	Press({EKeys::Gamepad_Special_Left});
	TestFalse(TEXT("View shuts it too"), AcOnScreenKeyboard::IsOpen());

	int32 Chosen = 0;
	float Scrolled = 0.0f;
	Chat.OnOption = [&Chosen]() { ++Chosen; };
	Chat.OnScroll = [&Scrolled](float Views) { Scrolled += Views; };
	AcOnScreenKeyboard::Open(Name, nullptr, Chat);
	Press({EKeys::Gamepad_RightThumbstick});
	TestTrue(TEXT("the right stick's press is its caller's option"), Chosen == 1 && AcOnScreenKeyboard::IsOpen());
	AcOnScreenKeyboard::Scroll(0.0f, 0.1f);
	TestEqual(TEXT("the stick at rest scrolls nothing"), Scrolled, 0.0f);
	AcOnScreenKeyboard::Scroll(1.0f, 0.1f);
	TestTrue(TEXT("pushed up it scrolls up"), Scrolled < 0.0f);

	Slate.SetKeyboardFocus(Port);
	AcOnScreenKeyboard::Tick(Slate);
	TestFalse(TEXT("it shuts when its field loses the focus"), AcOnScreenKeyboard::IsOpen());
	AcOnScreenKeyboard::Open(Port, nullptr);
	Press({A, EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Up, A});
	TestEqual(TEXT("a field's own rule refuses a letter"), Port->GetText().ToString(), FString(TEXT("5")));

	Slate.SetKeyboardFocus(Secret);
	AcOnScreenKeyboard::Open(Secret, nullptr);
	Press({A, A});
	TestEqual(TEXT("a password field takes it"), Secret->GetText().ToString(), FString(TEXT("gg")));

	AcOnScreenKeyboard::Close();
	Slate.SetKeyboardFocus(Line);
	AcOnScreenKeyboard::PressEnter(*Line);
	TestEqual(TEXT("Enter reaches the field's owner"), Sent, FString(TEXT("Hello")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOnScreenKeyboardPlaceTest, "Mattekar.UI.Kit.OnScreenKeyboard.Place",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOnScreenKeyboardPlaceTest::RunTest(const FString&)
{
	const FVector2D View(1920.0, 1080.0);
	const FVector2D Panel(900.0, 340.0);
	const float Low = AcOnScreenKeyboard::FindBottomGap(View, Panel, FSlateRect(1500.0f, 640.0f, 1880.0f, 680.0f));
	TestTrue(TEXT("low while the field is beside it"), Low < 60.0f);
	TestEqual(TEXT("low while the field is over it"),
		AcOnScreenKeyboard::FindBottomGap(View, Panel, FSlateRect(1100.0f, 200.0f, 1700.0f, 240.0f)), Low);
	const FSlateRect Name(760.0f, 1000.0f, 1160.0f, 1040.0f);
	const float Above = AcOnScreenKeyboard::FindBottomGap(View, Panel, Name);
	TestTrue(TEXT("over a field it would cover, and close to it"),
		View.Y - Above <= Name.Top && View.Y - Above > Name.Top - 30.0f);

	const FSlateRect Chat(16.0f, 814.0f, 600.0f, 1064.0f);
	const TOptional<float> Beside = AcOnScreenKeyboard::FindLeftBeside(View, Panel, Chat);
	TestTrue(TEXT("beside a window to be kept in sight"), Beside && *Beside >= Chat.Right && *Beside + Panel.X <= View.X);
	const TOptional<float> Other = AcOnScreenKeyboard::FindLeftBeside(View, Panel, FSlateRect(1300.0f, 814.0f, 1900.0f, 1064.0f));
	TestTrue(TEXT("on its other side when it stands at the right"), Other && *Other >= 0.0f && *Other + Panel.X <= 1300.0f);
	TestFalse(TEXT("nowhere when it is as wide as the view"),
		AcOnScreenKeyboard::FindLeftBeside(View, Panel, FSlateRect(200.0f, 814.0f, 1700.0f, 1064.0f)).IsSet());
	TestFalse(TEXT("and in the middle when nothing is covered"),
		AcOnScreenKeyboard::FindLeftBeside(View, Panel, FSlateRect(16.0f, 100.0f, 600.0f, 350.0f)).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShellPadBesideTest, "Mattekar.Input.Gamepad.StepsStraightOnFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShellPadBesideTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	const FVector2D Size(640.0, 360.0);
	const TSharedRef<SCanvas> Root = SNew(SCanvas);
	const auto Add = [&Root](double X, double Y, double Width) -> TSharedRef<SWidget>
	{
		const TSharedRef<SButton> Button = SNew(SButton);
		Root->AddSlot().Position(FVector2D(X, Y)).Size(FVector2D(Width, 20.0))[Button];
		return Button;
	};
	const TSharedRef<SWidget> Row = Add(0.0, 0.0, 100.0);
	const TSharedRef<SWidget> Far = Add(0.0, 200.0, 60.0);
	const TSharedRef<SWidget> Field = Add(150.0, 30.0, 100.0);
	const TSharedRef<SWidget> Off = Add(0.0, 100.0, 60.0);
	Off->SetEnabled(false);
	FAcUiSlateTestHost Host(Root, Size);
	Host.Paint(Size);
	const auto Step = [&Root](const TSharedRef<SWidget>& From, int32 X, int32 Y)
	{
		return AcShellGamepad::FindBeside(*Root, From, FIntPoint(X, Y));
	};
	TestTrue(TEXT("down goes straight on, past what is nearer to the side and what is off"), Step(Row, 0, 1) == Far);
	TestTrue(TEXT("right goes to what is there, a little lower"), Step(Row, 1, 0) == Field);
	TestTrue(TEXT("left comes back"), Step(Field, -1, 0) == Row);
	TestFalse(TEXT("nothing lies above"), Step(Row, 0, -1).IsValid());

	// In a scrolled list, a row below its edge and to the side comes before the button straight under the list.
	const TSharedRef<SButton> Top = SNew(SButton);
	const TSharedRef<SButton> Hidden = SNew(SButton);
	const TSharedRef<SButton> Under = SNew(SButton);
	TSharedPtr<SScrollBox> List;
	const TSharedRef<SWidget> Page = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).HeightOverride(60.0f)
			[
				SAssignNew(List, SScrollBox)
				+ SScrollBox::Slot().HAlign(HAlign_Left)[SNew(SBox).WidthOverride(100.0f).HeightOverride(50.0f)[Top]]
				+ SScrollBox::Slot().HAlign(HAlign_Right)[SNew(SBox).WidthOverride(100.0f).HeightOverride(50.0f)[Hidden]]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[SNew(SBox).WidthOverride(100.0f).HeightOverride(20.0f)[Under]];
	FAcUiSlateTestHost PageHost(Page, Size);
	PageHost.Paint(Size);
	TestTrue(TEXT("down stays in the list"), AcShellGamepad::FindBeside(*Page, Top, FIntPoint(0, 1)) == Hidden);
	List->SetScrollOffset(40.0f);
	PageHost.Paint(Size);
	TestTrue(TEXT("and leaves it at its end"), AcShellGamepad::FindBeside(*Page, Hidden, FIntPoint(0, 1)) == Under);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShellPadKitTest, "Mattekar.UI.Kit.GamepadFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShellPadKitTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	UAcUiButton* Button = NewObject<UAcUiButton>();
	Button->SetPadFocusable(true);
	UAcUiListRow* Row = NewObject<UAcUiListRow>();
	Row->SetPadFocusable(true);
	UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>();
	Dropdown->SetShellFocusable(true);
	Dropdown->SetOptions({{TEXT("One"), FText::FromString(TEXT("One"))}, {TEXT("Two"), FText::FromString(TEXT("Two"))},
		{TEXT("Three"), FText::FromString(TEXT("Three"))}});
	TArray<FName> Chosen;
	Dropdown->OnDropdownKeyChanged().AddLambda([&Chosen](UAcUiDropdown&, FName Key) { Chosen.Add(Key); });
	UAcUiConfirmation* Confirmation = NewObject<UAcUiConfirmation>();
	Confirmation->SetPadFocusable(true);
	FAcUiSlateTestHost Host(SNew(SVerticalBox) + SVerticalBox::Slot()[Button->TakeWidget()] + SVerticalBox::Slot()[Row->TakeWidget()]
		+ SVerticalBox::Slot()[Dropdown->TakeWidget()] + SVerticalBox::Slot()[Confirmation->TakeWidget()]);
	const auto Ask = [Confirmation]()
	{
		Confirmation->Ask(FText::FromString(TEXT("Remove it?")), FText::FromString(TEXT("Remove")), EAcUiButtonRole::Destructive,
			FAcUiPayload(), EAcUiClaim::None);
	};

	for (const bool bOn : {false, true})
	{
		const FScopedPad Pad(bOn);
		FTestLayer Layer;
		Layer.Frame();
		for (UWidget* Control : TArray<UWidget*>{Button, Row, Dropdown})
		{
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
			Control->SetKeyboardFocus();
			TestEqual(FString::Printf(TEXT("%s takes the focus, ac.Gamepad %d"), *Control->GetClass()->GetName(), bOn),
				Control->HasKeyboardFocus(), bOn);
		}
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
		Ask();
		TestEqual(FString::Printf(TEXT("a question is asked on its way out, ac.Gamepad %d"), bOn),
			Confirmation->GetCancelButton()->HasKeyboardFocus(), bOn);
		Confirmation->Dismiss();
	}

	const FScopedPad Pad(true);
	Dropdown->SetKeyboardFocus();
	FAcUiSlateTestHost::PressKey(EKeys::Gamepad_DPad_Right);
	FAcUiSlateTestHost::PressKey(EKeys::Gamepad_DPad_Right);
	FAcUiSlateTestHost::PressKey(EKeys::Gamepad_DPad_Right);
	TestEqual(TEXT("right chooses the next option, to the last"), Dropdown->GetSelectedKey(), FName(TEXT("Three")));
	FAcUiSlateTestHost::PressKey(EKeys::Gamepad_DPad_Left);
	TestEqual(TEXT("left the one before"), Dropdown->GetSelectedKey(), FName(TEXT("Two")));
	TestEqual(TEXT("each told once, as a choice from the list is"), Chosen,
		TArray<FName>({TEXT("Two"), TEXT("Three"), TEXT("Two")}));
	return true;
}

// #9634: a control that draws the kit's focus edge leaves Slate's own mark out; one that draws none keeps it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcKitOneFocusMarkTest, "Mattekar.UI.Kit.OneFocusMark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcKitOneFocusMarkTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	const auto HasSlateMark = [](UWidget& Control) { return FFocusMark::Has(*Control.TakeWidget()); };
	UAcUiButton* ShellButton = NewObject<UAcUiButton>();
	ShellButton->SetShellFocusable(true);
	UAcUiCheckBox* CheckBox = NewObject<UAcUiCheckBox>();
	CheckBox->SetShellFocusable(true);
	UAcUiSlider* Slider = NewObject<UAcUiSlider>();
	Slider->SetShellFocusable(true);
	UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>();
	Dropdown->SetShellFocusable(true);
	UAcUiTabStrip* Strip = NewObject<UAcUiTabStrip>();
	Strip->SetShellFocusable(true);
	Strip->SetLabels({FText::FromString(TEXT("One")), FText::FromString(TEXT("Two"))});
	Strip->TakeWidget();
	UAcUiButton* PadButton = NewObject<UAcUiButton>();
	PadButton->SetPadFocusable(true);
	UAcUiListRow* Row = NewObject<UAcUiListRow>();
	Row->SetPadFocusable(true);
	for (const bool bOn : {false, true})
	{
		const FScopedPad Pad(bOn);
		FTestLayer Layer;
		Layer.Frame();
		for (UWidget* Control : TArray<UWidget*>{ShellButton, CheckBox, Slider, Dropdown, Strip->GetTabButton(1)})
		{
			TestFalse(FString::Printf(TEXT("%s shows only the kit's edge, ac.Gamepad %d"), *Control->GetClass()->GetName(), bOn),
				HasSlateMark(*Control));
		}
		// These two draw the edge for a pad alone.
		for (UWidget* Control : TArray<UWidget*>{PadButton, Row})
		{
			TestEqual(FString::Printf(TEXT("%s keeps Slate's mark unless the pad leads, ac.Gamepad %d"),
				*Control->GetClass()->GetName(), bOn), HasSlateMark(*Control), !bOn);
		}
	}
	FAcUiButtonSkin Skin;
	Skin.Kind = FAcUiButtonSkin::EKind::Plate;
	StaticCastSharedRef<SAcUiPlateButton>(ShellButton->TakeWidget())->SetSkin(Skin);
	TestTrue(TEXT("a skin's button has no edge, and keeps Slate's mark"), HasSlateMark(*ShellButton));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShellPadPreWorldTest, "Mattekar.UI.PreWorld.Gamepad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShellPadPreWorldTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	using namespace AcPreWorldScreenTests;
	const FScopedPad Pad(true);
	ExpectNoPlayerFocus(*this);
	FSlateApplication& Slate = FSlateApplication::Get();
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	FTestLayer Layer;
	const auto Focused = [Screen]() { return Screen->GetFocusedControlName(); };
	const auto Frame = [&Layer, Screen]()
	{
		Layer.Frame();
		FAcPreWorldScreenTestAccess::Tick(*Screen);
	};

	// The mouse took a control; the pad's first press only shows where it is, and the next one moves.
	Layer.Device = EAcInputDevice::MouseKeyboard;
	Frame();
	Slate.SetKeyboardFocus(Find<UWidget>(*Screen, TEXT("PreWorldRosterRow0"))->GetCachedWidget(), EFocusCause::Mouse);
	Layer.NoteFocusChanging(EFocusCause::Mouse);
	const FString Row = Focused();
	TestTrue(TEXT("the first press after the mouse"), Layer.Press(EKeys::Gamepad_DPad_Down));
	TestEqual(TEXT("moves nothing"), Focused(), Row);
	Layer.NoteFocusChanging(EFocusCause::Navigation);
	Layer.Device = EAcInputDevice::Gamepad;
	Frame();
	Layer.Press(EKeys::Gamepad_DPad_Down);
	TestNotEqual(TEXT("the next one does"), Focused(), Row);

	// Nothing holds the keyboard: it goes back where it was.
	const FString Before = Focused();
	Frame();
	Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
	Frame();
	TestEqual(TEXT("a lost focus comes back"), Focused(), Before);

	// Deleting: the name on the on-screen keyboard, Start to Delete, B to leave.
	Click(*Screen, TEXT("PreWorldDelete"));
	Host.Prepass();
	Layer.Press(EKeys::Gamepad_FaceButton_Bottom);
	TestTrue(TEXT("A on the name opens the on-screen keyboard"), AcOnScreenKeyboard::IsOpen());
	FAcUiSlateTestHost::Type(TEXT("Aldric"));
	Layer.Press(EKeys::Gamepad_Special_Right);
	TestEqual(TEXT("Start, the whole name typed: Delete"), Focused(), FString(TEXT("PreWorldConfirmDelete")));
	Layer.Press(EKeys::Gamepad_FaceButton_Right);
	TestFalse(TEXT("B keeps the character"), Find<UWidget>(*Screen, TEXT("PreWorldDeleteConfirmation"))->IsVisible());

	// The steps, and a value under the pad.
	OpenCreation(Model);
	Host.Prepass();
	Frame();
	Layer.Press(EKeys::Gamepad_LeftShoulder);
	TestEqual(TEXT("LB stays at the first step"), Screen->GetCreationPage(), 0);
	Layer.Press(EKeys::Gamepad_RightShoulder);
	TestEqual(TEXT("RB goes on"), Screen->GetCreationPage(), 1);
	Layer.Press(EKeys::Gamepad_FaceButton_Right);
	TestEqual(TEXT("B goes back one step"), Screen->GetCreationPage(), 0);
	Find<UWidget>(*Screen, TEXT("CreationHeritage/Increase"))->SetKeyboardFocus();
	int32 Changes = 0;
	Find<UAcUiStepper>(*Screen, TEXT("CreationHeritage"))->OnStepperStepRequested().AddLambda(
		[&Changes](UAcUiStepper&, int32 Way) { Changes += Way; });
	Layer.Press(EKeys::Gamepad_DPad_Right);
	TestEqual(TEXT("right on a stepper steps it"), Changes, 1);
	TestEqual(TEXT("and stays on it"), Focused(), FString(TEXT("CreationHeritage/Increase")));
	return true;
}

// With the switch off the layer takes nothing and moves nothing, and the screens answer a pad as they always have.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShellPadOffTest, "Mattekar.UI.PreWorld.GamepadSwitchOff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShellPadOffTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	using namespace AcPreWorldScreenTests;
	const FScopedPad Pad(false);
	ExpectNoPlayerFocus(*this);
	FSlateApplication& Slate = FSlateApplication::Get();
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	FTestLayer Layer;

	Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
	Layer.Frame();
	TestFalse(TEXT("nothing takes the keyboard back"), Slate.GetKeyboardFocusedWidget().IsValid());
	TestFalse(TEXT("the pad never leads"), AcShellGamepad::IsLeading());
	const FKey Keys[] = {EKeys::Gamepad_FaceButton_Bottom, EKeys::Gamepad_FaceButton_Right, EKeys::Gamepad_DPad_Down,
		EKeys::Gamepad_LeftShoulder, EKeys::Gamepad_LeftStick_Down, EKeys::Gamepad_Special_Right, EKeys::Down};
	for (const FKey& Key : Keys)
	{
		TestFalse(Key.ToString() + TEXT(" is left alone"), Layer.HandleKeyDownEvent(Slate,
			FKeyEvent(Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0)));
	}
	TestFalse(TEXT("and so is the stick"), Layer.HandleAnalogInputEvent(Slate, FAnalogInputEvent(EKeys::Gamepad_LeftY,
		FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0, -1.0f)));

	Click(*Screen, TEXT("PreWorldDelete"));
	Host.Prepass();
	Layer.Press(EKeys::Gamepad_FaceButton_Bottom);
	TestFalse(TEXT("A on a field opens no keyboard"), AcOnScreenKeyboard::IsOpen());
	Click(*Screen, TEXT("PreWorldCancelDelete"));

	OpenCreation(Model);
	Host.Prepass();
	Layer.Press(EKeys::Gamepad_LeftShoulder);
	TestEqual(TEXT("LB goes round to the last step, as before"), Screen->GetCreationPage(), 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShellPadLobbyTest, "Mattekar.UI.Lobby.Gamepad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShellPadLobbyTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	const FScopedPad Pad(true);
	FHudLayoutTestViewport Viewport;
	UAcLobbyScreen* Screen = CreateWidget<UAcLobbyScreen>(Viewport.World, UAcLobbyScreen::StaticClass());
	if (!TestNotNull(TEXT("the lobby"), Screen))
	{
		return false;
	}
	Screen->NativeOnInitialized();
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	FTestLayer Layer;
	Layer.Frame();
	{
		// A second play session in the same editor, its keyboard elsewhere.
		FTestLayer Other;
		Other.Device = EAcInputDevice::MouseKeyboard;
		Other.Frame();
		TestTrue(TEXT("the session played keeps the pad"), AcShellGamepad::IsLeading());
		TestFalse(TEXT("and the other takes no key"), Other.HandleKeyDownEvent(FSlateApplication::Get(),
			FKeyEvent(EKeys::Gamepad_RightShoulder, FModifierKeysState(), 0, false, 0, 0)));
	}
	TestTrue(TEXT("nor does its end take the pad away"), AcShellGamepad::IsLeading());
	TestTrue(TEXT("the focus is somewhere from the start"),
		AcShellGamepad::IsUnder(FSlateApplication::Get().GetKeyboardFocusedWidget(), *Screen->TakeWidget()));
	Layer.Press(EKeys::Gamepad_RightShoulder);
	TestEqual(TEXT("RB: the next page"), Screen->GetPage(), EAcLobbyPage::Browse);
	Layer.Press(EKeys::Gamepad_LeftShoulder);
	Layer.Press(EKeys::Gamepad_LeftShoulder);
	TestEqual(TEXT("LB goes round to the last"), Screen->GetPage(), EAcLobbyPage::Accounts);
	Layer.Press(EKeys::Gamepad_FaceButton_Right);
	TestEqual(TEXT("B: the first page"), Screen->GetPage(), EAcLobbyPage::Play);
	Screen->FocusControl(Screen->Tabs->GetTabButton(0));
	Layer.Press(EKeys::Gamepad_DPad_Right);
	Layer.Press(EKeys::Gamepad_DPad_Right);
	TestEqual(TEXT("right along the tabs goes on turning pages"), Screen->GetPage(), EAcLobbyPage::Servers);
	Layer.Press(EKeys::Gamepad_DPad_Left);
	TestEqual(TEXT("left turns back"), Screen->GetPage(), EAcLobbyPage::Browse);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
