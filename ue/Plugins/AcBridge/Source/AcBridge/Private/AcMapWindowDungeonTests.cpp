#include "AcMapWindow.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcDungeonMap.h"
#include "AcMapCoordinates.h"
#include "AcMapMarker.h"
#include "AcSettingsModel.h"
#include "AcDungeonMapService.h"
#include "AcDungeonMapSurface.h"
#include "AcGamepadWindow.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/TextBlock.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiLevelColumn.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarPlayerSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"

#include "AcMapWindowTestHelpers.h"

struct FAcDungeonMapServiceTestAccess
{
	static void Enter(UAcDungeonMapService& Service, const TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe>& Area,
		const FVector& Position)
	{
		Service.Current = Area;
		Service.Position = Position;
		Service.bInEnclosedCell = true;
	}

	static bool SetNames(UAcDungeonMapService& Service, const FString& Json, FString& OutError)
	{
		return UAcDungeonMapService::ParseNames(Json, Service.Names, OutError);
	}

	static void AddBuilt(UAcDungeonMapService& Service, const TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe>& Area)
	{
		Service.Cache.Insert(Area, 0);
	}

	/** Waits for the builds in flight and runs their completions, queued to the game thread. */
	static void FinishBuilds(UAcDungeonMapService& Service)
	{
		for (TFuture<void>& Task : Service.Builds)
		{
			Task.Wait();
		}
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}

	static int32 VisitedCount(const UAcDungeonMapService& Service, uint32 Landblock)
	{
		const TSet<uint16>* Visited = Service.Exploration.FindVisited(Landblock);
		return Visited ? Visited->Num() : 0;
	}

	static void Leave(UAcDungeonMapService& Service)
	{
		Service.Current.Reset();
		Service.bInEnclosedCell = false;
	}
};

static TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe> MakeTwoLevelArea(uint32 Landblock = 0x01E3, uint16 FirstCell = 0x100)
{
	TSharedRef<FAcDungeonMapArea, ESPMode::ThreadSafe> Area = MakeShared<FAcDungeonMapArea, ESPMode::ThreadSafe>();
	Area->Landblock = Landblock;
	Area->Cells = { FirstCell, static_cast<uint16>(FirstCell + 1) };
	for (const TPair<uint16, float>& Cell : { TPair<uint16, float>(FirstCell, 0.0f), TPair<uint16, float>(FirstCell + 1, -6.0f) })
	{
		FAcDungeonMapFloor& Floor = Area->Floors.AddDefaulted_GetRef();
		Floor.Points = { FVector2f(0.0f, 0.0f), FVector2f(10.0f, 0.0f), FVector2f(10.0f, 10.0f), FVector2f(0.0f, 10.0f) };
		Floor.MinZ = Cell.Value;
		Floor.MaxZ = Cell.Value;
		Floor.Cell = Cell.Key;
	}
	AcDungeonMap::AssignLevels(*Area);
	return Area;
}

// ADR 0058 section 6 and the user's calls of 2026-11-26: in a dungeon the Map shows a "Dereth" / dungeon
// tab strip and opens on the dungeon, with the elevator column (levels from the top, the player's marked) and
// without the location search or filters (the marker editor stays: dungeons hold markers too); a chosen level stops
// following until Follow; the
// Dereth tab brings the world map back; leaving the dungeon removes the tab.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDungeonTabTest, "Mattekar.UI.Map.DungeonTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDungeonTabTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcDungeonMapService* Service = Open.Map->GetDungeonMaps();
	UAcUiTabStrip* Tabs = Open.Window->GetWindowFrame() ? Open.Window->GetWindowFrame()->GetTabStrip() : nullptr;
	UWidget* DungeonView = Open.Find<UWidget>(TEXT("MapDungeonView"));
	UWidget* WorldMap = Open.Find<UWidget>(TEXT("MapSurface"));
	UWidget* Search = Open.Find<UWidget>(TEXT("MapPoiSearchRow"));
	UAcUiLevelColumn* Levels = Open.Find<UAcUiLevelColumn>(TEXT("MapDungeonLevels"));
	UAcDungeonMapSurface* Surface = Open.Find<UAcDungeonMapSurface>(TEXT("MapDungeonSurface"));
	UAcUiButton* Follow = Open.Find<UAcUiButton>(TEXT("MapFollow"));
	UTextBlock* Line = Open.Find<UTextBlock>(TEXT("MapCoordinates"));
	if (!TestTrue(TEXT("the dungeon view and its controls are built"), Service && Tabs && DungeonView && WorldMap &&
		Search && Levels && Surface && Follow && Line))
	{
		return false;
	}
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	TestEqual(TEXT("outside a dungeon there are no tabs"), Tabs->GetTabCount(), 0);

	// A "Remove marker?" pending on the Dereth tab is answered no as the dungeon tab takes over.
	const FString Camp = Open.AddMarker(TEXT("Camp"));
	Open.RightClickMarker(Camp);
	Open.ChooseMenuEntry(TEXT("RemoveMarker"));
	UAcUiConfirmation* Prompt = Open.Find<UAcUiConfirmation>(TEXT("MapMarkerPrompt"));
	TestTrue(TEXT("the remove question is asked"), Prompt && Prompt->IsPending());

	// An area with no level floor to draw has no tab.
	TSharedRef<FAcDungeonMapArea, ESPMode::ThreadSafe> Bare = MakeShared<FAcDungeonMapArea, ESPMode::ThreadSafe>();
	Bare->Landblock = 0x01E3;
	Bare->Cells = { 0x100 };
	FAcDungeonMapServiceTestAccess::Enter(*Service, Bare, FVector(5.0, 5.0, 0.0));
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	TestEqual(TEXT("an area with no floors has no tab"), Tabs->GetTabCount(), 0);

	const TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe> Area = MakeTwoLevelArea();
	FAcDungeonMapServiceTestAccess::Enter(*Service, Area, FVector(5.0, 5.0, 0.0));
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	if (!TestEqual(TEXT("in a dungeon: Dereth and the dungeon"), Tabs->GetTabCount(), 2))
	{
		return false;
	}
	TestEqual(TEXT("the dungeon's fallback title"), Tabs->GetLabels()[1].ToString(), FString(TEXT("Dungeon")));
	TestEqual(TEXT("the page's banner carries it"), Surface->GetTitle().ToString(), FString(TEXT("Dungeon")));
	TestEqual(TEXT("the Map opens on the dungeon"), Tabs->GetSelectedIndex(), 1);
	TestFalse(TEXT("the hidden remove question was answered"), Prompt && Prompt->IsPending());
	TestFalse(TEXT("and its dialog closed"), Open.Window->IsMarkerDialogOpen());
	TestTrue(TEXT("the dungeon view shows, the world map does not"),
		DungeonView->IsVisible() && WorldMap->GetVisibility() == ESlateVisibility::Collapsed);
	TestTrue(TEXT("no location search in a dungeon"), Search->GetVisibility() == ESlateVisibility::Collapsed);
	TestEqual(TEXT("a level per height"), Levels->GetLevelCount(), 2);
	TestEqual(TEXT("the player's level is marked"), Levels->GetMarkedLevel(), 0);
	TestEqual(TEXT("and shown"), Levels->GetSelectedLevel(), 0);
	TestTrue(TEXT("following"), Follow->IsToggled());
	TestEqual(TEXT("the line names the level"), Line->GetText().ToString(), FString(TEXT("Level 1 of 2 (you are here)")));

	FAcDungeonMapView Before;
	Surface->GetView(Before);
	const FVector2f Held = Surface->GetCenter(Before);
	Levels->GetLevelButton(1)->OnClicked.Broadcast();
	TestEqual(TEXT("a chosen level shows"), Surface->GetShownLevel(), 1);
	FAcDungeonMapServiceTestAccess::Enter(*Service, Area, FVector(9.0, 2.0, 0.0)); // the player walks on
	FAcDungeonMapView After;
	Surface->GetView(After);
	TestTrue(TEXT("the view holds while another level shows"), Surface->GetCenter(After).Equals(Held, 1e-4f));
	TestEqual(TEXT("the column lights it"), Levels->GetSelectedLevel(), 1);
	TestFalse(TEXT("and Follow is not lit"), Follow->IsToggled());
	TestEqual(TEXT("the line says where the player is"), Line->GetText().ToString(),
		FString(TEXT("Level 2 of 2    You are on level 1")));
	Open.Click(TEXT("MapFollow"));
	TestEqual(TEXT("Follow returns to the player's level"), Surface->GetShownLevel(), 0);
	TestTrue(TEXT("and is lit"), Follow->IsToggled());

	Tabs->SelectTab(0);
	TestTrue(TEXT("the Dereth tab brings the world map and its rows back"),
		WorldMap->IsVisible() && Search->IsVisible() && DungeonView->GetVisibility() == ESlateVisibility::Collapsed);

	FAcDungeonMapServiceTestAccess::Leave(*Service);
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	TestEqual(TEXT("leaving the dungeon removes the tabs"), Tabs->GetTabCount(), 0);
	TestTrue(TEXT("and the world map stays"), WorldMap->IsVisible());
	return true;
}

