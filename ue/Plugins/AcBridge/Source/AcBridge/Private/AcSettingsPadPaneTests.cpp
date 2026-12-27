#include "AcSettingsPadPane.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInputActionCatalog.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidget.h"
#include "AcShellGamepadTestLayer.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Engine/GameInstance.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// #9506: Settings by gamepad: the categories and, inside, one stop per option.

namespace AcSettingsPadPaneTests
{
	using Access = FAcSettingsWidgetTestAccess;
	using namespace AcShellGamepadTests;

	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey Up = EKeys::Gamepad_DPad_Up;
	const FKey Down = EKeys::Gamepad_DPad_Down;
	const FKey Left = EKeys::Gamepad_DPad_Left;
	const FKey Right = EKeys::Gamepad_DPad_Right;

	/** Settings on screen with the pad in hand. */
	struct FPlayed
	{
		FScopedPad Pad;
		FHudLayoutTestViewport Viewport;
		UAcSettingsWidget* Shell = nullptr;
		UMattekarSettingsSubsystem* Settings = nullptr;
		UAcSettingsModel* Model = nullptr;
		TUniquePtr<FAcUiSlateTestHost> Host;
		FTestLayer Layer;

		FPlayed(FAutomationTestBase& Test, bool bSwitch)
			: Pad(bSwitch)
		{
			Test.AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error,
				EAutomationExpectedMessageFlags::Contains, -1, false);
			Shell = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
			Access::Initialize(*Shell);
			Settings = NewObject<UMattekarSettingsSubsystem>(NewObject<UGameInstance>());
			Model = NewObject<UAcSettingsModel>(Settings);
			Model->SetCommitted(FMattekarLocalSettingsValues{});
			FAcInputBindingSet Defaults;
			Defaults.ResetToDefaults();
			Model->SetBindingsCommitted(Defaults);
			Access::SetSubsystemModel(*Settings, Model);
			Access::SetBindingsWritable(*Settings);
			Shell->SetSettingsSubsystem(Settings);
			Host = MakeUnique<FAcUiSlateTestHost>(Shell->TakeWidget(), FVector2D(1920.0, 1080.0));
			Layer.Device = bSwitch ? EAcInputDevice::Gamepad : EAcInputDevice::MouseKeyboard;
			Open(TEXT("Interface"));
		}

		~FPlayed()
		{
			static_cast<UWidget*>(Shell)->ReleaseSlateResources(true);
			Access::SetSubsystemModel(*Settings, nullptr);
			Shell->SetSettingsSubsystem(nullptr);
		}

		void Open(FName Category)
		{
			Shell->ShowSettings(false, Category);
			Frame();
		}

		void Frame()
		{
			Layer.Frame();
			Access::TickPad(*Shell);
			Host->Prepass();
			Host->Paint(FVector2D(1920.0, 1080.0));
		}

		void Press(const FKey& Key, bool bRepeat = false)
		{
			Layer.Press(Key, bRepeat);
			Frame();
		}

		FAcSettingsPadPane& Pane() const { return Access::PadPane(*Shell); }
		UWidget* Find(const TCHAR* Name) const { return Shell->WidgetTree->FindWidget(Name); }
		bool IsOn(const TCHAR* Name) const { return Find(Name) && Find(Name)->HasKeyboardFocus(); }

