#include "AcCharacterSheet.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterSheetInternal.h"
#include "AcCharacterSheetTestAccess.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/VerticalBox.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #2418: each tab is a page built the first time it shows and kept. Showing a tab again builds nothing, a search
// hides the rows it leaves out instead of rebuilding them, and a value that changes while the sheet is open (or
// while another tab shows) reaches the same row.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetPagesKeptTest,
	"Mattekar.UI.CharacterSheet.PagesKeptAcrossTabs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetPagesKeptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	using Access = FAcCharacterSheetWidgetTestAccess;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted page checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	UAcCharacterModel& Model = *Domain->GetModel();
	FillCharacter(Model);
	Sheet->SetCharacterSheetOpen(true);
	const auto Paint = [&Viewport]()
	{
		for (int32 Frame = 0; Frame < 2; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	const auto ClickTab = [Sheet](EAcCharacterSheetTab Tab)
	{
		Sheet->GetWindowFrame()->GetTabStrip()->SelectTab(AcCharacterSheetPrivate::TabStripIndex(Tab));
	};
	const auto FindRow = [Sheet](const TCHAR* Name)
	{
		return Cast<UAcUiListRow>(Sheet->WidgetTree->FindWidget(FName(Name)));
	};
	Paint();
	ClickTab(EAcCharacterSheetTab::Skills);
	Paint();
	UAcUiListRow* ArcaneLore = FindRow(TEXT("CharacterSkillRow14"));
	UAcUiListRow* MeleeDefense = FindRow(TEXT("CharacterSkillRow6"));
	if (!TestTrue(TEXT("the Skills page is built, a row per skill named for it"),
		ArcaneLore != nullptr && MeleeDefense != nullptr))
	{
		return false;
	}
	const TSharedPtr<SWidget> ArcaneLoreSlate = ArcaneLore->GetCachedWidget();
	const TSharedPtr<SWidget> MeleeDefenseSlate = MeleeDefense->GetCachedWidget();
	TestTrue(TEXT("its rows are painted"), ArcaneLoreSlate.IsValid() && MeleeDefenseSlate.IsValid());
	const auto ExpectKept = [&](const TCHAR* Step)
	{
		TestTrue(FString::Printf(TEXT("%s: the same rows, with the Slate they were painted with"), Step),
			FindRow(TEXT("CharacterSkillRow14")) == ArcaneLore && ArcaneLore->GetCachedWidget() == ArcaneLoreSlate &&
			FindRow(TEXT("CharacterSkillRow6")) == MeleeDefense &&
			MeleeDefense->GetCachedWidget() == MeleeDefenseSlate);
	};

	// Every other tab, then Skills again: the page shows as it was left, refreshed by nothing.
	const uint64 Refreshes = Sheet->GetContentRebuildCount();
	for (const EAcCharacterSheetTab Tab : {EAcCharacterSheetTab::Attributes,
		EAcCharacterSheetTab::Augmentations, EAcCharacterSheetTab::Titles, EAcCharacterSheetTab::Property,
		EAcCharacterSheetTab::Information, EAcCharacterSheetTab::Cantrips, EAcCharacterSheetTab::Luminance})
	{
		ClickTab(Tab);
		Paint();
	}
	const uint64 OthersBuilt = Sheet->GetContentRebuildCount();
	ClickTab(EAcCharacterSheetTab::Attributes);
	ClickTab(EAcCharacterSheetTab::Skills);
	Paint();
	TestEqual(TEXT("a tab shown again is not refreshed"), Sheet->GetContentRebuildCount(), OthersBuilt);
	TestTrue(TEXT("each tab not yet shown was built once (Attributes was, on open)"), OthersBuilt == Refreshes + 6);
	ExpectKept(TEXT("Skills shown again"));
	TestTrue(TEXT("only the shown page is visible"), Access::Content(*Sheet)->IsVisible() &&
		ArcaneLoreSlate->GetVisibility().IsVisible());

	// A search hides what it leaves out, in place, and clearing it shows the same rows again.
	Sheet->SetSkillSearchText(TEXT("arcane"));
	Paint();
	ExpectKept(TEXT("a search"));
	TestTrue(TEXT("the search shows the match"), ArcaneLore->IsVisible());
	TestFalse(TEXT("and hides the rest"), MeleeDefense->IsVisible());
	TestEqual(TEXT("one row shows"), Sheet->GetVisibleRowCount(), 1);
	Sheet->SetSkillSearchText(FString());
	Paint();
	ExpectKept(TEXT("the search cleared"));
	TestTrue(TEXT("every row shows again"), MeleeDefense->IsVisible() && ArcaneLore->IsVisible());

	// The state block is one widget for every page: a page it left shows it again when it shows again.
	Sheet->SetSkillSearchText(TEXT("zzz"));
	const UAcUiStateBlock* State = Access::State(*Sheet);
	TestTrue(TEXT("a search with no match says so on Skills"),
		State != nullptr && State->GetParent() == Access::Content(*Sheet));
	ClickTab(EAcCharacterSheetTab::Titles);
	TestTrue(TEXT("Titles (not loaded) takes the state block"),
		State != nullptr && State->GetParent() == Access::Content(*Sheet));
	ClickTab(EAcCharacterSheetTab::Skills);
	TestTrue(TEXT("and Skills shows it again"), State != nullptr && State->GetParent() == Access::Content(*Sheet) &&
		State->IsVisible());
	Sheet->SetSkillSearchText(FString());
	Paint();
	ExpectKept(TEXT("the no-match search cleared"));

	// A value that changes while the page shows reaches its row; one that changes while another tab shows, the
	// row when the page shows again.
	FillCharacter(Model, 165);
	Paint();
	ExpectKept(TEXT("a value changed while shown"));
	// A skill row is its icon, name and value (cells 0, 1 and 2).
	TestEqual(TEXT("the row shows the new value"), ArcaneLore->GetCellText(2).ToString(), FString(TEXT("165")));
	ClickTab(EAcCharacterSheetTab::Attributes);
	FillCharacter(Model, 170);
	Paint();
	ClickTab(EAcCharacterSheetTab::Skills);
	Paint();
	ExpectKept(TEXT("a value changed on another tab"));
	TestEqual(TEXT("the row shows the value it changed to"), ArcaneLore->GetCellText(2).ToString(),
		FString(TEXT("170")));
	TestEqual(TEXT("in the buffed tone (150 base, buffed +20)"), ArcaneLore->GetCellTone(2), EAcUiTone::Positive);
	return true;
}

// #7636: in every theme a stat or skill row is retail's icon, name and value (its Remastered icon, else retail's from
// the player's DATs), and a theme change keeps them there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetThemeIconsTest,
	"Mattekar.UI.CharacterSheet.ThemeIconColumn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetThemeIconsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted page checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	const TOptional<EAcUiStyle> PriorOverride = AcUiPresentation::GetUiStyleOverride();
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(PriorOverride);
		Sheet->RemoveFromParent();
	};
	FillCharacter(*Domain->GetModel(), 165);
	Sheet->SetCharacterSheetOpen(true);
	Sheet->GetWindowFrame()->GetTabStrip()->SelectTab(AcCharacterSheetPrivate::TabStripIndex(EAcCharacterSheetTab::Skills));
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	UAcUiListRow* ArcaneLore = Cast<UAcUiListRow>(Sheet->WidgetTree->FindWidget(TEXT("CharacterSkillRow14")));
	if (!TestNotNull(TEXT("the Skills page has its row"), ArcaneLore))
	{
		return false;
	}
	const FString Name = ArcaneLore->GetCellText(1).ToString();
	TestFalse(TEXT("the name follows the icon"), Name.IsEmpty());

	for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic, EAcUiStyle::Mattekar})
	{
		AcUiPresentation::SetUiStyleOverride(Style);
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		const TCHAR* StyleName = Style == EAcUiStyle::Classic ? TEXT("Classic") : TEXT("Mattekar");
		const TArray<FAcUiListColumn> Columns = ArcaneLore->GetColumns();
		TestTrue(FString::Printf(TEXT("%s: an icon column leads"), StyleName),
			Columns.Num() == 3 && Columns[0].Kind == EAcUiCellKind::Icon);
		TestEqual(FString::Printf(TEXT("%s: the name moves along one"), StyleName),
			ArcaneLore->GetCellText(1).ToString(), Name);
		TestEqual(FString::Printf(TEXT("%s: and the value"), StyleName), ArcaneLore->GetCellText(2).ToString(),
			FString(TEXT("165")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetLeavesWithWorldTest,
	"Mattekar.UI.CharacterSheet.ClosesWhenTheWorldIsLeft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #10258: left open, the sheet stayed over the lobby, where its key does nothing.
bool FAcCharacterSheetLeavesWithWorldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (!Sheet)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	FAcUiModelTestAccess::BindCharacterSheet(*Domain, *Sheet);
	FillCharacter(*Domain->GetModel());
	Domain->SetCharacterSheetVisible(true);
	TestTrue(TEXT("open in the world"), Domain->IsCharacterSheetVisible());
	Domain->OnBridgeLost();
	TestFalse(TEXT("closed once the world is left"), Domain->IsCharacterSheetVisible());
	FillCharacter(*Domain->GetModel());
	TestFalse(TEXT("and still closed when a character is back"), Domain->IsCharacterSheetVisible());
	Domain->SetCharacterSheetVisible(true);
	TestTrue(TEXT("its key opens it again"), Domain->IsCharacterSheetVisible());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