// #9506: in a dungeon a gamepad opens on it, one part on from Dereth's map, steps its levels, and comes back to the player's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDungeonGamepadTest, "Mattekar.UI.Map.GamepadDungeon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDungeonGamepadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcDungeonMapService* Service = Open.Map->GetDungeonMaps();
	UAcDungeonMapSurface* Surface = Open.Find<UAcDungeonMapSurface>(TEXT("MapDungeonSurface"));
	UWidget* WorldMap = Open.Find<UWidget>(TEXT("MapSurface"));
	if (!TestTrue(TEXT("the dungeon view is built"), Service && Surface && WorldMap))
	{
		return false;
	}
	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), false, true);
	FAcDungeonMapServiceTestAccess::Enter(*Service, MakeTwoLevelArea(), FVector(5.0, 5.0, 0.0));
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	const auto Describe = [&Open]()
	{
		FAcGamepadWindow Offer;
		Open.Window->DescribeForGamepad(Offer);
		return Offer;
	};
	const FAcGamepadWindow Offer = Describe();
	if (!TestTrue(TEXT("it opens on the dungeon, with its levels to step"), Offer.Panes.Num() == 4 && Offer.StartPane == 3 &&
		Offer.View && Offer.View->StepFloor && Offer.Main))
	{
		return false;
	}
	TestTrue(TEXT("and the player's arrow left clear"), Offer.View->bOnPlayer);
	Offer.View->StepFloor(1);
	TestEqual(TEXT("down a level"), Surface->GetShownLevel(), 1);
	Offer.View->StepFloor(1);
	TestEqual(TEXT("and no further"), Surface->GetShownLevel(), 1);
	Offer.Panes[2].Show();
	const FAcGamepadWindow Dereth = Describe();
	TestTrue(TEXT("Dereth's map is the part before it"), WorldMap->IsVisible() && Dereth.StartPane == 2 &&
		Dereth.View && !Dereth.View->StepFloor);
	Dereth.Main();
	TestTrue(TEXT("from where the player, not on it, is back in the dungeon"), !WorldMap->IsVisible());
	TestEqual(TEXT("on the player's level"), Surface->GetShownLevel(), 0);
	return true;
}

// The user's call of 2026-11-26: reopened in the same dungeon, the Map keeps the zoom the player left it at (the
// window is made anew on each open); another dungeon opens at its own, or the default.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDungeonZoomKeptTest, "Mattekar.UI.Map.DungeonZoomKept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDungeonZoomKeptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcDungeonMapService* Service = Open.Map->GetDungeonMaps();
	UAcDungeonMapSurface* Surface = Open.Find<UAcDungeonMapSurface>(TEXT("MapDungeonSurface"));
	if (!TestTrue(TEXT("the dungeon view is built"), Service && Surface))
	{
		return false;
	}
	FAcDungeonMapServiceTestAccess::Enter(*Service, MakeTwoLevelArea(), FVector(5.0, 5.0, 0.0));
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	Surface->Synchronize();
	const float Default = Surface->GetPixelsPerMetre();
	Surface->ZoomBy(2);
	const float Zoomed = Surface->GetPixelsPerMetre();
	TestTrue(TEXT("zoomed in"), Zoomed > Default);

	if (!Open.Reopen(*this))
	{
		return false;
	}
	UAcDungeonMapSurface* Reopened = Open.Find<UAcDungeonMapSurface>(TEXT("MapDungeonSurface"));
	if (!TestTrue(TEXT("a new window, a new view"), Reopened && Reopened != Surface))
	{
		return false;
	}
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	Reopened->Synchronize();
	TestEqual(TEXT("reopened in the same dungeon, the zoom is kept"), Reopened->GetPixelsPerMetre(), Zoomed);

	// Another dungeon in the same landblock (two dungeons can share one) keeps a zoom of its own.
	FAcDungeonMapServiceTestAccess::Enter(*Service, MakeTwoLevelArea(0x01E3, 0x200), FVector(5.0, 5.0, 0.0));
	Reopened->Synchronize();
	TestEqual(TEXT("another dungeon keeps the view's zoom until it has its own"), Reopened->GetPixelsPerMetre(), Zoomed);
	Reopened->ZoomBy(-3);
	const float OtherZoom = Reopened->GetPixelsPerMetre();
	FAcDungeonMapServiceTestAccess::Enter(*Service, MakeTwoLevelArea(), FVector(5.0, 5.0, 0.0));
	Reopened->Synchronize();
	TestEqual(TEXT("back in the first, its own zoom again"), Reopened->GetPixelsPerMetre(), Zoomed);
	FAcDungeonMapServiceTestAccess::Enter(*Service, MakeTwoLevelArea(0x01E3, 0x200), FVector(5.0, 5.0, 0.0));
	Reopened->Synchronize();
	TestEqual(TEXT("and the other, its own"), Reopened->GetPixelsPerMetre(), OtherZoom);
	return true;
}

// The user's call of 2026-11-26: the Map's settings menu turns Reveal Whole Dungeon Maps on and off, for a player
// who just wants to see where they are going; its check shows the setting as the menu opens.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDungeonRevealToggleTest, "Mattekar.UI.Map.DungeonRevealToggle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDungeonRevealToggleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	FOpenMap Open;
	if (!TestNotNull(TEXT("the player settings"), Settings) || !Open.Open(*this))
	{
		return false;
	}
	FConfigFile File;
	Open.Map->SetOptionsConfigForTesting(&File); // a test never saves the player's settings
	const bool bWas = Settings->GetDungeonMapRevealAll();
	ON_SCOPE_EXIT { Settings->SetDungeonMapRevealAll(bWas); };
	Settings->SetDungeonMapRevealAll(false);

	UAcDungeonMapService* Service = Open.Map->GetDungeonMaps();
	UAcUiContextMenu* Menu = Open.Find<UAcUiContextMenu>(TEXT("MapSettingsMenu"));
	UAcUiCheckBox* Check = Open.Find<UAcUiCheckBox>(TEXT("MapSettingsMenu/MapRevealAll"));
	if (!TestTrue(TEXT("the settings menu and its check are built"), Service && Menu && Check))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	FAcDungeonMapServiceTestAccess::Enter(*Service, MakeTwoLevelArea(), FVector(5.0, 5.0, 0.0));
	FAcDungeonMapView View;
	TestTrue(TEXT("off: the player's own map"), Service->GetView(View) && !View.bRevealAll);

	Open.Click(TEXT("MapSettings"));
	TestFalse(TEXT("the check shows it off"), Check->IsChecked());
	Check->SetIsChecked(true);
	Check->OnPayloadCheckChanged().Broadcast(*Check, true, Check->GetPayload());
	TestTrue(TEXT("checked, the setting is on"), Settings->GetDungeonMapRevealAll());
	TestTrue(TEXT("and the whole dungeon shows"), Service->GetView(View) && View.bRevealAll);
	Menu->Close();

	Settings->SetDungeonMapRevealAll(false); // as Settings > Interface would
	Open.Click(TEXT("MapSettings"));
	TestFalse(TEXT("the menu reads the setting as it opens"), Check->IsChecked());
	return true;
}

