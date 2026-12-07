#include "MattekarMapSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMapCoordinates.h"
#include "AcMapPoi.h"
#include "AcUiModelTestAccess.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// ADR 0026: the wiki's dungeon entrances and housing settlements (wiki_places_v1.json) load with the catalog, show from
// a town's scale in with their own symbols, and hide under their own filters.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapWikiPlacesTest,
	"Mattekar.UI.Map.WikiPlacesShowCloseIn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapWikiPlacesTest::RunTest(const FString&)
{
	const FString ScratchDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("WikiPlacesTests"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*ScratchDir, false, true);
	};
	UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
	UMattekarMapSubsystem* Map = NewObject<UMattekarMapSubsystem>(GameInstance);
	FAcUiModelTestAccess::PrepareMapSubsystem(*Map, ScratchDir);
	FString Error;
	if (!TestTrue(TEXT("the shipped catalog loads"), FAcUiModelTestAccess::LoadMapCanonicalPois(*Map, Error)))
	{
		AddError(Error);
		return false;
	}
	const FBox2D World(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0));
	const auto Find = [Map, &World](int32 Level, const TCHAR* Name)
	{
		TArray<FMattekarMapPoiFeature> Features;
		Map->QueryPoiFeatures(Level, World, Features);
		const FMattekarMapPoiFeature* Found = Features.FindByPredicate(
			[Name](const FMattekarMapPoiFeature& Feature) { return Feature.Name == Name; });
		return Found ? TOptional<FMattekarMapPoiFeature>(*Found) : TOptional<FMattekarMapPoiFeature>();
	};
	const TOptional<FMattekarMapPoiFeature> Redoubt = Find(0, TEXT("Holtburg Redoubt"));
	if (TestTrue(TEXT("a dungeon entrance shows close in"), Redoubt.IsSet()))
	{
		TestEqual(TEXT("as a dungeon"), Redoubt->Category, FString(TEXT("dungeon")));
		TestEqual(TEXT("with the dungeon symbol"), Redoubt->IconKey, FString(TEXT("dungeon")));
		FVector2D Expected;
		TestTrue(TEXT("its coordinates are on the map"), AcMapCoordinates::ToNormalized(34.4, 40.4, Expected));
		TestTrue(TEXT("where the wiki puts it (40.4N, 34.4E)"), Redoubt->Normalized.Equals(Expected, 1e-9));
	}
	const TOptional<FMattekarMapPoiFeature> Lilyglen = Find(0, TEXT("Lilyglen Cottages"));
	if (TestTrue(TEXT("a settlement shows close in"), Lilyglen.IsSet()))
	{
		TestEqual(TEXT("as a settlement"), Lilyglen->Category, FString(TEXT("settlement")));
		TestEqual(TEXT("saying what it has"), Lilyglen->Description, FString(TEXT("7 cottages.")));
	}
	const auto Dungeons = [Map, &World](int32 Level)
	{
		TArray<FMattekarMapPoiFeature> Features;
		Map->QueryPoiFeatures(Level, World, Features);
		return Features.FilterByPredicate([](const FMattekarMapPoiFeature& Feature)
		{
			return Feature.Category == TEXT("dungeon");
		}).Num();
	};
	// A town is never lost in a group of the places around it: Holtburg is its own location (so the Map names it) at
	// every level its dungeons and settlements show at too.
	for (int32 Level = 2; Level <= 6; ++Level)
	{
		const TOptional<FMattekarMapPoiFeature> Holtburg = Find(Level, TEXT("Holtburg"));
		TestTrue(*FString::Printf(TEXT("Holtburg stands alone at level %d"), Level), Holtburg.IsSet() && Holtburg->Count == 1);
	}
	TestTrue(TEXT("dungeons show from a town's scale in"), Dungeons(4) > 0);
	TestEqual(TEXT("and not further out"), Dungeons(5), 0);

	Map->SetPoiCategoryVisible(TEXT("dungeon"), false);
	TestFalse(TEXT("the Dungeons filter hides the dungeon"), Find(0, TEXT("Holtburg Redoubt")).IsSet());
	TestTrue(TEXT("and leaves the settlement"), Find(0, TEXT("Lilyglen Cottages")).IsSet());
	Map->SetPoiCategoryVisible(TEXT("settlement"), false);
	TestFalse(TEXT("the Settlements filter hides the settlement"), Find(0, TEXT("Lilyglen Cottages")).IsSet());
	Map->SetPoiCategoryVisible(TEXT("dungeon"), true);
	Map->SetPoiCategoryVisible(TEXT("settlement"), true);

	Map->SetPoiSearchText(TEXT("dungeons"));
	TestTrue(TEXT("searching \"dungeons\" finds them"), Find(0, TEXT("Holtburg Redoubt")).IsSet());
	TestFalse(TEXT("and not a settlement"), Find(0, TEXT("Lilyglen Cottages")).IsSet());
	Map->SetPoiSearchText(FString());
	return true;
}

// ADR 0026 section 6: a retired id stays reserved; a custom location saved under it does not bring it back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapRetiredIdsReservedTest,
	"Mattekar.UI.Map.RetiredIdsStayReserved",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapRetiredIdsReservedTest::RunTest(const FString&)
{
	FAcMapPoiRecord Kept;
	Kept.Id = TEXT("wiki:dungeon:holtburg_redoubt_2");
	Kept.Name = TEXT("Holtburg Redoubt");
	FAcMapPoiOverlayEntry Revived;
	Revived.Id = TEXT("wiki:dungeon:holtburg_redoubt");
	Revived.Record.Id = Revived.Id;
	Revived.Record.Name = TEXT("Old Redoubt");
	FAcMapPoiOverlayEntry Custom;
	Custom.Id = TEXT("user:landmark:my_place");
	Custom.Record.Id = Custom.Id;
	Custom.Record.Name = TEXT("My Place");
	const TSet<FString> Retired{TEXT("wiki:dungeon:holtburg_redoubt")};
	TArray<FAcMapPoiRecord> Effective;
	FAcMapPoiStore::ApplyOverlay({Kept}, {Revived, Custom}, Effective, &Retired);
	TArray<FString> Ids;
	for (const FAcMapPoiRecord& Record : Effective)
	{
		Ids.Add(Record.Id);
	}
	TestEqual(TEXT("the shipped place and the custom one, not the retired id"), FString::Join(Ids, TEXT(",")),
		FString(TEXT("user:landmark:my_place,wiki:dungeon:holtburg_redoubt_2")));
	return true;
}

#endif
