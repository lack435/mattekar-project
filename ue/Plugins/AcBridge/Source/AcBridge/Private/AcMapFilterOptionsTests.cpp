#include "MattekarMapSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMapWindowTestHelpers.h"
#include "Kit/AcUiCheckBox.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"

// Player feedback: the Map's location filters start with Settlements off and every other filter on, and a player's
// choices are remembered across sessions ([Mattekar.Map] Filter.<key> in the player's UI settings, here a test's
// file). A filter the save does not name (one added after the player saved) takes its default.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapFilterOptionsTest,
	"Mattekar.UI.Map.FilterOptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapFilterOptionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	FConfigFile File;
	Open.Map->SetOptionsConfigForTesting(&File);
	if (!Open.Reopen(*this))
	{
		return false;
	}
	const auto Filter = [&Open](const TCHAR* Name) { return Open.Find<UAcUiCheckBox>(Name); };
	UAcUiCheckBox* Settlements = Filter(TEXT("MapPoiSettlements"));
	UAcUiCheckBox* Cities = Filter(TEXT("MapPoiCities"));
	UAcUiCheckBox* Mine = Filter(TEXT("MapPersonalMarkers"));
	if (!TestTrue(TEXT("the filter bar is built"), Settlements && Cities && Mine))
	{
		return false;
	}

	// First run: nothing saved.
	TestFalse(TEXT("first run: Settlements is off"), Open.Map->IsPoiCategoryVisible(TEXT("settlement")));
	TestFalse(TEXT("and its check shows it off"), Settlements->IsChecked());
	TestTrue(TEXT("Cities is on"), Open.Map->IsPoiCategoryVisible(TEXT("city")) && Cities->IsChecked());
	TestTrue(TEXT("Dungeons is on"), Open.Map->IsPoiCategoryVisible(TEXT("dungeon")));
	TestTrue(TEXT("Game and custom locations are on"),
		Open.Map->AreCanonicalPoisVisible() && Open.Map->AreUserPoisVisible());
	TestTrue(TEXT("My markers is on"), Open.Map->ArePersonalMarkersVisible() && Mine->IsChecked());

	// The player turns Settlements on and My markers off through the filter bar.
	const auto Toggle = [](UAcUiCheckBox& Check, bool bChecked)
	{
		Check.SetIsChecked(bChecked);
		Check.OnPayloadCheckChanged().Broadcast(Check, bChecked, Check.GetPayload());
	};
	Toggle(*Settlements, true);
	Toggle(*Mine, false);
	TestTrue(TEXT("the check shows settlements"), Open.Map->IsPoiCategoryVisible(TEXT("settlement")));
	TestFalse(TEXT("the check hides my markers"), Open.Map->ArePersonalMarkersVisible());
	const auto Saved = [](const FConfigFile& From, const TCHAR* Key, bool& bOutValue)
	{
		return From.GetBool(TEXT("Mattekar.Map"), *(FString(TEXT("Filter.")) + Key), bOutValue);
	};
	bool bValue = false;
	TestTrue(TEXT("Filter.settlement=True is saved"), Saved(File, TEXT("settlement"), bValue) && bValue);
	TestTrue(TEXT("Filter.personal=False is saved"), Saved(File, TEXT("personal"), bValue) && !bValue);
	TestTrue(TEXT("every filter is saved explicitly (Filter.city=True)"), Saved(File, TEXT("city"), bValue) && bValue);

	// The next session reads the choices back, and the window shows them.
	UMattekarMapSubsystem* Fresh = NewObject<UMattekarMapSubsystem>(NewObject<UGameInstance>(GEngine));
	Fresh->SetOptionsConfigForTesting(&File);
	TestTrue(TEXT("a fresh Map shows settlements"), Fresh->IsPoiCategoryVisible(TEXT("settlement")));
	TestFalse(TEXT("and hides my markers"), Fresh->ArePersonalMarkersVisible());
	TestTrue(TEXT("and keeps cities"), Fresh->IsPoiCategoryVisible(TEXT("city")));
	Open.Map->SetOptionsConfigForTesting(&File);
	if (Open.Reopen(*this))
	{
		TestTrue(TEXT("a reopened window checks Settlements"), Filter(TEXT("MapPoiSettlements"))->IsChecked());
		TestFalse(TEXT("and unchecks My markers"), Filter(TEXT("MapPersonalMarkers"))->IsChecked());
	}

	// A save from before a filter existed: the filters it names keep their value, the rest take their defaults.
	FConfigFile Older;
	Older.SetString(TEXT("Mattekar.Map"), TEXT("Version"), TEXT("1"));
	Older.SetBool(TEXT("Mattekar.Map"), TEXT("Filter.city"), false);
	Fresh->SetOptionsConfigForTesting(&Older);
	TestFalse(TEXT("an older save's filter keeps its value"), Fresh->IsPoiCategoryVisible(TEXT("city")));
	TestTrue(TEXT("a filter it does not name takes its default (on)"), Fresh->IsPoiCategoryVisible(TEXT("dungeon")));
	TestTrue(TEXT("as do game locations"), Fresh->AreCanonicalPoisVisible());
	TestFalse(TEXT("and Settlements its default (off)"), Fresh->IsPoiCategoryVisible(TEXT("settlement")));

	// Tooling acting (ac_ui) changes a filter for the session but never writes it.
	{
		FAcUiToolingLayoutScope Tooling;
		Open.Map->SetPoiCategoryVisible(TEXT("settlement"), false);
	}
	TestFalse(TEXT("under tooling the filter still changes"), Open.Map->IsPoiCategoryVisible(TEXT("settlement")));
	TestTrue(TEXT("but the saved value stays on"), Saved(File, TEXT("settlement"), bValue) && bValue);
	return true;
}

#endif