// The Map's reveal toggle saves the setting at once, so Settings takes it as committed: a later Apply must not put the
// old value back, and a change of it the player has pending in Settings stays theirs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDungeonRevealSettingsDraftTest, "Mattekar.UI.Map.DungeonRevealSettingsDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDungeonRevealSettingsDraftTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	FMattekarLocalSettingsValues Values;
	Values.bDungeonMapRevealAll = false;
	Model->SetCommitted(Values);
	Model->EditDraft().bItemTooltipComparison = !Values.bItemTooltipComparison; // another change, pending
	Model->RefreshDirty();

	Model->AdoptDungeonMapRevealAll(true);
	TestTrue(TEXT("committed"), Model->GetCommitted().bDungeonMapRevealAll);
	TestTrue(TEXT("and in the draft, so Apply keeps it"), Model->GetDraft().bDungeonMapRevealAll);
	TestEqual(TEXT("the other pending change stays"), Model->GetDraft().bItemTooltipComparison, !Values.bItemTooltipComparison);

	Model->EditDraft().bDungeonMapRevealAll = false; // the player unticks it in Settings, not yet applied
	Model->RefreshDirty();
	Model->AdoptDungeonMapRevealAll(true);
	TestFalse(TEXT("a pending change of it in Settings stays the player's"), Model->GetDraft().bDungeonMapRevealAll);
	return true;
}

// ADR 0058 section 5: the name table names a landblock, or the cells of it a narrower entry covers (two dungeons
// sharing a landblock); a document that breaks the schema is refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapNamesTest, "Mattekar.DungeonMap.Names",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapNamesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	FString Error;
	const bool bParsed = FAcDungeonMapServiceTestAccess::SetNames(*Service, TEXT(
		"{\"schema\":\"mattekar.dungeon-names.v1\",\"entries\":["
		"{\"landblock\":\"0x01E3\",\"name\":\"Glenden Wood Dungeon\"},"
		"{\"landblock\":\"0x000D\",\"name\":\"Secured Vault Sewers\"},"
		"{\"landblock\":\"0x000D\",\"name\":\"Reinforced Vault Sewers\",\"first_cell\":512,\"last_cell\":767}]}"), Error);
	if (!TestTrue(FString::Printf(TEXT("the table parses (%s)"), *Error), bParsed))
	{
		return false;
	}
	TestEqual(TEXT("a landblock's name"), Service->FindDungeonName(0x01E3, 0x030A), FString(TEXT("Glenden Wood Dungeon")));
	TestEqual(TEXT("the narrower entry wins in its cells"), Service->FindDungeonName(0x000D, 0x0210),
		FString(TEXT("Reinforced Vault Sewers")));
	TestEqual(TEXT("the landblock's name outside them"), Service->FindDungeonName(0x000D, 0x0105),
		FString(TEXT("Secured Vault Sewers")));
	TestTrue(TEXT("an unnamed landblock has none"), Service->FindDungeonName(0x0150, 0x0100).IsEmpty());
	// Dungeons sharing a landblock: an entry naming a cell names the area holding it; the landblock's entry the rest.
	TestTrue(TEXT("a table with seeded entries parses"), FAcDungeonMapServiceTestAccess::SetNames(*Service, TEXT(
		"{\"schema\":\"mattekar.dungeon-names.v1\",\"entries\":["
		"{\"landblock\":\"0x00D1\",\"name\":\"Ancient Caves\"},"
		"{\"landblock\":\"0x00D1\",\"name\":\"Deeper Caves\",\"cells\":[2503]},"
		"{\"landblock\":\"0x00D1\",\"name\":\"Deepest Caves\",\"cells\":[695,700]}]}"), Error));
	const TSet<uint16> Deepest = { 0x02B0, 0x02B7 };
	const TSet<uint16> Deeper = { 0x09C7, 0x09C8 };
	const TSet<uint16> Other = { 0x0E92 };
	TestEqual(TEXT("the area holding a seed takes its name"), Service->FindDungeonName(0x00D1, 0x02B0, &Deepest),
		FString(TEXT("Deepest Caves")));
	TestEqual(TEXT("each its own"), Service->FindDungeonName(0x00D1, 0x09C8, &Deeper), FString(TEXT("Deeper Caves")));
	TestEqual(TEXT("an area holding no seed takes the landblock's name"), Service->FindDungeonName(0x00D1, 0x0E92, &Other),
		FString(TEXT("Ancient Caves")));
	TestEqual(TEXT("without an area, a seeded entry never applies"), Service->FindDungeonName(0x00D1, 0x09C7),
		FString(TEXT("Ancient Caves")));
	TestFalse(TEXT("cells beside a range are refused"), FAcDungeonMapServiceTestAccess::SetNames(*Service, TEXT(
		"{\"schema\":\"mattekar.dungeon-names.v1\",\"entries\":[{\"landblock\":\"0x00D1\",\"name\":\"X\","
		"\"cells\":[700],\"first_cell\":512}]}"), Error));
	TestFalse(TEXT("a cell outside the EnvCell range is refused"), FAcDungeonMapServiceTestAccess::SetNames(*Service, TEXT(
		"{\"schema\":\"mattekar.dungeon-names.v1\",\"entries\":[{\"landblock\":\"0x00D1\",\"name\":\"X\",\"cells\":[12]}]}"),
		Error));
	TestFalse(TEXT("an empty cell list is refused"), FAcDungeonMapServiceTestAccess::SetNames(*Service, TEXT(
		"{\"schema\":\"mattekar.dungeon-names.v1\",\"entries\":[{\"landblock\":\"0x00D1\",\"name\":\"X\",\"cells\":[]}]}"),
		Error));
	TestFalse(TEXT("another schema is refused"), FAcDungeonMapServiceTestAccess::SetNames(*Service,
		TEXT("{\"schema\":\"other\",\"entries\":[]}"), Error));
	TestFalse(TEXT("a range out of bounds is refused"), FAcDungeonMapServiceTestAccess::SetNames(*Service,
		TEXT("{\"schema\":\"mattekar.dungeon-names.v1\",\"entries\":[{\"landblock\":\"0x01E3\",\"name\":\"X\",\"first_cell\":16}]}"),
		Error));
	TestFalse(TEXT("a bound that is not a number is refused, not taken as the whole landblock"),
		FAcDungeonMapServiceTestAccess::SetNames(*Service, TEXT("{\"schema\":\"mattekar.dungeon-names.v1\",\"entries\":"
			"[{\"landblock\":\"0x01E3\",\"name\":\"X\",\"first_cell\":\"512\",\"last_cell\":767}]}"), Error));
	return true;
}

// The UI gallery's pose (ac.DungeonMap preview): it stands in for the world's observations, shows the whole area,
// records no exploration, and gives the world back when cleared.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapPreviewTest, "Mattekar.DungeonMap.Preview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapPreviewTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, MakeTwoLevelArea());
	Service->SetPreview(0x01E3, 0x101, FVector(5.0, 5.0, -6.0), 90.0f);
	FAcDungeonMapView View;
	if (!TestTrue(TEXT("the posed cell's area shows"), Service->GetView(View)))
	{
		return false;
	}
	TestTrue(TEXT("all of it"), View.bRevealAll);
	TestEqual(TEXT("on the posed level"), View.PlayerLevel, 1);

	FAcDungeonMapObservation Outside;
	Outside.PlayerIid = 0x50000001;
	Service->Observe(Outside); // the world says the player is outdoors
	Service->ClearPosition();
	TestTrue(TEXT("the pose holds against the world"), Service->GetView(View));
	FAcDungeonMapObservation Inside;
	Inside.bInEnclosedCell = true;
	Inside.PlayerIid = 0x50000001;
	Inside.Landblock = 0x01E3;
	Inside.Cell = 0x100;
	Service->Observe(Inside);
	TestEqual(TEXT("and records nothing the world reports meanwhile"), FAcDungeonMapServiceTestAccess::VisitedCount(*Service, 0x01E3), 0);

	Service->ClearPreview();
	TestFalse(TEXT("cleared, nothing shows until the world says where the player is"), Service->GetView(View));
	TestFalse(TEXT("and the pose is gone"), Service->IsPreviewing());
	return true;
}

