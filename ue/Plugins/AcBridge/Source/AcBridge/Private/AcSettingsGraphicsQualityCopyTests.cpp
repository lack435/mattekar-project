#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGraphicsQualityCopy.h"
#include "AcHudLayoutTestViewport.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetTestAccess.h"
#include "AcTooltipWidget.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Graphics' ADVANCED QUALITY rows each say what their group changes under the label, and explain the tiers in a
// tooltip over the whole row (its words and its arrows); a choice row given no tooltip keeps none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsGraphicsQualityCopyTest,
	"Mattekar.UI.Settings.GraphicsQualityTooltips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsGraphicsQualityCopyTest::RunTest(const FString& Parameters)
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

	// A settings subsystem of the test's own, its preview held so nothing reaches this editor's settings.
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Settings->SetPreviewSuspended(true);
	Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		Widget->SetSettingsSubsystem(nullptr);
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Settings->SetPreviewSuspended(false);
	};
	Widget->ShowSettings(true, TEXT("Graphics"));

	for (const AcGraphicsQualityCopy::FRow& Row : AcGraphicsQualityCopy::Rows())
	{
		const FString Id = Row.Id.ToString();
		UWidget* RowWidget = Widget->WidgetTree->FindWidget(Row.Id);
		const UTextBlock* Caption = Cast<UTextBlock>(
			Widget->WidgetTree->FindWidget(*FString::Printf(TEXT("%sDescription"), *Id)));
		if (!TestNotNull(*FString::Printf(TEXT("%s has a row"), *Id), RowWidget) ||
			!TestNotNull(*FString::Printf(TEXT("%s has a caption"), *Id), Caption))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s's caption is its description"), *Id),
			Caption->GetText().EqualTo(Row.Description));
		const FString Tooltip = UAcTooltipWidget::GetText(RowWidget).ToString();
		TestTrue(*FString::Printf(TEXT("%s's row tooltip names it"), *Id),
			Tooltip.StartsWith(Row.Label.ToString() + TEXT(". ")));
		TestTrue(*FString::Printf(TEXT("%s's row tooltip explains the tiers"), *Id),
			Tooltip.EndsWith(Row.Tooltip.ToString()));
	}
	// #4714: nothing in Mattekar uses the Shading tiers, so it has no row, and a Shading level left behind by an
	// older Custom mix never keeps Overall Quality at Custom.
	TestNull(TEXT("Shading has no row"), Widget->WidgetTree->FindWidget(TEXT("ShadingQuality")));
	FMattekarEngineSettingsValues Mixed;
	Mixed.SetQualityLevel(3);
	Mixed.ShadingQuality = 1;
	TestEqual(TEXT("every shown group at Ultra reads Ultra"), Mixed.UniformQualityLevel(), 3);
	Mixed.LandscapeQuality = 2;
	TestEqual(TEXT("a shown group off the tier reads Custom"), Mixed.UniformQualityLevel(), -1);
	UWidget* DisplayMode = Widget->WidgetTree->FindWidget(TEXT("DisplayMode"));
	if (TestNotNull(TEXT("Display Mode has a row"), DisplayMode))
	{
		TestTrue(TEXT("a choice row given no tooltip keeps none"), UAcTooltipWidget::GetText(DisplayMode).IsEmpty());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
