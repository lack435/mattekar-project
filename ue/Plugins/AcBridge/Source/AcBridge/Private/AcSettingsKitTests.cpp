#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiFocusPolicy.h"
#include "AcUiKitConformance.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/Slider.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/SBoxPanel.h"

#include "AcGamepadTestSwitch.h"
#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// #2397 S1: the System Menu and Settings on the ADR 0046 kit. Every button is a kit button built for the shell
// (shell-focusable, on the Settings surface), and the menu's root holds the keyboard on Resume with the shell
// focus edge showing.

namespace AcSettingsKitTests
{
	static const TCHAR* const Categories[] = {TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"),
		TEXT("Gamepad"), TEXT("Interface"), TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay")};

	static UAcSettingsWidget* MakeShell(FAutomationTestBase& Test, FHudLayoutTestViewport& Viewport)
	{
		Test.AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error,
			EAutomationExpectedMessageFlags::Contains, -1, false);
		UAcSettingsWidget* Shell = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
		if (Test.TestNotNull(TEXT("the System Menu is built"), Shell))
		{
			FAcSettingsWidgetTestAccess::Initialize(*Shell);
		}
		return Shell;
	}
}

// The System Menu's conformance (#2397), on the menu's root, every Settings page and Credits: no findings at all (no
// generated names on what acts, nothing on the engine's grey or an engine class, every glyph labelled), and every
// button, check box, slider and choice stepper a kit control built for the shell at the Settings density (a check
// box at the Large size).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsKitConformanceTest,
	"Mattekar.UI.Kit.Conformance.SystemMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsKitConformanceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsKitTests;
	const FScopedGamepadSwitch GamepadPage(true);
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Shell = MakeShell(*this, Viewport);
	if (Shell == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Shell->RemoveFromParent(); };
	int32 KitControls = 0;
	const auto Report = [this, Shell, &KitControls](const TCHAR* Page)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::CheckTree(*Shell->WidgetTree, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: %s: %s"), Page, *Finding.Widget, *Finding.Rule.ToString()));
		}
		Shell->WidgetTree->ForEachWidget([this, Page, &KitControls](UWidget* Widget)
		{
			if (const UCheckBox* CheckBox = Cast<UCheckBox>(Widget))
			{
				const UAcUiCheckBox* Kit = Cast<UAcUiCheckBox>(CheckBox);
				++KitControls;
				// Large (#2466): a Settings row's box stands beside the stepper arrows of the rows around it.
				TestTrue(FString::Printf(TEXT("%s: %s is a Large kit check box built for the shell"), Page,
					*Widget->GetName()), Kit != nullptr && Kit->IsShellFocusable() &&
					Kit->GetBoxSize() == EAcUiCheckBoxSize::Large);
				return;
			}
			if (const USlider* Slider = Cast<USlider>(Widget))
			{
				const UAcUiSlider* Kit = Cast<UAcUiSlider>(Slider);
				++KitControls;
				// The brightness calibration's slider never takes the keyboard (its screen steps it).
				const bool bCalibration = Widget->GetName().StartsWith(TEXT("SettingsCalibration"));
				TestTrue(FString::Printf(TEXT("%s: %s is a kit slider, shell-focusable on a row"), Page,
					*Widget->GetName()), Kit != nullptr && Kit->IsShellFocusable() != bCalibration);
				return;
			}
			if (const UAcUiStepper* Stepper = Cast<UAcUiStepper>(Widget))
			{
				++KitControls;
				TestTrue(FString::Printf(TEXT("%s: %s is a shell-focusable choice stepper"), Page, *Widget->GetName()),
					Stepper->IsShellFocusable() && Stepper->GetMode() == EAcUiStepperMode::Choice);
				return;
			}
			const UButton* Button = Cast<UButton>(Widget);
			// The latency line's hover area is no control, nor are the theme picker's preview rows (#7636: a
			// HitTestInvisible mock of the Character and Magic windows).
			const bool bThemePreviewRow = Button != nullptr && !Cast<UAcUiButton>(Button)
				&& Button->GetName().StartsWith(TEXT("SettingsTheme"));
			if (Button == nullptr || Button->GetFName() == FName(TEXT("SystemLatencyHitArea")) || bThemePreviewRow)
			{
				return;
			}
			const UAcUiButton* Kit = Cast<UAcUiButton>(Button);
			if (!TestTrue(FString::Printf(TEXT("%s: %s is a kit button"), Page, *Button->GetName()), Kit != nullptr))
			{
				return;
			}
			++KitControls;
			// The brightness calibration (#2440) and the theme picker (#7636) over the frame are the pre-world's own
			// layers, at its Shell size.
			const bool bCalibration = Button->GetName().StartsWith(TEXT("SettingsCalibration"))
				|| Button->GetName().StartsWith(TEXT("SettingsTheme"));
			TestTrue(FString::Printf(TEXT("%s: %s is built for the shell at the Settings density"), Page,
				*Button->GetName()), Kit->IsShellFocusable() &&
				(bCalibration || Kit->GetShellSurface() == AcTextStyle::EAcTextSurface::Settings));
		});
	};
	Shell->ShowSystemRoot();
	Report(TEXT("root"));
	for (const TCHAR* Category : Categories)
	{
		Shell->ShowSettings(true, Category);
		Report(Category);
	}
	Shell->ShowCredits();
	Report(TEXT("Credits"));
	TestTrue(FString::Printf(TEXT("the pages' kit controls were all checked (%d)"), KitControls), KitControls > 120);
	return true;
}

