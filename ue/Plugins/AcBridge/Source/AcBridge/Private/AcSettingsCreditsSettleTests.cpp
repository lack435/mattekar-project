#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPointerTestWindow.h"
#include "AcUiZBands.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"
#include "AcUiSettleTestHelpers.h"

// #2475 S3: the Credits page lays out on its first paint. Its rows are built on the first open and wrap in a column
// of known width, and its list keeps its scroll bar's room, so nothing moves when the page shows, again or not.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleCreditsTest,
	"Mattekar.UI.Settle.Credits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleCreditsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Shell = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the System Menu is built"), Shell))
	{
		return false;
	}
	ON_SCOPE_EXIT { Shell->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Shell);
	Shell->ShowSystemRoot();
	Shell->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Shell->AddToViewport(AcUiZBands::SystemMenu);
	AcUiPointerTests::FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("the System Menu"), []() {}});
	Steps.Add({TEXT("Credits, built on its first open"), [Shell]() { Shell->ShowCredits(); }});
	Steps.Add({TEXT("back to the System Menu"), [Shell]() { Shell->ShowSystemRoot(); }});
	Steps.Add({TEXT("Credits again"), [Shell]() { Shell->ShowCredits(); }});
	AcUiSettleTests::CheckSteps(*this, *Shell, [&Window]() { Window.Paint(); }, Steps);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
