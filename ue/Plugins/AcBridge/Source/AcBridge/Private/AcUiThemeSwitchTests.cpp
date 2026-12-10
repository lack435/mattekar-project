#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "MattekarPlayerSettings.h"

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

// #7636: themes are a work in progress behind ac.Ui.Themes. Its default is on for development builds and the test
// channel and off for beta and stable, and while it is off the shipped look shows whatever theme the player saved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeSwitchDefaultTest,
	"Mattekar.UI.Theme.Switch.DefaultByChannel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeSwitchDefaultTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestTrue(TEXT("on in a development build"), AcUiTheme::AreThemesOnByDefault(false, FString()));
	TestTrue(TEXT("on for the test channel"), AcUiTheme::AreThemesOnByDefault(true, TEXT("test")));
	TestFalse(TEXT("off for beta"), AcUiTheme::AreThemesOnByDefault(true, TEXT("beta")));
	TestFalse(TEXT("off for stable"), AcUiTheme::AreThemesOnByDefault(true, TEXT("stable")));
	TestFalse(TEXT("off for an install that names no channel"), AcUiTheme::AreThemesOnByDefault(true, FString()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeSwitchOffTest,
	"Mattekar.UI.Theme.Switch.OffShowsShippedLook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeSwitchOffTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Switch = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Themes"));
	if (!TestNotNull(TEXT("ac.Ui.Themes exists"), Switch))
	{
		return false;
	}
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const int32 SavedSwitch = Switch->GetInt();
	const EAcUiStyle SavedStyle = Settings->GetUiStyle();
	ON_SCOPE_EXIT
	{
		const AcUiPresentation::FSnapshot Previous = AcUiPresentation::Capture();
		Switch->Set(SavedSwitch, ECVF_SetByCode);
		Settings->SetUiStyle(SavedStyle);
		AcUiPresentation::RefreshIfChanged(Previous);
	};
	// In memory only, as the test hold does: the saved file is never written.
	Settings->SetUiStyle(EAcUiStyle::Classic);

	Switch->Set(0, ECVF_SetByCode);
	TestFalse(TEXT("off"), AcUiTheme::AreThemesEnabled());
	TestEqual(TEXT("off: the shipped look over a saved Classic"), AcUiTheme::GetStyle(), EAcUiStyle::Mattekar);
	TestEqual(TEXT("off keeps the player's choice"), Settings->GetUiStyle(), EAcUiStyle::Classic);

	Switch->Set(1, ECVF_SetByCode);
	TestTrue(TEXT("on"), AcUiTheme::AreThemesEnabled());
	TestEqual(TEXT("on: the saved choice comes back"), AcUiTheme::GetStyle(), EAcUiStyle::Classic);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