// ADR 0058 section 6: a door the client publishes in the player's area is remembered and shown; one in another
// landblock or outside the area is not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapDoorSightingsTest, "Mattekar.DungeonMap.DoorSightings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapDoorSightingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, MakeTwoLevelArea());
	FAcDungeonMapObservation Inside;
	Inside.bInEnclosedCell = true;
	Inside.Landblock = 0x01E3;
	Inside.Cell = 0x100;
	Inside.Position = FVector(5.0, 5.0, 0.0);
	for (const uint32 CellId : { 0x01E30101u, 0x01E40100u, 0x01E30150u })
	{
		FAcDungeonDoorSighting& Door = Inside.Doors.AddDefaulted_GetRef();
		Door.CellId = CellId;
		Door.Position = FVector(5.0, 2.0, -6.0);
	}
	Service->Observe(Inside); // no player iid: nothing is written, the session keeps it
	FAcDungeonMapView View;
	if (!TestTrue(TEXT("the area shows"), Service->GetView(View)))
	{
		return false;
	}
	TestTrue(TEXT("the door in the area is remembered, the others are not"), View.Doors && View.Doors->Num() == 1 &&
		(*View.Doors)[0].Cell == 0x101 && FMath::IsNearlyEqual((*View.Doors)[0].AngleDegrees, 90.0f, 0.01f));
	Inside.Doors.Reset();
	Service->Observe(Inside);
	Service->GetView(View);
	TestTrue(TEXT("and stays remembered once out of sight"), View.Doors && View.Doors->Num() == 1);

	// Portals, lifestones and switches follow the same rule.
	for (const uint32 CellId : { 0x01E30100u, 0x01E40100u })
	{
		FAcDungeonLandmarkSighting& Landmark = Inside.Landmarks.AddDefaulted_GetRef();
		Landmark.Kind = EAcDungeonLandmarkKind::Lifestone;
		Landmark.CellId = CellId;
		Landmark.Position = FVector(3.0, 3.0, 0.0);
	}
	Service->Observe(Inside);
	Service->GetView(View);
	TestTrue(TEXT("the lifestone in the area is remembered, the other is not"), View.Landmarks && View.Landmarks->Num() == 1 &&
		(*View.Landmarks)[0].Kind == EAcDungeonLandmarkKind::Lifestone && (*View.Landmarks)[0].Cell == 0x100);
	return true;
}

// ADR 0058 section 6 (ac_map add_dungeon_marker): where the player stands, for a marker placed there; nothing outside a
// built area.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapPlayerPlaceTest, "Mattekar.DungeonMap.PlayerPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapPlayerPlaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	uint32 Landblock = 0;
	uint16 Cell = 0;
	FVector Position{FVector::ZeroVector};
	TestFalse(TEXT("nowhere yet"), Service->GetPlayerPlace(Landblock, Cell, Position));
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, MakeTwoLevelArea());
	FAcDungeonMapObservation Inside;
	Inside.bInEnclosedCell = true;
	Inside.Landblock = 0x01E3;
	Inside.Cell = 0x101;
	Inside.Position = FVector(4.0, 6.0, -6.0);
	Service->Observe(Inside);
	TestTrue(TEXT("in the built area: its cell and position"), Service->GetPlayerPlace(Landblock, Cell, Position) &&
		Landblock == 0x01E3 && Cell == 0x101 && Position.Equals(FVector(4.0, 6.0, -6.0)));
	Service->SetPreview(0x01E3, 0x100, FVector(5.0, 5.0, 0.0), 0.0f);
	TestFalse(TEXT("a preview's pose is not the player's"), Service->GetPlayerPlace(Landblock, Cell, Position));
	Service->ClearPreview();
	FAcDungeonMapObservation Outside;
	Service->Observe(Outside);
	TestFalse(TEXT("outdoors, nowhere"), Service->GetPlayerPlace(Landblock, Cell, Position));
	return true;
}

// ADR 0058 section 4 (the user's ask of 2026-11-26): ac.DungeonMap forget starts the dungeon the player stands in
// unexplored again, its doors and landmarks with it, and leaves another dungeon (one sharing the landblock too) alone;
// 'forget all' clears every dungeon. The cell the player stands in is visited again, and fades in as a new reveal.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapForgetExplorationTest, "Mattekar.DungeonMap.ForgetExploration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapForgetExplorationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	TestEqual(TEXT("nothing loaded yet, nothing to forget"), Service->ForgetExploration(true), static_cast<int32>(INDEX_NONE));
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, MakeTwoLevelArea());
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, MakeTwoLevelArea(0x01E3, 0x200));
	FAcDungeonMapObservation Inside;
	Inside.bInEnclosedCell = true;
	Inside.Landblock = 0x01E3;
	Inside.Cell = 0x200;
	Inside.Position = FVector(5.0, 5.0, 0.0);
	Service->Observe(Inside); // the other dungeon in the landblock
	Inside.Cell = 0x101;
	Inside.Position = FVector(5.0, 5.0, -6.0);
	Service->Observe(Inside);
	Inside.Cell = 0x100;
	Inside.Position = FVector(5.0, 5.0, 0.0);
	FAcDungeonDoorSighting& Door = Inside.Doors.AddDefaulted_GetRef();
	Door.CellId = 0x01E30101;
	Door.Position = FVector(5.0, 2.0, -6.0);
	Service->Observe(Inside);
	Inside.Doors.Reset();
	TestEqual(TEXT("three cells explored"), FAcDungeonMapServiceTestAccess::VisitedCount(*Service, 0x01E3), 3);

	TestEqual(TEXT("forget: this dungeon's two cells"), Service->ForgetExploration(false), 2);
	FAcDungeonMapView View;
	Service->GetView(View);
	TestTrue(TEXT("its door is forgotten too"), !View.Doors || View.Doors->IsEmpty());
	TestEqual(TEXT("the other dungeon in the landblock keeps its cell"), FAcDungeonMapServiceTestAccess::VisitedCount(*Service, 0x01E3),
		1);
	const uint64 Before = View.RevealCount;
	Service->Observe(Inside);
	Service->GetView(View);
	TestTrue(TEXT("the cell stood in is explored again, a new reveal"), View.Visited && View.Visited->Contains(0x100) &&
		View.RevealCount > Before);

	TestEqual(TEXT("forget all: every dungeon"), Service->ForgetExploration(true), 2);
	TestEqual(TEXT("nothing left"), FAcDungeonMapServiceTestAccess::VisitedCount(*Service, 0x01E3), 0);
	Service->SetPreview(0x01E3, 0x100, FVector(5.0, 5.0, 0.0), 0.0f);
	TestEqual(TEXT("a preview has nothing to forget"), Service->ForgetExploration(false), static_cast<int32>(INDEX_NONE));
	Service->ClearPreview();
	return true;
}

