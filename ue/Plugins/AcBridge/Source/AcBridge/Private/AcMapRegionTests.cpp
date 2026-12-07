#include "MattekarMapSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMapCoordinates.h"
#include "AcMapInteraction.h"
#include "AcMapPoi.h"
#include "AcMapSymbolGrid.h"
#include "AcMapWindowTestHelpers.h"
#include "AcUiModelTestAccess.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// #2569: the shipped catalog names Dereth's islands and regions as map labels: shown, ungrouped, at the
// zoomed-out levels and hidden once the map zooms in; searchable; off with the Regions filter.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapShippedCatalogRegionsTest,
	"Mattekar.UI.Map.ShippedCatalogRegionsShowAtOverview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapShippedCatalogRegionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString ScratchDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MapRegionTests"),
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
	const auto RegionsAt = [Map, &World](int32 Level)
	{
		TArray<FMattekarMapPoiFeature> Features;
		Map->QueryPoiFeatures(Level, World, Features);
		TMap<FString, FMattekarMapPoiFeature> Regions;
		for (const FMattekarMapPoiFeature& Feature : Features)
		{
			if (Feature.Category == TEXT("region"))
			{
				Regions.Add(Feature.Name, Feature);
			}
		}
		return Regions;
	};
	const TMap<FString, FMattekarMapPoiFeature> Overview = RegionsAt(6);
	TestEqual(TEXT("the islands and regions named at the overview"), Overview.Num(), 23);
	// The sign each coordinate takes (east and north are positive).
	struct FExpectedRegion
	{
		const TCHAR* Name = nullptr;
		double EastWestSign = 0.0;
		double NorthSouthSign = 0.0;
	};
	static const FExpectedRegion Expected[] =
	{
		{TEXT("Northern Osteth"), -1.0, 1.0},
		{TEXT("Southern Osteth"), 1.0, -1.0},
		{TEXT("Direlands"), -1.0, -1.0},
		{TEXT("Inner Sea"), -1.0, -1.0},
		{TEXT("A'mun Desert"), 1.0, -1.0},
		{TEXT("Halaetan Isles"), -1.0, 1.0},
		{TEXT("Vesayen Isles"), 1.0, -1.0},
		{TEXT("Lost Wish Mountain Range"), 1.0, 1.0},
		// #2592: the islands retail names only as landmarks (pins from level 5 in) are named out here too.
		{TEXT("Singularity Caul"), -1.0, -1.0},
		{TEXT("Aerlinthe"), 1.0, 1.0},
		{TEXT("Ulgrim's Island"), -1.0, -1.0},
	};
	for (const FExpectedRegion& Region : Expected)
	{
		const FMattekarMapPoiFeature* Found = Overview.Find(Region.Name);
		if (!TestNotNull(*FString::Printf(TEXT("%s is named at the overview"), Region.Name), Found))
		{
			continue;
		}
		TestEqual(*FString::Printf(TEXT("%s is a label of its own, never grouped"), Region.Name), Found->Count, 1);
		double EastWest = 0.0;
		double NorthSouth = 0.0;
		TestTrue(*FString::Printf(TEXT("%s is on the map"), Region.Name),
			AcMapCoordinates::FromNormalized(Found->Normalized, EastWest, NorthSouth));
		TestTrue(*FString::Printf(TEXT("%s lies on its side of the map (%.1f, %.1f)"), Region.Name, EastWest, NorthSouth),
			EastWest * Region.EastWestSign > 0.0 && NorthSouth * Region.NorthSouthSign > 0.0);
	}
	// Further out only the large names stay, so they do not pile on one another; the whole-world
	// thumbnail names nothing.
	const TMap<FString, FMattekarMapPoiFeature> Further = RegionsAt(7);
	TestEqual(TEXT("further out, only the large names stay"), Further.Num(), 14);
	TestTrue(TEXT("Singularity Caul stays further out"), Further.Contains(TEXT("Singularity Caul")));
	TestTrue(TEXT("Southern Osteth stays further out"), Further.Contains(TEXT("Southern Osteth")));
	TestFalse(TEXT("Tiofor Woods gives way further out"), Further.Contains(TEXT("Tiofor Woods")));
	TestEqual(TEXT("the whole-world thumbnail names no region"), RegionsAt(8).Num(), 0);
	if (const FMattekarMapPoiFeature* Desert = Overview.Find(TEXT("A'mun Desert")))
	{
		// A pin beside a region's name wins the symbol hit test; the name itself is hit by its text.
		FMattekarMapPoiFeature Hit;
		const bool bHit = Map->FindPoiFeatureAt(6, Desert->Normalized, 0.05, /*GridStrength*/ 0.0,
			/*PixelNormalized*/ 0.0, Hit);
		TestTrue(TEXT("a town near A'mun Desert's name is under the pointer"), bHit);
		TestNotEqual(TEXT("the symbol hit test never returns the region"), Hit.Category, FString(TEXT("region")));
	}
	const TMap<FString, FMattekarMapPoiFeature> Closer = RegionsAt(5);
	TestEqual(TEXT("one level in, Obsidian Plains gives way to its landmark and Yushad Ridge appears"), Closer.Num(), 20);
	TestFalse(TEXT("the Obsidian Plains region is hidden where its landmark shows"), Closer.Contains(TEXT("Obsidian Plains")));
	TestTrue(TEXT("Yushad Ridge is named one level in"), Closer.Contains(TEXT("Yushad Ridge")));
	// An island's label and its landmark never draw at the same level: the label out to 6, the landmark from 5 in.
	const auto DrawsLandmark = [Map, &World](int32 Level, const TCHAR* Name)
	{
		TArray<FMattekarMapPoiFeature> Features;
		Map->QueryPoiFeatures(Level, World, Features);
		return Features.ContainsByPredicate([Name](const FMattekarMapPoiFeature& Feature)
		{
			return Feature.Category == TEXT("landmark") && Feature.Name == Name;
		});
	};
	static const TCHAR* const Islands[][2] =
	{
		{TEXT("Singularity Caul"), TEXT("Singularity Caul Island")},
		{TEXT("Aerlinthe"), TEXT("Aerlinthe Island")},
		{TEXT("Ulgrim's Island"), TEXT("Ulgrim's Island")},
	};
	for (const TCHAR* const* Island : Islands)
	{
		TestFalse(*FString::Printf(TEXT("%s's label gives way to its landmark at 5"), Island[0]), Closer.Contains(Island[0]));
		TestFalse(*FString::Printf(TEXT("%s's landmark is not drawn at 6"), Island[1]), DrawsLandmark(6, Island[1]));
	}
	TestEqual(TEXT("zoomed in, no region is named"), RegionsAt(4).Num(), 0);
	TestEqual(TEXT("at the closest level, no region is named"), RegionsAt(0).Num(), 0);

	Map->SetPoiSearchText(TEXT("Osteth"));
	TArray<FString> OstethNames;
	RegionsAt(6).GetKeys(OstethNames);
	OstethNames.Sort();
	TestEqual(TEXT("searching Osteth finds its three regions"), FString::Join(OstethNames, TEXT(", ")),
		FString(TEXT("Middle Osteth, Northern Osteth, Southern Osteth")));
	Map->SetPoiSearchText(TEXT("regions"));
	TestEqual(TEXT("searching the category's word finds the regions"), RegionsAt(6).Num(), 23);
	Map->SetPoiSearchText(FString());

	Map->SetPoiCategoryVisible(TEXT("region"), false);
	TestEqual(TEXT("the Regions filter hides them"), RegionsAt(6).Num(), 0);
	Map->SetPoiCategoryVisible(TEXT("region"), true);

	// The zoom range a record carries is checked when it is read: a region cannot hide below where it shows.
	const auto Parses = [](const FString& Levels)
	{
		const FString Document = FString::Printf(TEXT("{\"schema\":1,\"records\":[{\"id\":\"user:region:test\",")
			TEXT("\"category\":\"region\",\"name\":\"Test\",\"icon\":\"region\",\"east_west\":1.0,")
			TEXT("\"north_south\":1.0,%s}]}"), *Levels);
		FTCHARToUTF8 Utf8(*Document);
		TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		TArray<FAcMapPoiOverlayEntry> Entries;
		TSet<FString> Retired;
		FString ParseError;
		return FAcMapPoiStore::ParseDocumentBytes(Bytes, true, Entries, Retired, ParseError);
	};
	TestTrue(TEXT("a region shown from level 5 out reads"),
		Parses(TEXT("\"maximum_visible_level\":8,\"minimum_visible_level\":5")));
	TestFalse(TEXT("a minimum above the maximum is refused"),
		Parses(TEXT("\"maximum_visible_level\":5,\"minimum_visible_level\":6")));
	TestFalse(TEXT("a fractional minimum is refused"),
		Parses(TEXT("\"minimum_visible_level\":5.5")));
	return true;
}