		/** Down the page to the control called Name. */
		bool GoTo(const TCHAR* Name)
		{
			Pane().EnterFirst();
			for (int32 Step = 0; Step < 400; ++Step)
			{
				if (Pane().GetControl() && Pane().GetControl()->GetName() == Name)
				{
					Frame();
					return true;
				}
				if (!Pane().Step(1))
				{
					break;
				}
			}
			return false;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsPadEveryOptionTest, "Mattekar.UI.Settings.Gamepad.EveryOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsPadEveryOptionTest::RunTest(const FString&)
{
	using namespace AcSettingsPadPaneTests;
	FPlayed Played(*this, true);
	for (const TCHAR* Category : {TEXT("Interface"), TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"), TEXT("Gamepad"),
		TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay")})
	{
		Played.Open(Category);
		// What a player can change, as the page lays it out.
		TSet<const UWidget*> Missed;
		UWidgetTree::ForWidgetAndChildren(Access::Rows(*Played.Shell), [&Missed](UWidget* Each)
		{
			if (Each->IsA<UAcUiCheckBox>() || Each->IsA<UAcUiSlider>() || Each->IsA<UAcUiStepper>() || Each->IsA<UAcUiDropdown>() ||
				Each->IsA<UAcUiTabStrip>() || Each->IsA<UAcUiTextField>())
			{
				for (const UWidget* Around = Each; Around; Around = Around->GetParent())
				{
					if (Around->GetVisibility() == ESlateVisibility::Collapsed)
					{
						return;
					}
				}
				Missed.Add(Each);
			}
		});
		const int32 Expected = Missed.Num();
		FAcSettingsPadPane& Pane = Played.Pane();
		if (!TestTrue(FString::Printf(TEXT("%s has options"), Category), Pane.EnterFirst()))
		{
			continue;
		}
		int32 Steps = 0;
		do
		{
			Missed.Remove(Pane.GetControl());
		}
		while (Pane.Step(1) && ++Steps < 400);
		TestTrue(FString::Printf(TEXT("%s ends"), Category), Steps < 400);
		for (const UWidget* Each : Missed)
		{
			AddError(FString::Printf(TEXT("%s: %s is never come to (%d options)"), Category, *Each->GetName(), Expected));
		}
		int32 Back = 0;
		while (Pane.Step(-1) && ++Back < 400) {}
		TestEqual(FString::Printf(TEXT("%s is as long upwards"), Category), Back, Steps);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsPadLevelsTest, "Mattekar.UI.Settings.Gamepad.CategoriesAndPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsPadLevelsTest::RunTest(const FString&)
{
	using namespace AcSettingsPadPaneTests;
	FPlayed Played(*this, true);
	const auto IsIn = [&Played]() { return Played.Pane().IsEntered(); };
	TestTrue(TEXT("it opens on its category"), Played.IsOn(TEXT("CategoryInterface")));

	Played.Press(Down);
	Played.Press(Down);
	TestFalse(TEXT("up and down stay among the categories"), IsIn());
	Played.Press(A);
	TestTrue(TEXT("A goes into the page"), IsIn());
	TestTrue(TEXT("B is back out"), [&]() { Played.Press(B); return !IsIn() && Access::IsShowingSettings(*Played.Shell); }());
	Played.Press(Right);
	TestTrue(TEXT("right goes in as well"), IsIn());
	const UWidget* const First = Played.Pane().GetControl();
	Played.Press(Down);
	TestTrue(TEXT("down is the next option"), IsIn() && Played.Pane().GetControl() != First);
	Played.Press(Up);
	TestTrue(TEXT("and up the one before"), IsIn() && Played.Pane().GetControl() == First);
	Played.Press(Left);
	TestTrue(TEXT("left never leaves the page"), IsIn());
	Played.Press(EKeys::Gamepad_RightShoulder);
	TestTrue(TEXT("RB stays inside, on the next page"), IsIn() && Played.Pane().GetControl() != First);
	Played.Press(B);
	Played.Press(EKeys::Gamepad_RightShoulder);
	TestFalse(TEXT("and among the categories out there"), IsIn());

	for (const TWeakObjectPtr<UWidget>& Each : Access::StepButtons(*Played.Shell))
	{
		if (Each.IsValid() && Each->GetVisibility() != ESlateVisibility::Hidden)
		{
			AddError(FString::Printf(TEXT("%s shows with a pad in hand"), *Each->GetName()));
			break;
		}
	}
	Played.Layer.Device = EAcInputDevice::MouseKeyboard;
	Played.Frame();
	TestTrue(TEXT("the mouse has its -/+ buttons back"), Access::StepButtons(*Played.Shell).ContainsByPredicate(
		[](const TWeakObjectPtr<UWidget>& Each) { return Each.IsValid() && Each->GetVisibility() == ESlateVisibility::Visible; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsPadValuesTest, "Mattekar.UI.Settings.Gamepad.ChangesValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsPadValuesTest::RunTest(const FString&)
{
	using namespace AcSettingsPadPaneTests;
	FPlayed Played(*this, true);

	UAcUiCheckBox* const Check = Cast<UAcUiCheckBox>(Played.Find(TEXT("FloatingCombatTextMissesCheck")));
	if (TestTrue(TEXT("a checkbox is come to"), Check && Played.GoTo(TEXT("FloatingCombatTextMissesCheck"))) && Check->GetIsEnabled())
	{
		const bool bWas = Check->IsChecked();
		Played.Press(A);
		TestNotEqual(TEXT("A turns it over"), Check->IsChecked(), bWas);
		Played.Press(Right);
		TestEqual(TEXT("right turns it back"), Check->IsChecked(), bWas);
		Played.Press(Right, true);
		TestEqual(TEXT("held on, it stays"), Check->IsChecked(), bWas);
	}
	const UAcUiSlider* const Slider = Cast<UAcUiSlider>(Played.Find(TEXT("UiScaleSlider")));
	if (TestTrue(TEXT("a slider is come to"), Slider && Played.GoTo(TEXT("UiScaleSlider"))))
	{
		const float Was = Slider->GetValue();
		Played.Press(Right);
		const float Step = Slider->GetValue() - Was;
		TestTrue(TEXT("right is a step more"), Step > 0.0f);
		Played.Press(Right, true);
		TestEqual(TEXT("held, another"), Slider->GetValue(), Was + 2.0f * Step, 0.0001f);
		Played.Press(Left);
		TestEqual(TEXT("left one less"), Slider->GetValue(), Was + Step, 0.0001f);
		TestTrue(TEXT("and the pad is still on it"), Played.Pane().GetControl() == Slider);
	}
	const UAcUiStepper* const Choice = Cast<UAcUiStepper>(Played.Find(TEXT("WorldTooltipAnchorChoice")));
	if (TestTrue(TEXT("a choice is come to"), Choice && Played.GoTo(TEXT("WorldTooltipAnchorChoice"))) &&
		Choice->GetIncreaseButton()->GetIsEnabled())
	{
		const auto Shown = [&Played]() { return static_cast<int32>(Played.Model->GetDraft().WorldTooltipAnchor); };
		const int32 Was = Shown();
		Played.Press(Right);
		TestNotEqual(TEXT("right is the next choice"), Shown(), Was);
		Played.Press(Left);
		TestEqual(TEXT("left the one before"), Shown(), Was);
	}
	Played.Open(TEXT("Controls"));
	Played.Pane().EnterFirst();
	while (Played.Pane().GetKind() != FAcSettingsPadPane::EKind::Binding && Played.Pane().Step(1)) {}
	Played.Frame();
	if (TestTrue(TEXT("a key binding is come to"), Played.Pane().GetKind() == FAcSettingsPadPane::EKind::Binding))
	{
		Played.Press(A);
		TestTrue(TEXT("A listens for the new key"), Played.Shell->IsCapturingBinding());
		const TArray<FAcGamepadHint> Hints = Access::PadShell(*Played.Shell).GetGamepadHints();
		TestTrue(TEXT("which no pad has, so the pad is told its way out"), Hints.Num() == 1 && Hints[0].Key == EKeys::Gamepad_FaceButton_Right);
		Played.Press(EKeys::Gamepad_FaceButton_Right);
		TestFalse(TEXT("and B takes it"), Played.Shell->IsCapturingBinding());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsPadRoundTest, "Mattekar.UI.Settings.Gamepad.MenuGoesRound",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsPadRoundTest::RunTest(const FString&)
{
	using namespace AcSettingsPadPaneTests;
	FPlayed Played(*this, true);
	Played.Shell->ShowSystemRoot();
	Played.Frame();
	TestTrue(TEXT("back from Settings, the menu is on Settings"), Played.IsOn(TEXT("SystemSettings")));
	Played.Press(Up);
	TestTrue(TEXT("under Resume"), Played.IsOn(TEXT("SystemResume")));
	Played.Press(Up, true);
	TestTrue(TEXT("up held stops there"), Played.IsOn(TEXT("SystemResume")));
	Played.Press(Up);
	const TSharedPtr<SWidget> Last = FSlateApplication::Get().GetKeyboardFocusedWidget();
	TestFalse(TEXT("pressed, it goes to the last"), Played.IsOn(TEXT("SystemResume")));
	Played.Press(Down, true);
	TestTrue(TEXT("down held stops at the last"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Last);
	Played.Press(Down);
	TestTrue(TEXT("pressed, it goes to the first"), Played.IsOn(TEXT("SystemResume")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsPadLeaveTest, "Mattekar.UI.Settings.Gamepad.AsksBeforeLeaving",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsPadLeaveTest::RunTest(const FString&)
{
	using namespace AcSettingsPadPaneTests;
	FPlayed Played(*this, true);
	const auto IsAsked = [&Played]() { return Played.Find(TEXT("LeaveSettingsQuestion"))->IsVisible(); };
	const auto Change = [this, &Played]()
	{
		Played.Open(TEXT("Interface"));
		TestTrue(TEXT("an option to change"), Played.GoTo(TEXT("FloatingCombatTextMissesCheck")));
		Played.Press(A);
		TestTrue(TEXT("there are changes"), Played.Model->IsDirty());
	};
	const UAcUiButton* const Mark = Cast<UAcUiButton>(Played.Find(TEXT("CategoryInterface")));
	TestTrue(TEXT("the page's category is marked"), Mark->GetRole() == EAcUiButtonRole::Primary);
	Played.Press(B);
	TestTrue(TEXT("nothing changed: B leaves"), !IsAsked() && !Access::IsShowingSettings(*Played.Shell));

	Change();
	Played.Press(B);
	TestTrue(TEXT("from the page to the categories nothing is asked"), !IsAsked() && Played.IsOn(TEXT("CategoryInterface")));
	TestFalse(TEXT("and the page takes no keyboard"), Played.Find(TEXT("SettingsPages"))->GetCachedWidget()->SupportsKeyboardFocus());
	Played.Press(B);
	TestTrue(TEXT("B out of Settings asks, on Apply"), IsAsked() && Played.IsOn(TEXT("LeaveSettingsApply")));
	Played.Press(B);
	TestTrue(TEXT("B stays, with the changes"), !IsAsked() && Access::IsShowingSettings(*Played.Shell) && Played.Model->IsDirty() &&
		Played.IsOn(TEXT("CategoryInterface")));
	Played.Press(B);
	TestTrue(TEXT("Escape on the question stays as well"), Played.Shell->HandleShellEscape() && !IsAsked() && Played.Model->IsDirty());
	TestTrue(TEXT("Start asks too"), Played.Shell->HandleShellEscape(true) && IsAsked());
	Played.Press(Right);
	TestTrue(TEXT("right is Discard"), Played.IsOn(TEXT("LeaveSettingsDiscard")));
	Played.Press(A);
	TestTrue(TEXT("which drops them and leaves"), !IsAsked() && !Access::IsShowingSettings(*Played.Shell) && !Played.Model->IsDirty());

	Change();
	Played.Shell->HandleShellEscape();
	TestTrue(TEXT("Escape drops them unasked, as always"), !IsAsked() && !Access::IsShowingSettings(*Played.Shell) &&
		!Played.Model->IsDirty());

	Played.Open(TEXT("Interface"));
	Played.Layer.Device = EAcInputDevice::MouseKeyboard;
	Played.Frame();
	TestTrue(TEXT("the mark is the pad's"), Mark->GetRole() == EAcUiButtonRole::Secondary);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsPadScrollTest, "Mattekar.UI.Settings.Gamepad.RightStickScrolls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsPadScrollTest::RunTest(const FString&)
{
	using namespace AcSettingsPadPaneTests;
	if (!FApp::CanEverRender())
	{
		return true;
	}
	FPlayed Played(*this, true);
	UScrollBox* const Scroll = Cast<UScrollBox>(Played.Find(TEXT("SettingsScroll")));
	const auto Push = [&Played](float Value, int32 Frames)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		for (int32 Each = 0; Each < Frames; ++Each)
		{
			Played.Layer.HandleAnalogInputEvent(Slate,
				FAnalogInputEvent(EKeys::Gamepad_RightY, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0, 0, Value));
			Played.Frame();
		}
	};
	if (!TestNotNull(TEXT("the page scrolls"), Scroll))
	{
		return false;
	}
	Push(-1.0f, 30);
	const float From = Scroll->GetScrollOffset();
	TestTrue(TEXT("from the categories the right stick scrolls the page"), From > 100.0f);
	Push(-0.1f, 5);
	TestEqual(TEXT("not at rest"), Scroll->GetScrollOffset(), From, 1.0f);
	Push(1.0f, 60);
	TestEqual(TEXT("and back to its top"), Scroll->GetScrollOffset(), 0.0f, 1.0f);

	Played.Press(A);
	const UWidget* const First = Played.Pane().GetControl();
	Push(-1.0f, 40);
	Push(0.0f, 1);
	const float Shown = Scroll->GetScrollOffset();
	TestTrue(TEXT("inside, the outline stays on its row"), Shown > 100.0f && Played.Pane().GetControl() == First);
	Played.Press(Down);
	TestTrue(TEXT("down goes on from what is in view"), Scroll->GetScrollOffset() > Shown * 0.5f && Played.Pane().GetControl() != First);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsPadOffTest, "Mattekar.UI.Settings.Gamepad.SwitchOff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsPadOffTest::RunTest(const FString&)
{
	using namespace AcSettingsPadPaneTests;
	FPlayed Played(*this, false);
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	for (const FKey& Key : {A, Right, Down, EKeys::Gamepad_RightShoulder})
	{
		Played.Press(Key);
	}
	TestFalse(TEXT("the page never takes the keyboard"), Played.Pane().IsEntered());
	TestTrue(TEXT("no category is marked"),
		Cast<UAcUiButton>(Played.Find(TEXT("CategoryInterface")))->GetRole() == EAcUiButtonRole::Secondary);
	TestTrue(TEXT("Settings is as it was"), Access::IsShowingSettings(*Played.Shell));
	UWidget* const Button = Access::StepButtons(*Played.Shell).IsEmpty() ? nullptr : Access::StepButtons(*Played.Shell)[0].Get();
	TestTrue(TEXT("the -/+ buttons show"), Button && Button->GetVisibility() == ESlateVisibility::Visible);

	UAcUiCheckBox* const Check = Cast<UAcUiCheckBox>(Played.Find(TEXT("FloatingCombatTextMissesCheck")));
	Check->SetIsChecked(!Check->IsChecked());
	Check->OnCheckStateChanged.Broadcast(Check->IsChecked());
	TestTrue(TEXT("a change waits"), Played.Model->IsDirty());
	Played.Press(B);
	TestTrue(TEXT("B drops it and leaves, as Escape does"), !Access::IsShowingSettings(*Played.Shell) && !Played.Model->IsDirty());
	return true;
}

#endif