// ADR 0058 section 6 (the user's ask of 2026-11-26): an explored cell fades in rather than pops. The Map's page fades
// each reveal while it is shown and, opened again, everything revealed since its last page in one longer fade; the
// radar fades each reveal; nothing fades under Reveal Whole Dungeon Maps.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapRevealFadeTest, "Mattekar.DungeonMap.RevealFade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapRevealFadeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The fades below are explored play's: the player's own Reveal Whole Dungeon Maps (on in some
	// editors' saved settings) would turn them all off, so it is held off here (in memory only).
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	if (!TestNotNull(TEXT("the player settings"), Settings))
	{
		return false;
	}
	const bool bWasRevealAll = Settings->GetDungeonMapRevealAll();
	ON_SCOPE_EXIT { Settings->SetDungeonMapRevealAll(bWasRevealAll); };
	Settings->SetDungeonMapRevealAll(false);
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, MakeTwoLevelArea());
	FAcDungeonMapObservation Inside;
	Inside.bInEnclosedCell = true;
	Inside.Landblock = 0x01E3;
	Inside.Cell = 0x100;
	Inside.Position = FVector(5.0, 5.0, 0.0);
	Service->Observe(Inside);
	FAcDungeonMapView View;
	if (!TestTrue(TEXT("the area shows"), Service->GetView(View)) ||
		!TestTrue(TEXT("the first cell is a reveal"), View.RevealCount == 1 && View.Reveals && View.Reveals->Contains(0x100)))
	{
		return false;
	}

	// The radar: its first paint fades nothing, a reveal after fades in over LiveSeconds.
	FAcDungeonRevealFade Radar;
	Radar.Update(View, 10.0);
	TestTrue(TEXT("what was explored before the first paint just shows"), Radar.GetAlpha(0x100).Alpha == 1.0f && !Radar.IsFading());
	Inside.Cell = 0x101;
	Inside.Position = FVector(5.0, 5.0, -6.0);
	Service->Observe(Inside);
	Service->GetView(View);
	Radar.Update(View, 10.0);
	TestTrue(TEXT("a new cell starts clear"), FMath::IsNearlyZero(Radar.GetAlpha(0x101).Alpha) && Radar.GetAlpha(0x100).Alpha == 1.0f);
	Radar.Update(View, 10.0 + FAcDungeonRevealFade::LiveSeconds * 0.5);
	TestTrue(TEXT("halfway, half in"), FMath::IsNearlyEqual(Radar.GetAlpha(0x101).Alpha, 0.5f, 0.01f));
	Radar.Update(View, 10.01 + FAcDungeonRevealFade::LiveSeconds);
	TestTrue(TEXT("then fully in, and done"), Radar.GetAlpha(0x101).Alpha == 1.0f && !Radar.IsFading());
	Inside.Cell = 0x100;
	Inside.Position = FVector(5.0, 5.0, 0.0);
	Service->Observe(Inside);
	Service->GetView(View);
	TestEqual(TEXT("a cell visited again is no new reveal"), View.RevealCount, static_cast<uint64>(2));

	// The Map's page: opened, it fades in what its last page had not shown, together, over CatchUpSeconds.
	UAcDungeonMapSurface* Page = NewObject<UAcDungeonMapSurface>();
	Page->SetDungeonMaps(Service);
	Page->AdvanceRevealFade(View, 20.0);
	Page->AdvanceRevealFade(View, 20.0 + FAcDungeonRevealFade::CatchUpSeconds * 0.5);
	TestTrue(TEXT("a first open fades in the session's reveals together"),
		FMath::IsNearlyEqual(Page->GetRevealFade().GetAlpha(0x100).Alpha, 0.5f, 0.01f) &&
		FMath::IsNearlyEqual(Page->GetRevealFade().GetAlpha(0x101).Alpha, 0.5f, 0.01f));
	TestEqual(TEXT("the service keeps what the page showed"), Service->GetMapRevealsShown(*View.Area, 0), static_cast<uint64>(2));
	UAcDungeonMapSurface* Reopened = NewObject<UAcDungeonMapSurface>();
	Reopened->SetDungeonMaps(Service);
	Reopened->AdvanceRevealFade(View, 30.0);
	TestTrue(TEXT("opened again with nothing new, nothing fades"), !Reopened->GetRevealFade().IsFading());
	Reopened->ShowLevel(1); // a level the Map has not shown yet: what was explored there fades in when it is
	Reopened->AdvanceRevealFade(View, 30.5);
	TestTrue(TEXT("a level not shown before fades its rooms in"), FMath::IsNearlyZero(Reopened->GetRevealFade().GetAlpha(0x101).Alpha));
	Reopened->ShowLevel(INDEX_NONE);

	// Another dungeon in the same landblock explored with the Map shut: showing the first never counts its rooms as seen.
	const TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe> Other = MakeTwoLevelArea(0x01E3, 0x200);
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, Other);
	FAcDungeonMapObservation Elsewhere = Inside;
	Elsewhere.Cell = 0x200;
	Service->Observe(Elsewhere);
	Service->Observe(Inside); // back in the first, its page shown
	FAcDungeonMapView Back;
	Service->GetView(Back);
	Reopened->AdvanceRevealFade(Back, 31.0);
	TestEqual(TEXT("the first dungeon's page leaves the other's count alone"), Service->GetMapRevealsShown(*Other, 0),
		static_cast<uint64>(0));
	Service->Observe(Elsewhere);
	FAcDungeonMapView ElsewhereView;
	Service->GetView(ElsewhereView);
	Reopened->AdvanceRevealFade(ElsewhereView, 32.0);
	TestTrue(TEXT("the other dungeon's room fades in when its page shows"),
		FMath::IsNearlyZero(Reopened->GetRevealFade().GetAlpha(0x200).Alpha));

	// Reveal Whole Dungeon Maps: nothing fades, and turning it off later fades nothing it already drew.
	FAcDungeonMapView RevealAll = View;
	RevealAll.bRevealAll = true;
	RevealAll.RevealCount = View.RevealCount + 1;
	FAcDungeonRevealFade Whole;
	Whole.Start(0);
	Whole.Update(RevealAll, 40.0);
	TestTrue(TEXT("revealed whole, nothing fades"), !Whole.IsFading() && Whole.GetAlpha(0x101).Alpha == 1.0f &&
		Whole.GetShownThrough() == RevealAll.RevealCount);

	// A glimpsed room visited: the fade says so (its dashed walls give way to the visited ink).
	TMap<uint16, FAcDungeonReveal> Glimpsed;
	Glimpsed.Add(0x100, { 1, true });
	FAcDungeonMapView Visit;
	Visit.Reveals = &Glimpsed;
	Visit.RevealCount = 1;
	FAcDungeonRevealFade Crossfade;
	Crossfade.Start(0);
	Crossfade.Update(Visit, 0.0);
	TestTrue(TEXT("a glimpsed room's visit crossfades"), Crossfade.GetAlpha(0x100).bWasGlimpsed);
	return true;
}

// ADR 0058 section 6: a remembered door or landmark the server removed is forgotten once the player has stood where the
// client would show it (its cell, or one joined to it) for a few seconds of complete frames without it; never while
// the player is elsewhere, and a frame whose object list was cut short starts the wait again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapForgetGoneTest, "Mattekar.DungeonMap.ForgetGone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapForgetGoneTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, MakeTwoLevelArea());
	FAcDungeonMapObservation Seen;
	Seen.bInEnclosedCell = true;
	Seen.bSightingsComplete = true;
	Seen.Landblock = 0x01E3;
	Seen.Cell = 0x101;
	FAcDungeonDoorSighting& Door = Seen.Doors.AddDefaulted_GetRef();
	Door.CellId = 0x01E30101;
	Door.Position = FVector(5.0, 2.0, -6.0);
	FAcDungeonLandmarkSighting& Stone = Seen.Landmarks.AddDefaulted_GetRef();
	Stone.Kind = EAcDungeonLandmarkKind::Lifestone;
	Stone.CellId = 0x01E30101;
	Stone.Position = FVector(8.0, 8.0, -6.0);
	Service->Observe(Seen);
	FAcDungeonMapView View;
	if (!TestTrue(TEXT("both are remembered"), Service->GetView(View) && View.Doors && View.Doors->Num() == 1 &&
		View.Landmarks && View.Landmarks->Num() == 1))
	{
		return false;
	}

	// Gone from the server: the player stands in the other cell (not joined to theirs here), so nothing is forgotten.
	FAcDungeonMapObservation Away = Seen;
	Away.Doors.Reset();
	Away.Landmarks.Reset();
	Away.Cell = 0x100;
	for (const double Seconds : { 10.0, 20.0, 30.0 })
	{
		Away.Seconds = Seconds;
		Service->Observe(Away);
	}
	Service->GetView(View);
	TestTrue(TEXT("unseen from elsewhere, both stay"), View.Doors->Num() == 1 && View.Landmarks->Num() == 1);

	// In their cell: a portal by the lifestone does not keep it; a cut-short frame restarts the wait.
	FAcDungeonMapObservation Here = Away;
	Here.Cell = 0x101;
	FAcDungeonLandmarkSighting& Portal = Here.Landmarks.AddDefaulted_GetRef();
	Portal.Kind = EAcDungeonLandmarkKind::Portal;
	Portal.CellId = 0x01E30101;
	Portal.Position = FVector(8.0, 8.2, -6.0);
	// Frames every quarter second, as the domain feeds them.
	const auto Watch = [&Here, Service](double From, double To)
	{
		for (double Seconds = From; Seconds <= To + 1e-6; Seconds += 0.25)
		{
			Here.Seconds = Seconds;
			Service->Observe(Here);
		}
	};
	const auto StillThere = [&View, Service]()
	{
		Service->GetView(View);
		return View.Doors && View.Doors->Num() == 1 && View.Landmarks && View.Landmarks->ContainsByPredicate(
			[](const FAcDungeonLandmark& Landmark) { return Landmark.Kind == EAcDungeonLandmarkKind::Lifestone; });
	};
	Watch(40.0, 42.5);
	Watch(44.0, 44.0); // frames the domain dropped (an incoherent world, out of world) leave a gap
	TestTrue(TEXT("a gap in the frames restarts the wait"), StillThere());
	Here.bSightingsComplete = false;
	Watch(44.25, 44.25);
	Here.bSightingsComplete = true;
	Watch(44.5, 47.25);
	TestTrue(TEXT("and so does a cut-short frame"), StillThere());
	Service->InterruptSightings(); // a frame the domain dropped, within the gap the clock tolerates
	Watch(47.5, 50.25);
	TestTrue(TEXT("and so does a frame the domain could not observe"), StillThere());
	for (int32 Read = 0; Read < 20; ++Read)
	{
		Watch(50.25, 50.25); // the same source frame read again keeps its observation time
	}
	TestTrue(TEXT("a source frame read again does not age the wait"), StillThere());
	Watch(50.5, 50.5);
	Service->GetView(View);
	TestEqual(TEXT("missing three seconds beside the player, the door is forgotten"), View.Doors ? View.Doors->Num() : 0, 0);
	TestTrue(TEXT("and the lifestone, which the portal beside it does not stand for"), View.Landmarks &&
		!View.Landmarks->ContainsByPredicate([](const FAcDungeonLandmark& Landmark) { return Landmark.Kind == EAcDungeonLandmarkKind::Lifestone; }));
	TestTrue(TEXT("the portal is remembered"), View.Landmarks && View.Landmarks->ContainsByPredicate(
		[](const FAcDungeonLandmark& Landmark) { return Landmark.Kind == EAcDungeonLandmarkKind::Portal; }));
	return true;
}

