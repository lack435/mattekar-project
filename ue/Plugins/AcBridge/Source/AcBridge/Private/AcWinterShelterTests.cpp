// #8155: Winter's climate shelter (AcWinterShelter.h): warm regions take no Winter snow, with a smooth edge.

#include "HAL/Platform.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcFarTerrainMesh.h"
#include "AcMusicNamedRegionTable.h"
#include "AcSeasonCover.ush"
#include "AcSeasonDomain.h"
#include "Util/AcWinterCap.h"
#include "Util/AcWinterShelter.h"

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterShelterFieldTest,
	"Mattekar.Seasons.WinterShelter.Field",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterShelterFieldTest::RunTest(const FString&)
{
	using namespace AcWinterShelter;
	// A synthetic world: a warm island over x, y 100..110 in open sea; a temperate islet two blocks off its east coast
	// at x = 113; the temperate mainland from x = 130.
	const auto Ground = [](int32 X, int32 Y)
	{
		if (X >= 100 && X <= 110 && Y >= 100 && Y <= 110)
		{
			return FBlockClimate{1.0f, 1.0f};
		}
		if ((X == 113 && Y == 105) || X >= 130)
		{
			return FBlockClimate{0.0f, 1.0f};
		}
		return FBlockClimate{};
	};
	const auto Block = [&Ground](int32 X, int32 Y) { return BlockValue(X, Y, Ground); };
	TestEqual(TEXT("the warm island's interior is sheltered"), Block(105, 105), 1.0f);
	TestEqual(TEXT("so is its coast: the sea is neutral"), Block(110, 100), 1.0f);
	TestEqual(TEXT("the mainland is not"), Block(135, 105), 0.0f);
	TestEqual(TEXT("open sea far from land reads 0"), Block(120, 50), 0.0f);
	const float Islet = Block(113, 105);
	TestTrue(TEXT("the islet beside the warm island blends between the two"), Islet > 0.0f && Islet < 1.0f);

	// Where a warm region meets temperate land on one landmass (warm west of x = 50), the shelter ramps over several
	// landblocks instead of cutting at the region's edge.
	const auto Shore = [](int32 X, int32) { return FBlockClimate{X < 50 ? 1.0f : 0.0f, 1.0f}; };
	const auto Edge = [&Shore](int32 X) { return BlockValue(X, 0, Shore); };
	TestEqual(TEXT("well inside the warm region it is full"), Edge(46), 1.0f);
	TestEqual(TEXT("well outside it is none"), Edge(53), 0.0f);
	float Steepest = 0.0f;
	for (int32 X = 44; X < 56; ++X)
	{
		Steepest = FMath::Max(Steepest, FMath::Abs(Edge(X + 1) - Edge(X)));
	}
	// A region-edge cut would step the whole way (1) in one landblock; the corner lattice then blends each step bilinearly.
	TestTrue(TEXT("no landblock step takes most of the shelter"), Steepest < 0.6f);
	TestTrue(TEXT("the edge itself is a blend"), Edge(49) > 0.5f && Edge(49) < 1.0f && Edge(50) < 0.5f && Edge(50) > 0.0f);

	TestEqual(TEXT("full shelter takes all of Winter's cover"), Apply(0.8f, 1.0f), 0.0f);
	TestEqual(TEXT("no shelter keeps it"), Apply(0.8f, 0.0f), 0.8f);
	TestEqual(TEXT("half shelter halves it"), Apply(0.8f, 0.5f), 0.4f);

	// #8138: the desert shelters a place as a warm region does, and the larger term wins, so a desert's edge eases in.
	TestEqual(TEXT("a temperate place keeps its Winter"), Combine(0.0f, 0.0f), 0.0f);
	TestEqual(TEXT("a desert town keeps no Winter snow"), Combine(0.0f, 1.0f), 1.0f);
	TestEqual(TEXT("a warm island with no sand keeps none either"), Combine(1.0f, 0.0f), 1.0f);
	TestEqual(TEXT("a desert's edge shelters part way"), Combine(0.2f, 0.6f), 0.6f);

	// The far tiles take the same shelter: grassland there carries Winter cover only where it is not sheltered.
	using namespace AcFarTerrainMesh;
	const auto Grass = [](uint32, int32, int32, float& OutHeightCm, uint8& OutType)
	{
		OutHeightCm = 2000.0f;
		OutType = 1;
		return true;
	};
	const auto Cover = [](uint8 Type) { return AcSeasonWinterCover(Type); };
	const auto None = [](double, double) { return 0.0f; };
	const auto Full = [](double, double) { return 1.0f; };
	FTileMesh Open;
	FTileMesh Sheltered;
	FTileMesh Arid;
	BuildTile(10, 22, 1ull, FBlockRect{}, Grass, Cover, None, None, Open);
	BuildTile(10, 22, 1ull, FBlockRect{}, Grass, Cover, None, Full, Sheltered);
	BuildTile(10, 22, 1ull, FBlockRect{}, Grass, Cover, Full, None, Arid);
	if (TestTrue(TEXT("the tiles build"), !Open.Colors.IsEmpty() && Open.Colors.Num() == Sheltered.Colors.Num() &&
		Open.Colors.Num() == Arid.Colors.Num()))
	{
		TestTrue(TEXT("open grassland carries Winter cover"), Open.Colors[0].A > 0.0f);
		TestEqual(TEXT("sheltered grassland carries none"), Sheltered.Colors[0].A, 0.0f);
		TestTrue(TEXT("open grassland takes the Autumn tint"), Open.AutumnMeadow[0].X > 0.0);
		// #8576: warm shelter (a palm coast such as Ariake) holds back only Winter. Autumn follows Spring's climate.
		TestEqual(TEXT("a warm meadow turns in Autumn as it greens in Spring"),
			Sheltered.AutumnMeadow[0].X, Open.AutumnMeadow[0].X);
		TestEqual(TEXT("the shelter leaves Spring growth intact"), Sheltered.SpringMeadow[0].X, Open.SpringMeadow[0].X);
		// #8577: desert grass yellows too (ADR 0062), less than a temperate meadow.
		TestTrue(TEXT("desert grassland takes a partial Autumn turn"),
			Arid.AutumnMeadow[0].X > 0.0 && Arid.AutumnMeadow[0].X < Open.AutumnMeadow[0].X);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterShelterRegionsTest,
	"Mattekar.Seasons.WinterShelter.Regions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterShelterRegionsTest::RunTest(const FString&)
{
	FAcMusicNamedRegionTable Table;
	FString Error;
	if (!TestTrue(TEXT("the shipped named-region table loads"), Table.LoadShipped(Error)))
	{
		AddError(Error);
		return false;
	}
	const auto IsWarm = [&Table](uint32 Landblock) { return AcWinterShelter::IsTropicalIsland(Table.Find(Landblock)); };
	// The two places from the Winter review (#8155), and Freebooter Isle in the Vesayen chain.
	TestTrue(TEXT("Aphus Lassel, 0xEA77, is warm"), IsWarm(0xEA77));
	TestTrue(TEXT("the Vesayen Isles, 0xF61E, are warm"), IsWarm(0xF61E));
	TestTrue(TEXT("Freebooter Isle, 0xF732, is warm"), IsWarm(0xF732));
	TestTrue(TEXT("Vissidal's reef stays tropical"), IsWarm(0xD4DE));
	TestTrue(TEXT("Dark Isle's shore stays tropical"), IsWarm(0xC6EA));
	TestFalse(TEXT("The block south of the Dark Isle shore stays outside"), IsWarm(0xC6E9));
	// Check every mapped Dark Isle location through the climate gate, including the outer islets.
	for (uint32 Word = 0; Word <= 0xffff; ++Word)
	{
		if (Table.Find(Word) == EAcMusicNamedRegion::DarkIsle && !UAcSeasonDomain::IsClimateProtectedLandblock(Word))
		{
			AddError(FString::Printf(TEXT("Dark Isle block 0x%04X admitted seasonal snow"), Word));
		}
	}
	TestFalse(TEXT("Holtburg, 0xA9B4, keeps its Winter"), IsWarm(0xA9B4));
	TestFalse(TEXT("the Halaetan Isles keep their snow"),
		AcWinterShelter::IsTropicalIsland(EAcMusicNamedRegion::HalaetanIsles));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterShelterSnowlessCanyonTest,
	"Mattekar.Seasons.WinterShelter.SnowlessCanyon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterShelterSnowlessCanyonTest::RunTest(const FString&)
{
	using namespace AcWinterShelter;
	FAcMusicNamedRegionTable Table;
	FString Error;
	if (!TestTrue(TEXT("the shipped named-region table loads"), Table.LoadShipped(Error)))
	{
		AddError(Error);
		return false;
	}
	// #8907: Fort Tethana's bare rock (type 0), under the Remastered canyon whose ground stays dry in Winter, against
	// the same rock at Holtburg. Each block's window is its own region's ground.
	TArray<uint16> Rock;
	Rock.Init(0, 81);
	const auto ShelterIn = [&Rock](EAcMusicNamedRegion Region)
	{
		return BlockValue(0, 0, [&Rock, Region](int32, int32) { return CountBlock(Rock, 9, Region); });
	};
	const EAcMusicNamedRegion Tethana = Table.Find(0x2581);
	TestTrue(TEXT("Fort Tethana, 0x2581, is in the Northern Direlands"), Tethana == EAcMusicNamedRegion::NorthernDirelands);
	TestEqual(TEXT("the canyon's ground is sheltered from Winter"), ShelterIn(Tethana), 1.0f);
	const float Holtburg = ShelterIn(Table.Find(0xA9B4));
	TestEqual(TEXT("Holtburg's ground is not"), Holtburg, 0.0f);

	// The gate every roof cap, wall top and roof snow slab passes (AcWinterCap::ResolveAffinity), at the load the same
	// rock carries at Fort Tethana's height in full Winter.
	constexpr float RockLoad = 0.528f;
	TestEqual(TEXT("a roof in the canyon takes no Winter snow"),
		AcWinterCap::ResolveAffinity(Apply(RockLoad, ShelterIn(Tethana)), 1.0f, ShelterIn(Tethana)), 0.0f);
	TestEqual(TEXT("a roof at Holtburg keeps its snow"),
		AcWinterCap::ResolveAffinity(Apply(RockLoad, Holtburg), 1.0f, Holtburg), RockLoad);
	TestFalse(TEXT("the Halaetan Isles keep their snow"), IsSnowlessRegion(EAcMusicNamedRegion::HalaetanIsles));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterShelterPalmBiomeTest,
	"Mattekar.Seasons.WinterShelter.PalmBiome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterShelterPalmBiomeTest::RunTest(const FString&)
{
	using namespace AcWinterShelter;
	const auto MakeWord = [](uint8 Type, uint8 Slot) -> uint16
	{
		return static_cast<uint16>((static_cast<uint16>(Slot) << 11) | (static_cast<uint16>(Type) << 2));
	};

	// The same ground code under an upland broadleaf and a swamp tree.
	TArray<uint16> Island;
	Island.Init(MakeWord(14, 2), 81);
	constexpr EAcMusicNamedRegion Marae = EAcMusicNamedRegion::MaraeLassel;
	TestEqual(TEXT("Marae meadow takes seasons"), CountBlock(Island, 9, Marae).WarmLand, 0.0f);
	TestEqual(TEXT("the same ground on Aphus stays sheltered"),
		CountBlock(Island, 9, EAcMusicNamedRegion::AphusLassel).WarmLand, 1.0f);
	Island[0] = MakeWord(14, 30);
	Island[1] = MakeWord(28, 3);
	Island[2] = MakeWord(29, 12);
	TestEqual(TEXT("swamp and jungle count as warm, firs stay temperate"),
		CountBlock(Island, 9, Marae).GroveLand, 2.0f / 64.0f);
	TestEqual(TEXT("the island rule stays local"), CountBlock(Island, 9, EAcMusicNamedRegion::None).WarmLand, 0.0f);

	const FLinearColor Boundary(0.25f, 0.85f, 0.35f, 0.95f);
	TestEqual(TEXT("west meadow takes flowers and leaf beds despite a sheltered centre"),
		MaraeDressingType(14, Boundary, 0.125f, 0.5f), uint8(1));
	TestEqual(TEXT("east swamp in the same block rejects meadow dressing"),
		MaraeDressingType(14, Boundary, 0.875f, 0.5f), uint8(0xff));
	TestEqual(TEXT("sheltered grass is excluded too"), MaraeDressingType(1, Boundary, 0.875f, 0.5f), uint8(0xff));

	// Palm scene slots (SceneTypes 31..38 in Region 0x13000000).
	TestTrue(TEXT("LushGrass slot 28 (Ariake) is a palm scene"), IsPalmScene(MakeWord(3, 28)));
	TestTrue(TEXT("PatchyGrassland slot 25 (wild-a651) is a palm scene"), IsPalmScene(MakeWord(9, 25)));
	TestTrue(TEXT("Grassland slot 30 is a palm scene"), IsPalmScene(MakeWord(1, 30)));
	TestTrue(TEXT("forestfloor slot 27 is a palm scene"), IsPalmScene(MakeWord(21, 27)));
	TestTrue(TEXT("yellow sand oasis slot 10 is a palm scene"), IsPalmScene(MakeWord(10, 10)));

	// Non-palm and cold-climate slots must never match.
	TestFalse(TEXT("LushGrass slot 2 (Hebian-To/swamp) is not a palm scene"), IsPalmScene(MakeWord(3, 2)));
	TestFalse(TEXT("Grassland slot 15 (Holtburg) is not a palm scene"), IsPalmScene(MakeWord(1, 15)));
	TestFalse(TEXT("Snow slot 28 (winter pines) is not a palm scene"), IsPalmScene(MakeWord(15, 28)));
	TestFalse(TEXT("Ice slot 25 is not a palm scene"), IsPalmScene(MakeWord(2, 25)));
	TestFalse(TEXT("BlueIce slot 30 is not a palm scene"), IsPalmScene(MakeWord(27, 30)));
	TestFalse(TEXT("BarrenRock slot 28 is not a palm scene"), IsPalmScene(MakeWord(0, 28)));
	TestFalse(TEXT("WaterShallowSea slot 26 is not a palm scene"), IsPalmScene(MakeWord(18, 26)));

	// CountBlock separates warm/palm land from non-palm sand and water cleanly on an 8x8 own-vertex grid (Dimension = 9).
	TArray<uint16> AriakeGrid;
	AriakeGrid.Init(MakeWord(3, 28), 81);
	const FBlockClimate Ariake = CountBlock(AriakeGrid, 9, EAcMusicNamedRegion::None);
	TestEqual(TEXT("all-palm block has full warm land"), Ariake.WarmLand, 1.0f);
	TestEqual(TEXT("all-palm block has full palm land"), Ariake.GroveLand, 1.0f);
	TestEqual(TEXT("all-palm block has full land"), Ariake.Land, 1.0f);

	TArray<uint16> MixedGrid;
	MixedGrid.Init(MakeWord(1, 15), 81); // temperate grass default
	for (int32 X = 0; X < 4; ++X)
	{
		for (int32 Y = 0; Y < 8; ++Y)
		{
			MixedGrid[X * 9 + Y] = MakeWord(10, 25); // palm on yellow sand -> counted in Warm+Palm
		}
	}
	for (int32 X = 4; X < 6; ++X)
	{
		for (int32 Y = 0; Y < 8; ++Y)
		{
			MixedGrid[X * 9 + Y] = MakeWord(10, 0); // bare yellow sand -> not warm here (handled by AcSpringAridity)
		}
	}
	for (int32 X = 6; X < 8; ++X)
	{
		for (int32 Y = 0; Y < 8; ++Y)
		{
			MixedGrid[X * 9 + Y] = MakeWord(18, 0); // shallow sea -> excluded from Land
		}
	}
	const FBlockClimate Mixed = CountBlock(MixedGrid, 9, EAcMusicNamedRegion::None);
	TestTrue(TEXT("mixed block counts half palm warm"), FMath::IsNearlyEqual(Mixed.WarmLand, 0.5f, 1.0e-4f));
	TestTrue(TEXT("mixed block counts half palm"), FMath::IsNearlyEqual(Mixed.GroveLand, 0.5f, 1.0e-4f));
	TestTrue(TEXT("mixed block excludes quarter water from land"), FMath::IsNearlyEqual(Mixed.Land, 0.75f, 1.0e-4f));

	// Bare sandy shoreline without palms stays 0 in AcWinterShelter::BlockValue (left to AcSpringAridity's land-share gate).
	TArray<uint16> ColdSandCoastGrid;
	ColdSandCoastGrid.Init(MakeWord(18, 0), 81);
	for (int32 X = 0; X < 3; ++X)
	{
		for (int32 Y = 0; Y < 8; ++Y)
		{
			ColdSandCoastGrid[X * 9 + Y] = MakeWord(10, 0);
		}
	}
	const FBlockClimate ColdSandCoast = CountBlock(ColdSandCoastGrid, 9, EAcMusicNamedRegion::None);
	TestEqual(TEXT("bare sandy shore has no warm land"), ColdSandCoast.WarmLand, 0.0f);
	TestEqual(TEXT("bare sandy shore has no palm land"), ColdSandCoast.GroveLand, 0.0f);
	const auto SandyShore = [&ColdSandCoast](int32, int32) { return ColdSandCoast; };
	TestEqual(TEXT("bare sandy coastline does not trigger warm shelter"), BlockValue(20, 20, SandyShore), 0.0f);

	// Narrow 2-block palm strip (like wild-a651) reaches strong shelter where palms stand even with non-palm neighbours.
	const auto PalmStrip = [](int32 X, int32)
	{
		if (X == 50 || X == 51)
		{
			return FBlockClimate{1.0f, 1.0f, 1.0f};
		}
		return FBlockClimate{0.0f, 1.0f, 0.0f};
	};
	TestTrue(TEXT("narrow palm strip reaches high shelter"), BlockValue(50, 0, PalmStrip) > 0.9f);

	// Narrow mainland palm grove (like Ariake): palms west of x = 50, temperate grass from x = 50 east.
	const auto PalmCoast = [](int32 X, int32)
	{
		return X < 50 ? FBlockClimate{1.0f, 1.0f, 1.0f} : FBlockClimate{0.0f, 1.0f, 0.0f};
	};
	TestEqual(TEXT("inside a mainland palm grove shelter is full"), BlockValue(48, 0, PalmCoast), 1.0f);
	TestEqual(TEXT("temperate land well away from palms keeps its Winter"), BlockValue(55, 0, PalmCoast), 0.0f);
	float Steepest = 0.0f;
	for (int32 X = 46; X < 56; ++X)
	{
		Steepest = FMath::Max(Steepest,
			FMath::Abs(BlockValue(X + 1, 0, PalmCoast) - BlockValue(X, 0, PalmCoast)));
	}
	TestTrue(TEXT("palm edge still ramps smoothly without a sharp cut"), Steepest < 0.6f);
	return true;
}

#endif