// #2592: a region's name is a way in, not a location. A click on it (through the surface's real pointer
// handlers) flies to the region and zooms in to the closest overview, even with "Zoom in when I click a
// location" off, and leaves nothing selected: no highlight and no details line. A town still selects.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapRegionClickZoomsWithoutSelectingTest,
	"Mattekar.UI.Map.RegionClickZoomsWithoutSelecting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapRegionClickZoomsWithoutSelectingTest::RunTest(const FString& Parameters)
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
	FString Error;
	if (!TestTrue(TEXT("the shipped catalog loads"), FAcUiModelTestAccess::LoadMapCanonicalPois(*Open.Map, Error)))
	{
		AddError(Error);
		return false;
	}
	UAcMapSurface* Surface = Open.Find<UAcMapSurface>(TEXT("MapSurface"));
	if (!TestNotNull(TEXT("the surface is built"), Surface))
	{
		return false;
	}
	UAcMapModel& Model = Open.Model();
	const FBox2D World(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0));
	const auto FindAt = [&Open, &World](int32 Level, const FString& Category, const FString& Name)
	{
		TArray<FMattekarMapPoiFeature> Features;
		Open.Map->QueryPoiFeatures(Level, World, Features);
		const FMattekarMapPoiFeature* Found = Features.FindByPredicate([&Category, &Name](const FMattekarMapPoiFeature& Feature)
		{
			return Feature.Category == Category && Feature.Name == Name;
		});
		return Found != nullptr ? *Found : FMattekarMapPoiFeature();
	};
	// The view centred on Feature at Zoom, then a click at the centre of the surface.
	const auto ClickCentreOf = [&](const FMattekarMapPoiFeature& Feature, int32 Zoom)
	{
		Open.Map->ClearPoiSelection();
		Open.Map->ConsumeMapFlyTo();
		Model.SetFollowPlayer(false);
		Model.SetZoomLevel(Zoom);
		Model.SetCenterNormalized(Feature.Normalized);
		const FSurfacePointer Pointer(*Surface);
		Pointer.Click(EKeys::LeftMouseButton, FVector2D(320.0, 240.0));
		Surface->ResetPointerGesture();
	};

	for (const bool bClickZoomsIn : {true, false})
	{
		Open.Map->SetClickZoomEnabled(bClickZoomsIn);
		const FMattekarMapPoiFeature Caul = FindAt(6, TEXT("region"), TEXT("Singularity Caul"));
		if (!TestFalse(TEXT("Singularity Caul is named at level 6"), Caul.Id.IsEmpty()))
		{
			return false;
		}
		const FString Option = bClickZoomsIn ? TEXT("option on") : TEXT("option off");
		ClickCentreOf(Caul, 6);
		TestEqual(*(Option + TEXT(": a click on a region's name zooms in to level 4")), Model.GetZoomLevel(), 4);
		TestTrue(*(Option + TEXT(": onto the region")), Model.GetCenterNormalized().Equals(Caul.Normalized, 1.0e-9));
		TestTrue(*(Option + TEXT(": flying there")), Open.Map->IsMapFlyToPending());
		TestFalse(*(Option + TEXT(": the region is not pinned")), Open.Map->IsPoiPinned(Caul.Id));
		TestFalse(*(Option + TEXT(": nor focused")), Open.Map->IsPoiFocused(Caul.Id));
		TestEqual(*(Option + TEXT(": and no details are left behind")), Open.Map->GetPoiDetails(), FString());
	}
	Open.Map->SetClickZoomEnabled(true);

	// The view flies off under a still pointer: what it lands on (here Ulgrim's Island's landmark, on the
	// label's spot) is not hovered, so no details show, until the pointer moves.
	const FMattekarMapPoiFeature Ulgrim = FindAt(6, TEXT("region"), TEXT("Ulgrim's Island"));
	if (!TestFalse(TEXT("Ulgrim's Island is named at level 6"), Ulgrim.Id.IsEmpty()))
	{
		return false;
	}
	const FSurfacePointer Frames(*Surface);
	Model.SetZoomLevel(6);
	Model.SetCenterNormalized(Ulgrim.Normalized);
	Frames.Tick(0.0f);
	ClickCentreOf(Ulgrim, 6);
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		Frames.Tick(1.0f / 30.0f);
	}
	TestFalse(TEXT("the fly has landed"), Open.Map->IsMapFlyToPending());
	TestEqual(TEXT("landed at level 4"), Model.GetZoomLevel(), 4);
	TestEqual(TEXT("landing under the still pointer, nothing is hovered and no details show"),
		Open.Map->GetPoiDetails(), FString());
	// The landmark is drawn where the symbol grid puts it (its own cell's centre at this level), a little off its place.
	TArray<FMattekarMapPoiFeature> Landed;
	Open.Map->QueryPoiFeatures(4, World, Landed);
	const FMattekarMapPoiFeature* Landmark = Landed.FindByPredicate([](const FMattekarMapPoiFeature& Feature)
	{
		return Feature.Category != TEXT("region") && Feature.Name == TEXT("Ulgrim's Island");
	});
	if (!TestNotNull(TEXT("Ulgrim's Island's landmark is drawn at level 4"), Landmark))
	{
		return false;
	}
	const double WorldPixels = AcMapInteraction::WorldPixelsForZoom(4);
	const FVector2D Drawn = Landmark->Normalized + Landmark->GridOffset * AcMapSymbolGrid::Strength(4.0) -
		Model.GetCenterNormalized();
	Frames.Move(FVector2D(320.0, 240.0) + FVector2D(Drawn.X, -Drawn.Y) * WorldPixels + FVector2D(2.0, 0.0));
	TestTrue(TEXT("once the pointer moves, the landmark under it hovers again"),
		Open.Map->GetPoiDetails().StartsWith(TEXT("Ulgrim's Island - ")));

	// A pinned town lets go when a region's name is clicked.
	const FMattekarMapPoiFeature Town = FindAt(0, TEXT("city"), TEXT("Holtburg"));
	if (!TestFalse(TEXT("Holtburg is drawn at level 0"), Town.Id.IsEmpty()))
	{
		return false;
	}
	ClickCentreOf(Town, 0);
	TestTrue(TEXT("a click on a town still pins it"), Open.Map->IsPoiPinned(Town.Id));
	TestTrue(TEXT("and its details show"), Open.Map->GetPoiDetails().StartsWith(TEXT("Holtburg - ")));
	const FMattekarMapPoiFeature Desert = FindAt(6, TEXT("region"), TEXT("A'mun Desert"));
	Model.SetZoomLevel(4);
	Open.Map->ActivatePoiFeature(Desert);
	TestFalse(TEXT("a region's name lets go of the pinned town"), Open.Map->IsPoiPinned(Town.Id));
	TestEqual(TEXT("from level 4 a region's name steps one level in"), Model.GetZoomLevel(), 3);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