// A preview's build that fails after the pose is cleared must not cancel, or hold back for the failure retry, the
// player's own request for the same cell made since.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapPreviewLateFailureTest, "Mattekar.DungeonMap.PreviewLateFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapPreviewLateFailureTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	Service->SetPreview(0x01E3, 0x100, FVector(5.0, 5.0, 0.0), 0.0f);
	uint32 Landblock = 0;
	uint16 Cell = 0;
	if (!TestTrue(TEXT("the pose asks for its area"), Service->TakeBuildRequest(Landblock, Cell)))
	{
		return false;
	}
	Service->Build(Landblock, Cell, {}); // no cells: this build fails
	Service->ClearPreview();
	FAcDungeonMapObservation Inside;
	Inside.bInEnclosedCell = true;
	Inside.Landblock = 0x01E3;
	Inside.Cell = 0x100;
	Service->Observe(Inside); // the player really stands in that cell
	FAcDungeonMapServiceTestAccess::FinishBuilds(*Service);
	TestTrue(TEXT("the player's request is still asked"), Service->TakeBuildRequest(Landblock, Cell));
	TestTrue(TEXT("for the player's cell"), Landblock == 0x01E3 && Cell == 0x100);
	Service->Shutdown();
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapGeometryRevisionTest, "Mattekar.DungeonMap.GeometryRevision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapGeometryRevisionTest::RunTest(const FString& Parameters)
{
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	FAcDungeonMapObservation Inside;
	Inside.bInEnclosedCell = true;
	Inside.Landblock = 0x01E3;
	Inside.Cell = 0x100;
	const auto StartBuild = [&]()
	{
		Service->Observe(Inside);
		uint32 Landblock = 0;
		uint16 Cell = 0;
		if (!Service->TakeBuildRequest(Landblock, Cell))
		{
			return false;
		}
		TArray<TPair<uint32, FAcEnvCell>> Cells;
		Cells.Emplace((Landblock << 16) | Cell, FAcEnvCell{});
		Service->Build(Landblock, Cell, MoveTemp(Cells));
		return true;
	};
	if (!TestTrue(TEXT("start an area build"), StartBuild()))
	{
		return false;
	}
	Service->SetGeometryRevision(1);
	FAcDungeonMapServiceTestAccess::FinishBuilds(*Service);
	FAcDungeonMapView View;
	TestFalse(TEXT("completion from prior Portal data is discarded"), Service->GetView(View));
	if (!TestTrue(TEXT("the current area can rebuild"), StartBuild()))
	{
		return false;
	}
	FAcDungeonMapServiceTestAccess::FinishBuilds(*Service);
	TestTrue(TEXT("the area built from current data is shown"), Service->GetView(View));
	Service->SetGeometryRevision(1);
	TestTrue(TEXT("the same revision retains the area"), Service->GetView(View));
	Service->SetGeometryRevision(2);
	TestFalse(TEXT("new Portal data expires the displayed area"), Service->GetView(View));
	Service->Observe(Inside);
	uint32 Landblock = 0;
	uint16 Cell = 0;
	TestTrue(TEXT("remaining in the same room requests fresh geometry"), Service->TakeBuildRequest(Landblock, Cell));
	Service->Shutdown();
	return true;
}

// ADR 0058 section 6 (the user's ask of 2026-11-26): the pointer resting on a landmark shows its label -- its name,
// else its kind, and a portal's destination once examined -- and a personal marker on top of it wins.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDungeonLandmarkLabelTest, "Mattekar.UI.Map.DungeonLandmarkLabel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDungeonLandmarkLabelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcDungeonMapService* Service = Open.Map->GetDungeonMaps();
	UAcDungeonMapSurface* Surface = Open.Find<UAcDungeonMapSurface>(TEXT("MapDungeonSurface"));
	if (!TestTrue(TEXT("the dungeon view is built"), Service && Surface))
	{
		return false;
	}
	FAcDungeonMapServiceTestAccess::AddBuilt(*Service, MakeTwoLevelArea());
	FAcDungeonMapObservation Inside;
	Inside.bInEnclosedCell = true;
	Inside.Landblock = 0x01E3;
	Inside.Cell = 0x100;
	Inside.Position = FVector(5.0, 5.0, 0.0);
	FAcDungeonLandmarkSighting& Portal = Inside.Landmarks.AddDefaulted_GetRef();
	Portal.Kind = EAcDungeonLandmarkKind::Portal;
	Portal.CellId = 0x01E30100;
	Portal.Position = FVector(5.0, 2.0, 0.0);
	Portal.Name = TEXT("Portal to Holtburg");
	Portal.Destination = TEXT("Holtburg Outpost");
	FAcDungeonLandmarkSighting& Stone = Inside.Landmarks.AddDefaulted_GetRef();
	Stone.Kind = EAcDungeonLandmarkKind::Lifestone;
	Stone.CellId = 0x01E30100;
	Stone.Position = FVector(8.0, 5.0, 0.0);
	Service->Observe(Inside);
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	Surface->Synchronize();

	// The page is 640 x 480 following the player at (5, 5), 6 px to the metre: the portal is 18 px below the middle.
	const FVector2f Size(640.0f, 480.0f);
	FString Label;
	Surface->HoverAt(FVector2f(321.0f, 257.0f), Size);
	TestTrue(TEXT("the portal's label: its name and destination"), Surface->GetHoveredLandmarkLabel(Label) &&
		Label == TEXT("Portal to Holtburg\nDestination: Holtburg Outpost"));
	Surface->HoverAt(FVector2f(338.0f, 240.0f), Size);
	TestTrue(TEXT("a lifestone with no name says what it is"), Surface->GetHoveredLandmarkLabel(Label) && Label == TEXT("Lifestone"));
	Surface->HoverAt(FVector2f(500.0f, 40.0f), Size);
	TestFalse(TEXT("over nothing, no label"), Surface->GetHoveredLandmarkLabel(Label));
	const float Edge = UAcDungeonMapSurface::GetLandmarkRadius(Surface->GetPixelsPerMetre());
	Surface->HoverAt(FVector2f(320.0f + Edge, 258.0f), Size);
	TestTrue(TEXT("the symbol's drawn edge shows the label too"), Surface->GetHoveredLandmarkLabel(Label));
	Surface->ZoomBy(3); // the page moves under the still pointer
	Surface->RefreshHover();
	TestFalse(TEXT("moved away from the pointer, the label goes"), Surface->GetHoveredLandmarkLabel(Label));
	Surface->ZoomBy(-3);
	Surface->HoverAt(FVector2f(321.0f, 257.0f), Size);
	Surface->MoveHoverPointer(FVector2f(421.0f, 257.0f), Size); // a drag pans the page along with the pointer
	Surface->PanBy(FVector2f(100.0f, 0.0f));
	Surface->RefreshHover();
	TestTrue(TEXT("a pan carries the portal along under the pointer"), Surface->GetHoveredLandmarkLabel(Label));
	Surface->MoveHoverPointer(FVector2f(421.0f, 357.0f), Size);
	Surface->RefreshHover();
	TestFalse(TEXT("the pointer moved off it mid-press, the label goes"), Surface->GetHoveredLandmarkLabel(Label));
	Surface->PanBy(FVector2f(-415.0f, 0.0f)); // the portal at the page's left edge, the held pointer just past it
	Surface->MoveHoverPointer(FVector2f(-2.0f, 257.0f), Size);
	Surface->RefreshHover();
	TestFalse(TEXT("off the page, no label even beside a landmark"), Surface->GetHoveredLandmarkLabel(Label));
	Surface->MoveHoverPointer(FVector2f(4.0f, 257.0f), Size);
	Surface->RefreshHover();
	TestTrue(TEXT("back on the page, its label again"), Surface->GetHoveredLandmarkLabel(Label));
	Surface->PanBy(FVector2f(415.0f, 0.0f));
	Surface->PanBy(FVector2f(-100.0f, 0.0f));
	Surface->HoverAt(FVector2f(321.0f, 257.0f), Size);
	Surface->ClearHover();
	Surface->RefreshHover();
	TestFalse(TEXT("the pointer gone, nothing is hovered"), Surface->GetHoveredLandmarkLabel(Label));

	FString Id;
	FString Diagnostic;
	Open.Map->CreateDungeonMarker(0x01E3, 0x100, FVector(5.0, 2.0, 0.0), TEXT("Exit"), FString(), TEXT("pin"), TEXT("gold"), Id,
		Diagnostic);
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	Surface->HoverAt(FVector2f(320.0f, 258.0f), Size);
	TestTrue(TEXT("a marker on top of a landmark wins"), Surface->GetHoveredMarker() == Id && !Surface->GetHoveredLandmarkLabel(Label));
	return true;
}

