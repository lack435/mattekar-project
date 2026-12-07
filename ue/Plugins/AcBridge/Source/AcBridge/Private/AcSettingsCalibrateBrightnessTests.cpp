#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBrightnessCalibrationLayer.h"
#include "AcHudLayoutTestViewport.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetTestAccess.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Engine/GameInstance.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #2440: Settings > Graphics > Calibrate Brightness opens the first-run calibration over the Settings frame, in the
// world and at character select alike. It starts from the Brightness row's draft; Continue puts its value in the
// draft (unapplied, as a slider drag would), Cancel and Escape leave the draft alone and keep Settings open, and
// leaving the page closes it. The Settings frame comes back exactly as it was.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsCalibrateBrightnessTest,
	"Mattekar.UI.Settings.CalibrateBrightness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsCalibrateBrightnessTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the Settings shell is built"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Widget);

	// A settings subsystem of the test's own, its preview held so the draft never reaches this editor's settings.
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FMattekarLocalSettingsValues Committed;
	Committed.BrightnessEV = 0.0f;
	Model->SetCommitted(Committed);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Settings->SetPreviewSuspended(true);
	Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		Widget->SetSettingsSubsystem(nullptr);
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Settings->SetPreviewSuspended(false);
	};
	Settings->SetDraftBrightnessEV(0.25f);
	Widget->ShowSettings(true, TEXT("Graphics"));

	UButton* Button = Cast<UButton>(Widget->WidgetTree->FindWidget(TEXT("CalibrateBrightness")));
	UWidget* Frame = Widget->WidgetTree->FindWidget(TEXT("SettingsScale"));
	UAcBrightnessCalibrationLayer* Calibration = FAcSettingsWidgetTestAccess::BrightnessCalibration(*Widget);
	if (!TestNotNull(TEXT("Graphics has Calibrate Brightness"), Button) || !TestNotNull(TEXT("the frame"), Frame) ||
		!TestNotNull(TEXT("and the calibration layer"), Calibration))
	{
		return false;
	}
	const ESlateVisibility FrameVisibility = Frame->GetVisibility();
	TestTrue(TEXT("the button is on (no world or character select needed)"), Button->GetIsEnabled());

	Button->OnClicked.Broadcast();
	TestTrue(TEXT("a click opens the calibration"), Calibration->IsOpen());
	TestEqual(TEXT("in place of the frame"), Frame->GetVisibility(), ESlateVisibility::Collapsed);
	TestTrue(TEXT("from the Brightness row's draft"), FMath::IsNearlyEqual(Calibration->GetValue(), 0.25f));
	TestNotNull(TEXT("its buttons are named for Settings"), Widget->WidgetTree->FindWidget(TEXT("SettingsCalibrationCancel")));
	TestTrue(TEXT("Right reaches it through the shell"), FAcSettingsWidgetTestAccess::PreviewKey(*Widget, EKeys::Right));
	TestTrue(TEXT("and steps it"), FMath::IsNearlyEqual(Calibration->GetValue(), 0.30f));
	Calibration->SetValue(0.6f);
	Calibration->Answer(true);
	TestFalse(TEXT("Continue closes it"), Calibration->IsOpen());
	TestTrue(TEXT("and puts its value in the draft"), FMath::IsNearlyEqual(Model->GetDraft().BrightnessEV, 0.6f));
	TestTrue(TEXT("unapplied"), Model->IsDirty() && FMath::IsNearlyEqual(Model->GetCommitted().BrightnessEV, 0.0f));
	TestEqual(TEXT("the frame is back as it was"), Frame->GetVisibility(), FrameVisibility);

	Button->OnClicked.Broadcast();
	Calibration->SetValue(-0.5f);
	TestTrue(TEXT("Escape is handled"), FAcSettingsWidgetTestAccess::PreviewKey(*Widget, EKeys::Escape));
	TestFalse(TEXT("Escape closes it"), Calibration->IsOpen());
	TestTrue(TEXT("as Cancel: the draft is unchanged"), FMath::IsNearlyEqual(Model->GetDraft().BrightnessEV, 0.6f));
	TestTrue(TEXT("and Settings stays open on its page"), Widget->IsShowingSettings());

	Button->OnClicked.Broadcast();
	Widget->ShowSystemRoot();
	TestFalse(TEXT("leaving the page closes it"), Calibration->IsOpen());
	TestTrue(TEXT("still without touching the draft"), FMath::IsNearlyEqual(Model->GetDraft().BrightnessEV, 0.6f));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