// ADR 0046 section 6, :399-401: on the System Menu's root Resume holds the keyboard and draws the shell focus edge
// (2 px color.text); Tab moves the keyboard and the edge to the next button, and the button it left clears its edge.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRootFocusTest,
	"Mattekar.UI.Settings.RootFocusShowsShellEdge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsRootFocusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsKitTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Shell = MakeShell(*this, Viewport);
	if (Shell == nullptr)
	{
		return false;
	}
	FAcUiSlateTestHost Host(Shell->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Shell)->ReleaseSlateResources(true); };
	// From a Settings page back to the root, as Escape and Back go.
	Shell->ShowSettings(false, TEXT("Interface"));
	Host.Prepass();
	Shell->ShowSystemRoot();
	Host.Prepass();
	const UAcUiButton* Resume = Cast<UAcUiButton>(Shell->WidgetTree->FindWidget(TEXT("SystemResume")));
	const UAcUiButton* Settings = Cast<UAcUiButton>(Shell->WidgetTree->FindWidget(TEXT("SystemSettings")));
	if (!TestNotNull(TEXT("Resume is a kit button"), Resume) || !TestNotNull(TEXT("Settings too"), Settings))
	{
		return false;
	}
	TestTrue(TEXT("Resume holds the keyboard"), Resume->HasKeyboardFocus());
	TestTrue(TEXT("and shows the shell focus edge"), Resume->IsShowingShellFocus());
	TestFalse(TEXT("Settings shows none"), Settings->IsShowingShellFocus());
	FAcUiSlateTestHost::PressKey(EKeys::Tab);
	Host.Prepass();
	TestTrue(TEXT("Tab moves the keyboard to Settings"), Settings->HasKeyboardFocus());
	TestTrue(TEXT("which shows the edge"), Settings->IsShowingShellFocus());
	TestFalse(TEXT("and Resume clears its edge"), Resume->IsShowingShellFocus());
	return true;
}

