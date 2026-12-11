#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "MattekarPlayerSettings.h"

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

// Themes are available to every player; the saved choice applies without a feature switch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemePlayerChoiceTest,
	"Mattekar.UI.Theme.PlayerChoice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemePlayerChoiceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	if (!TestNotNull(TEXT("the developer capture override exists"), Forced))
	{
		return false;
	}
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const int32 SavedForced = Forced->GetInt();
	const EAcUiStyle SavedStyle = Settings->GetUiStyle();
	const TOptional<EAcUiStyle> SavedOverride = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		const AcUiPresentation::FSnapshot Previous = AcUiPresentation::Capture();
		Settings->SetUiStyle(SavedStyle);
		AcUiPresentation::SetUiStyleOverride(SavedOverride);
		Forced->Set(SavedForced, ECVF_SetByConsole);
		AcUiPresentation::RefreshIfChanged(Previous);
	};
	Forced->Set(-1, ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(TOptional<EAcUiStyle>());
	// In memory only: the saved settings file is never written.
	Settings->SetUiStyle(EAcUiStyle::Classic);
	TestEqual(TEXT("the player's Classic choice is available"), AcUiTheme::GetStyle(), EAcUiStyle::Classic);
	Settings->SetUiStyle(EAcUiStyle::Mattekar);
	TestEqual(TEXT("the player's Mattekar choice is available"), AcUiTheme::GetStyle(), EAcUiStyle::Mattekar);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
