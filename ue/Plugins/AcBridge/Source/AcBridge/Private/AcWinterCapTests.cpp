#include "Util/AcWinterCap.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// ADR 0062 / #7914: the winter cap affinity a static exterior's placement samples at stream-in.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterCapTerrainAffinityTest,
	"Mattekar.Seasons.WinterCaps.TerrainAffinity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterCapTerrainAffinityTest::RunTest(const FString&)
{
	constexpr uint8 Grassland = 1;
	constexpr uint8 PackedDirt = 7;
	constexpr uint8 SandYellow = 10;
	TestEqual(TEXT("grass under a grass overlay is full"), AcWinterCap::TerrainAffinity(Grassland, Grassland, 0.4f), 1.0f);
	TestEqual(TEXT("sand stays bare"), AcWinterCap::TerrainAffinity(SandYellow, SandYellow, 0.0f), 0.0f);
	TestEqual(TEXT("dirt takes a broken cap"), AcWinterCap::TerrainAffinity(PackedDirt, PackedDirt, 0.0f), 0.5f);
	TestEqual(TEXT("the overlay weight blends the two types"),
		AcWinterCap::TerrainAffinity(Grassland, SandYellow, 0.25f), 0.75f);
	TestEqual(TEXT("an out-of-range overlay weight clamps"), AcWinterCap::TerrainAffinity(Grassland, SandYellow, 2.0f), 0.0f);
	TestEqual(TEXT("a type outside the Region's 32 is bare"), AcWinterCap::TerrainAffinity(200, 200, 0.0f), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterCapCoverageExposureTest,
	"Mattekar.Seasons.WinterCaps.CoverageExposure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterCapCoverageExposureTest::RunTest(const FString&)
{
	// Heights quantize RoofBaseM + byte/255 * RoofRangeM: base 100 m, range 25.5 m -> 0.1 m per step.
	constexpr float BaseM = 100.0f;
	constexpr float RangeM = 25.5f;
	const uint8 LowerRoofAt105[4] = {255, 50, 0, 0};
	TestEqual(TEXT("a point under a roof is sheltered"),
		AcWinterCap::CoverageExposure(LowerRoofAt105, BaseM, RangeM, true, 103.0f), 0.0f);
	TestEqual(TEXT("an object topping its own roof proxy is open"),
		AcWinterCap::CoverageExposure(LowerRoofAt105, BaseM, RangeM, true, 105.0f), 1.0f);
	TestEqual(TEXT("within 5 cm of the roof is open"),
		AcWinterCap::CoverageExposure(LowerRoofAt105, BaseM, RangeM, true, 104.97f), 1.0f);
	const uint8 UpperRoofAt110[4] = {255, 50, 255, 100};
	TestEqual(TEXT("an upper roof shelters a point above the lower one"),
		AcWinterCap::CoverageExposure(UpperRoofAt110, BaseM, RangeM, true, 107.0f), 0.0f);
	// A narrow prop interrupts a broad roof. Only the overlap is narrow in the upper layer.
	const uint8 StackUnderPorch[4] = {255, 10, 112, 47};
	TestEqual(TEXT("the roof shelters the lid at the lower proxy height"),
		AcWinterCap::CoverageExposure(StackUnderPorch, BaseM, RangeM, true, 101.0f), 0.0f);
	TestEqual(TEXT("the same roof shelters a second barrel on the first"),
		AcWinterCap::CoverageExposure(StackUnderPorch, BaseM, RangeM, true, 102.0f), 0.0f);
	TestEqual(TEXT("the porch roof itself still takes snow"),
		AcWinterCap::CoverageExposure(StackUnderPorch, BaseM, RangeM, true, 104.7f), 1.0f);
	const uint8 StackInOpen[4] = {255, 10, 89, 20};
	TestEqual(TEXT("a stack open to the sky still takes snow on top"),
		AcWinterCap::CoverageExposure(StackInOpen, BaseM, RangeM, true, 102.0f), 1.0f);
	const uint8 DeckEdge[4] = {147, 10, 128, 47};
	const float DeckExposure = AcWinterCap::CoverageExposure(DeckEdge, BaseM, RangeM, true, 102.0f);
	TestTrue(TEXT("partial overhead at the drip line stays partial"), DeckExposure > 0.0f && DeckExposure < 1.0f);
	const uint8 OutsideFootprint[4] = {0, 50, 0, 100};
	TestEqual(TEXT("outside every roof footprint is open"),
		AcWinterCap::CoverageExposure(OutsideFootprint, BaseM, RangeM, true, 101.0f), 1.0f);
	const uint8 Edge[4] = {128, 50, 0, 0};
	const float EdgeExposure = AcWinterCap::CoverageExposure(Edge, BaseM, RangeM, true, 101.0f);
	TestTrue(TEXT("a roof edge shelters partly"), EdgeExposure > 0.0f && EdgeExposure < 1.0f);
	TestEqual(TEXT("without baked heights the texel cannot shelter"),
		AcWinterCap::CoverageExposure(LowerRoofAt105, BaseM, RangeM, false, 103.0f), 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterCapResolveAffinityTest,
	"Mattekar.Seasons.WinterCaps.ResolveAffinity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterCapResolveAffinityTest::RunTest(const FString&)
{
	// Normal temperate, alpine and mild southern snowy towns keep their roof caps.
	TestEqual(TEXT("temperate grass keeps full cap"), AcWinterCap::ResolveAffinity(1.0f, 1.0f, 0.0f), 1.0f);
	TestEqual(TEXT("alpine load clamps to one"), AcWinterCap::ResolveAffinity(1.32f, 1.0f, 0.0f), 1.0f);
	TestEqual(TEXT("mild southern dirt (Shoushi) stays above the roof floor"),
		AcWinterCap::ResolveAffinity(0.26f, 1.0f, 0.0f), 0.26f);

	// Arid-edge and warm-sheltered locations (#8309) keep roofs and tents bare over bare ground.
	TestEqual(TEXT("arid-edge sub-threshold load stays bare"),
		AcWinterCap::ResolveAffinity(0.14f, 1.0f, 0.0f), 0.0f);
	TestEqual(TEXT("climate-sheltered placement at ShelteredAt stays bare"),
		AcWinterCap::ResolveAffinity(0.45f, 1.0f, AcWinterShelter::ShelteredAt), 0.0f);
	TestEqual(TEXT("strongly arid-sheltered placement (Al-Jalima) stays bare"),
		AcWinterCap::ResolveAffinity(0.12f, 1.0f, 0.80f), 0.0f);
	TestEqual(TEXT("partially sky-sheltered drop below floor stays bare"),
		AcWinterCap::ResolveAffinity(0.40f, 0.50f, 0.0f), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterCapWallLoadTest,
	"Mattekar.Seasons.WinterCaps.WallLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterCapWallLoadTest::RunTest(const FString&)
{
	// A camp's wall ring on the edge of moss, which takes no snow: the snow begins at 144 m east.
	const auto Cover = [](const FVector& At) { return At.X >= 144.0 ? 0.8f : 0.0f; };
	TestEqual(TEXT("a section centred on the bare side reaches the snow"),
		AcWinterCap::WallLoad(Cover, FVector(132.0, 108.0, 120.0)), 0.8f);
	TestEqual(TEXT("as its neighbour on the snowy side does"),
		AcWinterCap::WallLoad(Cover, FVector(156.0, 108.0, 120.0)), 0.8f);
	TestEqual(TEXT("a wall away from the snow stays bare"),
		AcWinterCap::WallLoad(Cover, FVector(60.0, 108.0, 120.0)), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterCapStreetCoverTest,
	"Mattekar.Seasons.WinterCaps.StreetCover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterCapStreetCoverTest::RunTest(const FString&)
{
	// Mild-band grass outlier surrounded by a packed-dirt town square (Dryreach smithy) matches its street.
	const float DirtSquare[8] = {0.5f, 0.5f, 0.5f, 0.5f, 0.85f, 0.85f, 1.0f, 1.0f};
	TestEqual(TEXT("mild grass outlier in a dirt square drops to street cover"),
		AcWinterCap::ResolveStreetCover(1.0f, 0.53f, DirtSquare), 0.5f);

	// Full-winter roofs (>= 0.60) and bare roofs (< 0.22) stay untouched even next to dirt or water.
	const float WaterAndDirt[8] = {0.0f, 0.0f, 0.0f, 0.5f, 0.5f, 0.5f, 0.5f, 1.0f};
	TestEqual(TEXT("full-winter roof keeps its own cover"),
		AcWinterCap::ResolveStreetCover(1.0f, 0.85f, WaterAndDirt), 1.0f);
	TestEqual(TEXT("bare roof stays bare"),
		AcWinterCap::ResolveStreetCover(0.0f, 0.0f, DirtSquare), 0.0f);

	// Water, barren rock and cliff neighbors (< 0.45) are ignored so snowy towns beside rivers or cliffs stay snowy.
	const float CliffSide[8] = {0.0f, 0.0f, 0.0f, 0.15f, 0.20f, 1.0f, 1.0f, 1.0f};
	TestEqual(TEXT("mild roof beside water or cliff ignores non-snow neighbors"),
		AcWinterCap::ResolveStreetCover(1.0f, 0.52f, CliffSide), 1.0f);
	return true;
}

#endif