// #9692: past the menu's last control the arrow keys went on to whatever was that way, such as the chat entry.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsArrowKeysTest,
	"Mattekar.UI.Settings.ArrowKeysStayInside",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsArrowKeysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsKitTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Shell = MakeShell(*this, Viewport);
	if (!Shell)
	{
		return false;
	}
	const FVector2D Size(1920.0, 1080.0);
	const TSharedRef<SEditableText> Below = SNew(SEditableText);
	const TSharedRef<SWidget> Menu = Shell->TakeWidget();
	FAcUiSlateTestHost Host(SNew(SVerticalBox) + SVerticalBox::Slot().FillHeight(1.0f)[Menu] + SVerticalBox::Slot().AutoHeight()[Below], Size);
	ON_SCOPE_EXIT { static_cast<UWidget*>(Shell)->ReleaseSlateResources(true); };
	FSlateApplication& Slate = FSlateApplication::Get();
	const auto Walk = [&](const TCHAR* Where)
	{
		TSet<const SWidget*> Seen;
		// Enough to reach the last control of the longest page.
		for (int32 Step = 0; Step < 200; ++Step)
		{
			// The arrows go by where things are in the window's own grid, which a paint fills.
			Host.Prepass();
			FSlateWindowElementList Elements(Host.Window);
			Host.Window->PaintWindow(0.0, 0.0f, Elements, FWidgetStyle(), true);
			Seen.Add(Slate.GetKeyboardFocusedWidget().Get());
			FAcUiSlateTestHost::PressKey(EKeys::Down);
			if (Seen.Contains(Slate.GetKeyboardFocusedWidget().Get()))
			{
				break;
			}
		}
		TestTrue(FString::Printf(TEXT("%s: Down walks the controls"), Where), Seen.Num() > 2);
		TestTrue(FString::Printf(TEXT("%s: and stays on the last"), Where), AcUiFocusPolicy::IsInsideShellWidget(Slate.GetKeyboardFocusedWidget()));
	};
	Shell->ShowSystemRoot();
	Walk(TEXT("the System Menu"));
	Shell->ShowSettings(false, TEXT("Interface"));
	Walk(TEXT("Settings"));
	return true;
}

// ADR 0046 section 6, :399-401 (#2397 S2): a Settings row's check box, slider and choice arrows take the keyboard and,
// while they hold it, draw the shell focus edge (2 px color.text, no gold, no scale); the one they left clears it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRowFocusTest,
	"Mattekar.UI.Settings.RowsShowShellFocusEdge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsRowFocusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsKitTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Shell = MakeShell(*this, Viewport);
	if (Shell == nullptr)
	{
		return false;
	}
	FAcUiSlateTestHost Host(Shell->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Shell)->ReleaseSlateResources(true); };
	Shell->ShowSettings(false, TEXT("Interface"));
	Host.Prepass();
	UAcUiCheckBox* Check = Cast<UAcUiCheckBox>(Shell->WidgetTree->FindWidget(TEXT("FloatingCombatTextMissesCheck")));
	UAcUiSlider* Slider = Cast<UAcUiSlider>(Shell->WidgetTree->FindWidget(TEXT("UiScaleSlider")));
	UAcUiStepper* Choice = Cast<UAcUiStepper>(Shell->WidgetTree->FindWidget(TEXT("WorldTooltipAnchorChoice")));
	UAcUiButton* Arrow = Choice != nullptr ? Choice->GetIncreaseButton() : nullptr;
	if (!TestNotNull(TEXT("a kit check box row"), Check) || !TestNotNull(TEXT("a kit slider row"), Slider) ||
		!TestNotNull(TEXT("a kit choice row's arrow"), Arrow))
	{
		return false;
	}
	TestFalse(TEXT("at rest the check box shows no edge"), Check->IsShowingShellFocus());
	Check->SetKeyboardFocus();
	Host.Prepass();
	TestTrue(TEXT("the check box takes the keyboard"), Check->HasKeyboardFocus());
	TestTrue(TEXT("and shows the shell focus edge"), Check->IsShowingShellFocus());
	TestTrue(TEXT("no scale cue"), Check->GetRenderTransform().Scale.Equals(FVector2D(1.0, 1.0)));
	Slider->SetKeyboardFocus();
	Host.Prepass();
	TestTrue(TEXT("the slider takes the keyboard and shows the edge"), Slider->IsShowingShellFocus());
	TestFalse(TEXT("the check box clears its edge"), Check->IsShowingShellFocus());
	TestTrue(TEXT("no scale cue on the slider"), Slider->GetRenderTransform().Scale.Equals(FVector2D(1.0, 1.0)));
	Arrow->SetKeyboardFocus();
	Host.Prepass();
	TestTrue(TEXT("a choice arrow takes the keyboard and shows the edge"), Arrow->IsShowingShellFocus());
	TestFalse(TEXT("the slider clears its edge"), Slider->IsShowingShellFocus());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