// ADR 0058 section 6 (amended 2026-11-26): markers.json keeps a dungeon's personal markers in dungeon_markers, with a
// dungeon position in place of Dereth coordinates; ids are unique across both lists; a file with none leaves the list
// out (so a Dereth-only file reads as before).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDungeonMarkerFormatTest, "Mattekar.UI.Map.DungeonMarkerFormat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDungeonMarkerFormatTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcMapMarkerRecord Dereth;
	Dereth.Id = TEXT("79d22cad-b98a-493b-9122-f78ee380e9c2");
	Dereth.Name = TEXT("Meeting stone");
	Dereth.IconKey = TEXT("star");
	Dereth.ColorKey = TEXT("violet");
	Dereth.EastWest = 12.3;
	Dereth.NorthSouth = -45.6;
	AcMapCoordinates::ToNormalized(Dereth.EastWest, Dereth.NorthSouth, Dereth.Normalized);
	Dereth.CreatedUtc = FDateTime(2026, 11, 26);
	Dereth.UpdatedUtc = Dereth.CreatedUtc;
	FAcMapMarkerRecord Lever = Dereth;
	Lever.Id = TEXT("0b3c5a8e-2f71-4c1d-9a6e-5d2f8b1c7e40");
	Lever.Name = TEXT("Lever room");
	Lever.Note = TEXT("Pull the left one");
	Lever.EastWest = 0.0;
	Lever.NorthSouth = 0.0;
	Lever.Normalized = FVector2D::ZeroVector;
	Lever.DungeonLandblock = 0x01E3;
	Lever.DungeonCell = 0x021E;
	Lever.DungeonPosition = FVector(30.1, -55.26, 0.0);

	TArray<uint8> Bytes;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("both kinds serialize (%s)"), *Error),
		FAcMapMarkerStore::SerializeDocumentBytes({ Dereth, Lever }, Bytes, Error)))
	{
		return false;
	}
	TArray<FAcMapMarkerRecord> Read;
	TestTrue(FString::Printf(TEXT("and read back (%s)"), *Error), FAcMapMarkerStore::ParseDocumentBytes(Bytes, Read, Error));
	const FAcMapMarkerRecord* ReadLever = Read.FindByPredicate([](const FAcMapMarkerRecord& Record) { return Record.IsInDungeon(); });
	TestTrue(TEXT("the dungeon marker keeps its place"), Read.Num() == 2 && ReadLever && ReadLever->DungeonLandblock == 0x01E3 &&
		ReadLever->DungeonCell == 0x021E && ReadLever->DungeonPosition.Equals(FVector(30.1, -55.26, 0.0), 1e-6) &&
		ReadLever->Note == Lever.Note);
	TArray<uint8> DerethOnly;
	FAcMapMarkerStore::SerializeDocumentBytes({ Dereth }, DerethOnly, Error);
	const FString DerethText(UTF8_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(DerethOnly.GetData())));
	TestFalse(TEXT("a file with no dungeon markers leaves the list out"), DerethText.Contains(TEXT("dungeon_markers")));

	auto Document = [](const TCHAR* DungeonMarker)
	{
		const FString Text = FString::Printf(TEXT("{\"schema\":1,\"markers\":[],\"dungeon_markers\":[%s]}"), DungeonMarker);
		const FTCHARToUTF8 Utf8(*Text);
		return TArray<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	};
	const TCHAR* const Good = TEXT("{\"id\":\"0b3c5a8e-2f71-4c1d-9a6e-5d2f8b1c7e40\",\"name\":\"X\",\"icon\":\"pin\",\"color\":\"gold\","
		"\"landblock\":\"0x01E3\",\"cell\":542,\"x\":1,\"y\":2,\"z\":0,\"created_utc\":\"2026-11-26T00:00:00.000Z\","
		"\"updated_utc\":\"2026-11-26T00:00:00.000Z\"}");
	TestTrue(TEXT("a dungeon marker alone reads"), FAcMapMarkerStore::ParseDocumentBytes(Document(Good), Read, Error));
	const TPair<const TCHAR*, FString> Bad[] = {
		{ TEXT("a lowercase landblock"), FString(Good).Replace(TEXT("0x01E3"), TEXT("0x01e3")) },
		{ TEXT("a cell outside the EnvCell range"), FString(Good).Replace(TEXT("\"cell\":542"), TEXT("\"cell\":12")) },
		{ TEXT("a cell that is a string"), FString(Good).Replace(TEXT("\"cell\":542"), TEXT("\"cell\":\"542\"")) },
		{ TEXT("a missing height"), FString(Good).Replace(TEXT(",\"z\":0"), TEXT("")) },
	};
	for (const TPair<const TCHAR*, FString>& Case : Bad)
	{
		TestFalse(FString::Printf(TEXT("refuses %s"), Case.Key), FAcMapMarkerStore::ParseDocumentBytes(Document(*Case.Value), Read, Error));
	}
	const FString Twice = FString::Printf(TEXT("{\"schema\":1,\"markers\":[{\"id\":\"0b3c5a8e-2f71-4c1d-9a6e-5d2f8b1c7e40\","
		"\"name\":\"Y\",\"icon\":\"pin\",\"color\":\"gold\",\"east_west\":0,\"north_south\":0,\"created_utc\":\"2026-11-26T00:00:00.000Z\","
		"\"updated_utc\":\"2026-11-26T00:00:00.000Z\"}],\"dungeon_markers\":[%s]}"), Good);
	const FTCHARToUTF8 TwiceUtf8(*Twice);
	TestFalse(TEXT("refuses an id in both lists"), FAcMapMarkerStore::ParseDocumentBytes(
		TArray<uint8>(reinterpret_cast<const uint8*>(TwiceUtf8.Get()), TwiceUtf8.Length()), Read, Error));
	return true;
}

