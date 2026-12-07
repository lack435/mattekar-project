#include "AcMapSymbolGrid.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarMapSubsystem.h"
#include "Misc/AutomationTest.h"

static FMattekarMapPoiFeature MakeGridFeature(const TCHAR* Id, const TCHAR* Category, const FVector2D& Normalized)
{
	FMattekarMapPoiFeature Feature;
	Feature.Id = Id;
	Feature.Category = Category;
	Feature.Normalized = Normalized;
	Feature.Count = 1;
	return Feature;
}

static const FMattekarMapPoiFeature* FindGridFeature(const TArray<FMattekarMapPoiFeature>& Features, const TCHAR* Id)
{
	return Features.FindByPredicate([Id](const FMattekarMapPoiFeature& Feature) { return Feature.Id == Id; });
}

// #4917: crowded symbols spread onto free cells near their places, the most important keeping its own; the grid eases
// off as the view closes in.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapSymbolGridTest,
	"Mattekar.UI.Map.SymbolGrid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapSymbolGridTest::RunTest(const FString&)
{
	// A 1000 px world in 10 px cells: a town, two vendors and a region's name on one spot (pixel 503, 503, in cell
	// 50, 50), and a landmark on its own.
	constexpr double WorldPixels = 1000.0;
	constexpr double Cell = 10.0;
	const FVector2D Spot(0.503, 0.503);
	TArray<FMattekarMapPoiFeature> Features = {
		MakeGridFeature(TEXT("vendor-a"), TEXT("vendor"), Spot),
		MakeGridFeature(TEXT("town"), TEXT("city"), Spot),
		MakeGridFeature(TEXT("vendor-b"), TEXT("vendor"), Spot),
		MakeGridFeature(TEXT("region"), TEXT("region"), Spot),
		MakeGridFeature(TEXT("alone"), TEXT("landmark"), FVector2D(0.2, 0.2)),
	};
	const double Largest = AcMapSymbolGrid::Place(Features, WorldPixels, Cell);

	const FMattekarMapPoiFeature* Town = FindGridFeature(Features, TEXT("town"));
	const FMattekarMapPoiFeature* VendorA = FindGridFeature(Features, TEXT("vendor-a"));
	const FMattekarMapPoiFeature* VendorB = FindGridFeature(Features, TEXT("vendor-b"));
	const FMattekarMapPoiFeature* Region = FindGridFeature(Features, TEXT("region"));
	const FMattekarMapPoiFeature* Alone = FindGridFeature(Features, TEXT("alone"));
	const auto Placed = [](const FMattekarMapPoiFeature& Feature) { return Feature.Normalized + Feature.GridOffset; };
	TestTrue(TEXT("the town keeps its own cell, snapped to the cell's centre"),
		Placed(*Town).Equals(FVector2D(0.505, 0.505), 1.0e-9));
	TestFalse(TEXT("the vendors do not pile on the town"), Placed(*VendorA).Equals(Placed(*Town), 1.0e-9));
	TestFalse(TEXT("nor on each other"), Placed(*VendorA).Equals(Placed(*VendorB), 1.0e-9));
	TestTrue(TEXT("a vendor moves only to a cell beside its place"),
		(Placed(*VendorA) - Spot).GetAbsMax() * WorldPixels <= 1.5 * Cell);
	TestTrue(TEXT("a region's name stays where it is"), Region->GridOffset.IsZero());
	TestTrue(TEXT("a lone symbol is only snapped to its own cell's centre"),
		Placed(*Alone).Equals(FVector2D(0.205, 0.205), 1.0e-9));
	double Expected = 0.0;
	for (const FMattekarMapPoiFeature& Feature : Features)
	{
		Expected = FMath::Max(Expected, Feature.GridOffset.Size());
	}
	TestEqual(TEXT("the largest offset is reported"), Largest, Expected);

	// The same places in another order lay out the same way.
	TArray<FMattekarMapPoiFeature> Reordered = {Features[4], Features[3], Features[2], Features[1], Features[0]};
	AcMapSymbolGrid::Place(Reordered, WorldPixels, Cell);
	for (const FMattekarMapPoiFeature& Feature : Features)
	{
		TestTrue(*FString::Printf(TEXT("%s lays out the same in any order"), *Feature.Id),
			FindGridFeature(Reordered, *Feature.Id)->GridOffset.Equals(Feature.GridOffset, 1.0e-12));
	}

	// Past the 25 cells within two of its own, a symbol stays where it is rather than wander further.
	TArray<FMattekarMapPoiFeature> Crowd;
	for (int32 Index = 0; Index < 26; ++Index)
	{
		Crowd.Add(MakeGridFeature(*FString::Printf(TEXT("vendor-%02d"), Index), TEXT("vendor"), Spot));
	}
	AcMapSymbolGrid::Place(Crowd, WorldPixels, Cell);
	TSet<FIntPoint> Cells;
	for (const FMattekarMapPoiFeature& Feature : Crowd)
	{
		const FVector2D Pixel = Placed(Feature) * WorldPixels;
		Cells.Add(FIntPoint(FMath::FloorToInt(Pixel.X / Cell), FMath::FloorToInt(Pixel.Y / Cell)));
	}
	TestEqual(TEXT("25 cells filled"), Cells.Num(), 25);
	TestTrue(TEXT("the last stays where it is"), FindGridFeature(Crowd, TEXT("vendor-25"))->GridOffset.IsZero());

	TestEqual(TEXT("the whole grid at zoom 0"), AcMapSymbolGrid::Strength(0.0), 1.0);
	TestEqual(TEXT("and further out"), AcMapSymbolGrid::Strength(4.0), 1.0);
	TestEqual(TEXT("half a step in, half of it"), AcMapSymbolGrid::Strength(-1.0), 0.5);
	TestEqual(TEXT("none at the closest zoom"), AcMapSymbolGrid::Strength(-2.0), 0.0);

	// The player's own marker stays exactly where they put it, and a town on the same spot makes room.
	FMattekarMapPoiFeature Marker = MakeGridFeature(TEXT("marker"), TEXT("personal_marker"), Spot);
	Marker.Origin = EAcMapPoiOrigin::Personal;
	TArray<FMattekarMapPoiFeature> WithMarker = {MakeGridFeature(TEXT("town"), TEXT("city"), Spot), Marker};
	AcMapSymbolGrid::Place(WithMarker, WorldPixels, Cell);
	TestTrue(TEXT("a marker is never moved"), FindGridFeature(WithMarker, TEXT("marker"))->GridOffset.IsZero());
	const FVector2D TownPixel = Placed(*FindGridFeature(WithMarker, TEXT("town"))) * WorldPixels;
	TestFalse(TEXT("the town leaves the marker's cell"),
		FMath::FloorToInt(TownPixel.X / Cell) == 50 && FMath::FloorToInt(TownPixel.Y / Cell) == 50);
	return true;
}

#endif