// ADR 0058 section 6 (the user's calls of 2026-11-26): on the dungeon tab a right click on a floor places a personal
// marker there (selected, in the editor), a click on empty page lets go and one on the marker selects it, a drag moves
// it to another floor, each level holding one has a dot on the level column, and "Add Marker" places one where the
// player stands. They stay off the Dereth map.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDungeonMarkersTest, "Mattekar.UI.Map.DungeonMarkers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDungeonMarkersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcDungeonMapService* Service = Open.Map->GetDungeonMaps();
	UAcDungeonMapSurface* Surface = Open.Find<UAcDungeonMapSurface>(TEXT("MapDungeonSurface"));
	UAcUiLevelColumn* Levels = Open.Find<UAcUiLevelColumn>(TEXT("MapDungeonLevels"));
	if (!TestTrue(TEXT("the dungeon view is built"), Service && Surface && Levels))
	{
		return false;
	}
	FAcDungeonMapServiceTestAccess::Enter(*Service, MakeTwoLevelArea(), FVector(5.0, 5.0, 0.0));
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	Surface->Synchronize();
	const int32 DerethFeatures = Open.Map->GetPoiFeatureCount(8);
	// The page is 640 x 480 following the player at (5, 5): its middle is the player's spot, 6 px to the metre.
	const FSurfacePointer Pointer(*Surface);
	// A right click and its menu's "Add Marker Here" then Save, as the player places one (#4956).
	const auto AddHere = [this, &Open, &Pointer](const FVector2D& Local)
	{
		Pointer.Click(EKeys::RightMouseButton, Local);
		const bool bOffered = Open.ChooseMenuEntry(TEXT("AddHere"));
		Open.Click(TEXT("MapMarkerSave"));
		return bOffered;
	};
	TestTrue(TEXT("a right click on a floor offers Add marker here"), AddHere(FVector2D(320.0, 240.0)));
	FAcMapMarkerRecord Placed;
	if (!TestTrue(TEXT("which places a marker there, selected"), Open.Map->GetEditedPersonalMarker(Placed) &&
		Placed.IsInDungeon() && Placed.DungeonLandblock == 0x01E3 && Placed.DungeonCell == 0x100 &&
		FMath::IsNearlyEqual(Placed.DungeonPosition.X, 5.0, 0.01) && FMath::IsNearlyEqual(Placed.DungeonPosition.Y, 5.0, 0.01)))
	{
		return false;
	}
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	TestTrue(TEXT("the level column dots its level"), Levels->HasMarkers(0) && !Levels->HasMarkers(1));
	TestEqual(TEXT("it is not on the Dereth map"), Open.Map->GetPoiFeatureCount(8), DerethFeatures);
	const int32 Count = Open.Map->GetPersonalMarkerCount();
	Pointer.Click(EKeys::RightMouseButton, FVector2D(20.0, 20.0));
	const FAcUiMenuItem* OffFloor = Open.MenuEntry(TEXT("AddHere"));
	TestTrue(TEXT("off a floor, Add marker here is off, saying why"), OffFloor && !OffFloor->bEnabled &&
		OffFloor->DisabledReason.ToString() == TEXT("A marker goes on a floor."));
	TestEqual(TEXT("and nothing is placed"), Open.Map->GetPersonalMarkerCount(), Count);
	Open.Menu()->Close();

	Pointer.Click(EKeys::LeftMouseButton, FVector2D(600.0, 40.0));
	FAcMapMarkerRecord Edited;
	TestFalse(TEXT("a click on empty page lets go"), Open.Map->GetEditedPersonalMarker(Edited));
	Pointer.Click(EKeys::LeftMouseButton, FVector2D(320.0, 240.0));
	TestTrue(TEXT("a click on the marker selects it"), Open.Map->GetEditedPersonalMarker(Edited) && Edited.Id == Placed.Id);

	Pointer.Drag(FVector2D(320.0, 240.0), FVector2D(338.0, 240.0)); // 3 m east, still on the floor
	FAcMapMarkerRecord Moved;
	TestTrue(TEXT("a drag moves it"), Open.Map->GetPersonalMarker(Placed.Id, Moved) &&
		FMath::IsNearlyEqual(Moved.DungeonPosition.X, 8.0, 0.01) && Moved.DungeonCell == 0x100);
	Pointer.Drag(FVector2D(338.0, 240.0), FVector2D(600.0, 40.0)); // off every floor
	Open.Map->GetPersonalMarker(Placed.Id, Moved);
	TestTrue(TEXT("dropped off a floor, it stays"), FMath::IsNearlyEqual(Moved.DungeonPosition.X, 8.0, 0.01));

	// A marker's own menu offers Edit and Remove.
	Pointer.Click(EKeys::RightMouseButton, FVector2D(338.0, 240.0));
	TestTrue(TEXT("a right click on a marker offers Edit and Remove"), Open.MenuEntry(TEXT("EditMarker")) &&
		Open.MenuEntry(TEXT("RemoveMarker")) && !Open.MenuEntry(TEXT("CopyCoordinates")));
	Open.Menu()->Close();

	Surface->ShowLevel(1);
	AddHere(FVector2D(320.0, 240.0));
	FAcMapMarkerRecord Lower;
	TestTrue(TEXT("placed on the level shown"), Open.Map->GetEditedPersonalMarker(Lower) && Lower.DungeonCell == 0x101 &&
		FMath::IsNearlyEqual(Lower.DungeonPosition.Z, -6.0, 0.01));
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	TestTrue(TEXT("each level holding one is dotted"), Levels->HasMarkers(0) && Levels->HasMarkers(1));

	Pointer.Click(EKeys::RightMouseButton, FVector2D(600.0, 40.0));
	TestTrue(TEXT("anywhere on the page the menu offers Add marker where I stand"),
		Open.ChooseMenuEntry(TEXT("AddAtPlayer")));
	Open.Click(TEXT("MapMarkerSave"));
	FAcMapMarkerRecord Added;
	TestTrue(TEXT("which places one where the player stands"), Open.Map->GetEditedPersonalMarker(Added) &&
		Added.Id != Lower.Id && Added.IsInDungeon() && Added.DungeonCell == 0x100 &&
		FMath::IsNearlyEqual(Added.DungeonPosition.X, 5.0, 0.01));

	// The player moving to another dungeon (a portal) closes an Add dialog for the old one, adding nothing there.
	Pointer.Click(EKeys::RightMouseButton, FVector2D(320.0, 240.0));
	Open.ChooseMenuEntry(TEXT("AddHere"));
	TestTrue(TEXT("the Add dialog is open"), Open.Window->IsMarkerDialogOpen());
	const int32 BeforeMove = Open.Map->GetPersonalMarkerCount();
	FAcDungeonMapServiceTestAccess::Enter(*Service, MakeTwoLevelArea(0x01E4), FVector(5.0, 5.0, 0.0));
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	TestTrue(TEXT("another dungeon closes it, adding nothing"), !Open.Window->IsMarkerDialogOpen() &&
		Open.Map->GetPersonalMarkerCount() == BeforeMove);
	return true;
}

// #10473: coordinates clicked in chat while the player is in a dungeon show on Dereth, whether the Map just opened (it
// opens on the dungeon otherwise) or was open on the dungeon's page; the dungeon's tab stays one click away.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapPlaceMarkInDungeonTest, "Mattekar.UI.Map.PlaceMark.InDungeon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapPlaceMarkInDungeonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	const UWidget* DungeonView = Open.Find<UWidget>(TEXT("MapDungeonView"));
	if (!TestNotNull(TEXT("the dungeon page"), DungeonView))
	{
		return false;
	}
	FAcDungeonMapServiceTestAccess::Enter(*Open.Map->GetDungeonMaps(), MakeTwoLevelArea(), FVector(5.0, 5.0, 0.0));
	TestTrue(TEXT("a place is shown"), Open.Map->ShowPlace(82.5, -61.4));
	FAcUiModelTestAccess::SyncMapDungeon(*Open.Window);
	TestFalse(TEXT("the Map opened for it stays on Dereth"), DungeonView->IsVisible());
	Open.Window->ShowMapTab(true);
	TestTrue(TEXT("the dungeon's tab still shows it"), DungeonView->IsVisible());
	TestTrue(TEXT("another place is shown"), Open.Map->ShowPlace(12.0, 34.0));
	TestFalse(TEXT("and turns back to Dereth"), DungeonView->IsVisible());
	return true;
}

#endif
