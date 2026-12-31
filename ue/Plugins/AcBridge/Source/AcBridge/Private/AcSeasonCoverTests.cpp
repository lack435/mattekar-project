#include "AcFarTerrainMesh.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSeasonCover.ush"
#include "Util/AcSeasonTerrainCover.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

// ADR 0062 / #7912: the settled-snow mask the terrain splat's node and the far terrain evaluate (AcSeasonCover.ush),
// run on the CPU over fixtures: where snow lies, where it must not, and that Default is exactly no cover.

static constexpr float Grassland = 1.0f;
static constexpr float PackedDirt = 7.0f;
static constexpr float YellowSand = 10.0f;

/** Potential on open, flat, road-free ground of one type in Winter. */
static float OpenGroundPotential(float Type)
{
	return AcSeasonCoverPotential(1.0f, AcSeasonTypeAffinity(Type, Type, 0.0f), AcSeasonRoadClearance(0.0f, 0.0f),
		AcSeasonSlopeRetention(1.0f), 1.0f, 1.0f);
}

/** The share of a uniform breakup sweep a potential covers (the area it whitens over a uniform noise field). */
static float CoveredShare(float Potential)
{
	constexpr int32 Steps = 1000;
	float Sum = 0.0f;
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		Sum += AcSeasonCoverFromBreakup(Potential, (Step + 0.5f) / Steps);
	}
	return Sum / Steps;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonMarshCoverTest,
	"Mattekar.Seasons.TerrainCover.MarshChannels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonMarshCoverTest::RunTest(const FString&)
{
	constexpr float Marsh = 4.0f;
	constexpr float StillWater = 17.0f;
	const float Flat = CoveredShare(OpenGroundPotential(Marsh));
	TestTrue(TEXT("the flat has both snow and exposed mud"), Flat > 0.25f && Flat < 0.65f);
	const float Bank = AcSeasonTypeAffinity(Marsh, StillWater, 0.5f);
	TestTrue(TEXT("snow thins along a mixed bank"), Bank > 0.0f && Bank < OpenGroundPotential(Marsh));
	TestEqual(TEXT("the channel itself takes no terrain snow"), OpenGroundPotential(StillWater), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonCoverMaskTest,
	"Mattekar.Seasons.TerrainCover.SettledSnowMask",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonCoverMaskTest::RunTest(const FString&)
{
	// Default is exactly no cover and no straw, whatever the ground.
	for (const float Breakup : {0.0f, 0.3f, 1.0f})
	{
		const float Potential = AcSeasonCoverPotential(0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f);
		TestEqual(TEXT("no winter, no potential"), Potential, 0.0f);
		TestEqual(TEXT("no potential, no cover"), AcSeasonCoverFromBreakup(Potential, Breakup), 0.0f);
		TestEqual(TEXT("no potential, no straw"), AcSeasonStraw(Potential, 0.0f), 0.0f);
	}

	// Grass in Winter: covered nearly everywhere; the most scoured spots keep a thin dusting, never bare (#8000).
	const float GrassPotential = OpenGroundPotential(Grassland);
	TestEqual(TEXT("open flat grass has full potential"), GrassPotential, 1.0f);
	TestEqual(TEXT("ordinary grass is covered"), AcSeasonCoverFromBreakup(GrassPotential, 0.5f), 1.0f);
	const float Scoured = AcSeasonCoverFromBreakup(GrassPotential, 1.0f);
	TestTrue(FString::Printf(TEXT("a scoured spot keeps a thin dusting (%.2f)"), Scoured), Scoured > 0.4f && Scoured < 0.6f);
	float Lowest = 1.0f;
	float Steepest = 0.0f;
	float Last = AcSeasonCoverFromBreakup(GrassPotential, 0.0f);
	for (int32 Step = 1; Step <= 100; ++Step)
	{
		const float Cover = AcSeasonCoverFromBreakup(GrassPotential, Step / 100.0f);
		Lowest = FMath::Min(Lowest, Cover);
		Steepest = FMath::Max(Steepest, FMath::Abs(Cover - Last));
		Last = Cover;
	}
	TestTrue(FString::Printf(TEXT("open grass is never bared (%.2f)"), Lowest), Lowest > 0.4f);
	TestTrue(FString::Printf(TEXT("and fades into a scoured spot softly (%.3f per 0.01 breakup)"), Steepest), Steepest < 0.06f);
	const float GrassShare = CoveredShare(GrassPotential);
	TestTrue(FString::Printf(TEXT("grass reads white (%.2f)"), GrassShare), GrassShare > 0.9f);
	// The dusting is for open ground only: a thinned shoulder or partly sheltered grass stays broken.
	const float ShoulderScoured = AcSeasonCoverFromBreakup(
		AcSeasonCoverPotential(1.0f, 1.0f, AcSeasonRoadClearance(0.0f, 0.4f), 1.0f, 1.0f, 1.0f), 1.0f);
	TestTrue(FString::Printf(TEXT("a scoured road shoulder stays bare (%.2f)"), ShoulderScoured), ShoulderScoured < 0.05f);
	const float ShelterScoured = AcSeasonCoverFromBreakup(AcSeasonCoverPotential(1.0f, 1.0f, 1.0f, 1.0f, 0.8f, 1.0f), 1.0f);
	TestTrue(FString::Printf(TEXT("scoured, partly sheltered grass stays bare (%.2f)"), ShelterScoured), ShelterScoured < 0.05f);
	TestTrue(TEXT("bare ground in winter land turns to straw"), AcSeasonStraw(GrassPotential, 0.0f) > 0.9f);
	TestTrue(TEXT("grass shows through the dusting"), AcSeasonStraw(GrassPotential, Scoured) > 0.4f);
	TestEqual(TEXT("no straw under full cover"), AcSeasonStraw(GrassPotential, 1.0f), 0.0f);

	// Dirt and marsh: solid white patch interiors with a soft ~0.5-1 m rim (#8263, #8264).
	const float DirtPotential = OpenGroundPotential(PackedDirt);
	const float DirtShare = CoveredShare(DirtPotential);
	TestTrue(FString::Printf(TEXT("packed dirt is about half covered (%.2f)"), DirtShare),
		DirtShare > 0.3f && DirtShare < 0.6f);
	TestEqual(TEXT("partial-cover patch interiors reach solid white"),
		AcSeasonCoverFromBreakup(DirtPotential, 0.20f), 1.0f);
	float DirtSteepest = 0.0f;
	float DirtLast = AcSeasonCoverFromBreakup(DirtPotential, 0.0f);
	for (int32 Step = 1; Step <= 100; ++Step)
	{
		const float Cover = AcSeasonCoverFromBreakup(DirtPotential, Step / 100.0f);
		DirtSteepest = FMath::Max(DirtSteepest, FMath::Abs(Cover - DirtLast));
		DirtLast = Cover;
	}
	TestTrue(FString::Printf(TEXT("partial cover feathers softly across breakup (%.3f per 0.01)"), DirtSteepest),
		DirtSteepest < 0.07f);
	// Sedimentary hillsides (e.g. Stonehold, Plateau Village) take broken snow on gentle slopes (#8264),
	// while steep cliff faces still shed via AcSeasonSlopeRetention and deserts via AcWinterShelter.
	constexpr float SedimentaryRock = 13.0f;
	TestEqual(TEXT("sedimentary hillsides take broken snow cover"), AcSeasonWinterCover(SedimentaryRock), 0.5f);
	// #8575: bare rock and clay in cold country take lighter broken cover, still short of the weather's snow climate.
	for (const float RockOrClay : {0.0f, 24.0f})
	{
		const float Share = CoveredShare(OpenGroundPotential(RockOrClay));
		TestTrue(FString::Printf(TEXT("type %.0f takes some broken snow (%.2f)"), RockOrClay, Share),
			Share > 0.15f && Share < DirtShare);
		TestTrue(TEXT("and stays below the snow-climate cover"),
			AcSeasonWinterCover(RockOrClay) < AcSeasonTerrainCover::SnowClimateCover);
		TestEqual(TEXT("and its bare ground never turns to straw"), AcSeasonStrawAffinity(RockOrClay, 1.0f, 0.0f), 0.0f);
	}
	TestEqual(TEXT("dirt still dries to straw as it takes snow"), AcSeasonStrawAffinity(8.0f, 8.0f, 0.0f), 0.5f);
	TestEqual(TEXT("a rock/grass blend dries only by its grass share"), AcSeasonStrawAffinity(0.0f, 1.0f, 0.25f), 0.25f);
	// #8575: partial-cover ground reads dusted between its patches, on open ground and moderate hillsides.
	const float DirtDust = AcSeasonPartialDusting(DirtPotential, 1.0f);
	TestTrue(FString::Printf(TEXT("open dirt keeps a clear dusting (%.2f)"), DirtDust), DirtDust > 0.25f && DirtDust < 0.4f);
	TestTrue(TEXT("so does open bare rock"), AcSeasonPartialDusting(AcSeasonWinterCover(0.0f), 1.0f) > 0.25f);
	TestTrue(TEXT("a hillside of about 37 degrees keeps most of it"),
		AcSeasonPartialDusting(DirtPotential, AcSeasonSlopeRetention(0.80f)) > 0.5f * DirtDust);
	TestEqual(TEXT("full-cover grass has its own dusting"), AcSeasonPartialDusting(1.0f, 1.0f), 0.0f);
	TestEqual(TEXT("sand takes none"), AcSeasonPartialDusting(0.0f, 1.0f), 0.0f);
	TestEqual(TEXT("a road shoulder stays bare between patches"),
		AcSeasonPartialDusting(DirtPotential, AcSeasonRoadClearance(0.0f, 0.55f)), 0.0f);
	TestEqual(TEXT("a face past 42 degrees stays bare"), AcSeasonPartialDusting(DirtPotential, AcSeasonSlopeRetention(0.74f)), 0.0f);
	TestEqual(TEXT("sheltered or arid-edge ground stays bare"), AcSeasonPartialDusting(DirtPotential, 0.45f), 0.0f);
	TestEqual(TEXT("Default has none"), AcSeasonPartialDusting(DirtPotential, 0.0f), 0.0f);
	// #8264: water mask keeps spatially blurred snow off water and underwater banks without affecting land seams.
	constexpr float ShallowSea = 18.0f;
	TestEqual(TEXT("pure land seam keeps full blurred snow affinity"),
		AcSeasonWaterMask(Grassland, YellowSand, 0.5f), 1.0f);
	TestEqual(TEXT("water pixels never take blurred snow"),
		AcSeasonWaterMask(ShallowSea, ShallowSea, 0.0f), 0.0f);
	const float BankMask = AcSeasonWaterMask(Grassland, ShallowSea, 0.25f);
	TestTrue(FString::Printf(TEXT("mixed water bank feathers cleanly (%.2f)"), BankMask),
		BankMask > 0.1f && BankMask < 0.9f);
	// Arid-edge shelter (e.g. Al-Jalima at ~85% shelter -> Potential ~0.15) keeps at most a faint dusting (#8263).
	const float AridEdge = AcSeasonCoverFromBreakup(0.15f, 0.0f);
	TestTrue(FString::Printf(TEXT("arid-edge potential stays a faint dusting (%.3f)"), AridEdge), AridEdge < 0.10f);

	// Places that stay bare.
	TestEqual(TEXT("sand takes none"), OpenGroundPotential(YellowSand), 0.0f);
	TestEqual(TEXT("the road itself is cleared"), AcSeasonRoadClearance(1.0f, 1.0f), 0.0f);
	const float Shoulder = AcSeasonRoadClearance(0.0f, 0.4f);
	TestTrue(FString::Printf(TEXT("a road shoulder is thinned, not cleared (%.2f)"), Shoulder),
		Shoulder > 0.2f && Shoulder < 0.8f);
	// #7943: a road shoulder holds little snow but its grass is as dead as the field's; the road itself never tints.
	const float ShoulderStraw = AcSeasonStraw(
		AcSeasonStrawPotential(1.0f, AcSeasonTypeAffinity(Grassland, Grassland, 0.0f), 0.0f, 1.0f, 1.0f, 1.0f), 0.0f);
	TestTrue(FString::Printf(TEXT("a bare road shoulder is full straw (%.2f)"), ShoulderStraw), ShoulderStraw > 0.9f);
	TestTrue(TEXT("grass stays dry where paving starts to show"),
		AcSeasonStrawPotential(1.0f, 1.0f, 0.30f, 1.0f, 1.0f, 1.0f) > 0.8f);
	TestEqual(TEXT("the road takes no straw"), AcSeasonStrawPotential(1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f), 0.0f);
	TestEqual(TEXT("no straw out of winter"), AcSeasonStrawPotential(0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f), 0.0f);
	TestEqual(TEXT("a cliff sheds its snow"), AcSeasonSlopeRetention(0.5f), 0.0f);
	TestEqual(TEXT("flat ground keeps it"), AcSeasonSlopeRetention(1.0f), 1.0f);

	// #8589: a steep face holds Winter snow on its ledges and pockets, not between them; a cliff stays rock.
	const float Face55 = 0.574f;
	TestEqual(TEXT("a gentle slope keeps all its snow, ledge or not"), AcSeasonWinterSlope(0.87f, 0.0f), 1.0f);
	TestEqual(TEXT("a steep face is bare between its ledges"), AcSeasonWinterSlope(Face55, 0.0f), 0.0f);
	TestTrue(TEXT("a steep face's ledge holds snow"), AcSeasonWinterSlope(Face55, 1.0f) > 0.85f);
	TestTrue(TEXT("a steep face holds broken snow on the whole"),
		AcSeasonWinterSlopeMean(Face55) > 0.2f && AcSeasonWinterSlopeMean(Face55) < 0.5f);
	TestTrue(TEXT("steeper faces hold less"), AcSeasonWinterSlope(0.45f, 1.0f) < AcSeasonWinterSlope(Face55, 1.0f));
	TestEqual(TEXT("a near-vertical cliff's ledge stays rock"), AcSeasonWinterSlope(0.30f, 1.0f), 0.0f);
	TestEqual(TEXT("the far terrain matches a cliff"), AcSeasonWinterSlopeMean(0.30f), 0.0f);
	TestEqual(TEXT("nothing under a roof"), AcSeasonCoverPotential(1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.0f), 0.0f);
	TestEqual(TEXT("nothing where the roof coverage is invalid"),
		AcSeasonCoverPotential(1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f), 0.0f);

	// #8579: a paved plaza is not swept like a road. Its paving keeps a light dusting, trodden off its core.
	TestEqual(TEXT("an ordinary road keeps its clearance"), AcSeasonPlazaClearance(0.0f, AcSeasonPlazaShare(0.0f)), 0.0f);
	TestEqual(TEXT("a plaza's paving lets the snow run on"), AcSeasonPlazaClearance(0.0f, AcSeasonPlazaShare(1.0f)), 1.0f);
	const float PlazaDust = AcSeasonPlazaDusting(1.0f, 0.0f, 0.5f);
	TestTrue(FString::Printf(TEXT("the plaza keeps a light dusting (%.2f)"), PlazaDust), PlazaDust > 0.15f && PlazaDust < 0.45f);
	TestTrue(TEXT("its core is trodden clear"), AcSeasonPlazaDusting(1.0f, 1.0f, 0.5f) < 0.1f * PlazaDust);
	TestEqual(TEXT("a road has no dusting"), AcSeasonPlazaDusting(AcSeasonPlazaShare(0.0f), 0.0f, 0.5f), 0.0f);

	// Edges are continuous: across a grass/sand blend the cover never steps up, and it fades in from nothing.
	float Previous = 1.0f;
	bool bMonotonic = true;
	for (int32 Step = 0; Step <= 20; ++Step)
	{
		const float Affinity = AcSeasonTypeAffinity(Grassland, YellowSand, Step / 20.0f);
		const float Cover = AcSeasonCoverFromBreakup(AcSeasonCoverPotential(1.0f, Affinity, 1.0f, 1.0f, 1.0f, 1.0f), 0.4f);
		bMonotonic &= Cover <= Previous + 1e-6f;
		Previous = Cover;
	}
	TestTrue(TEXT("cover falls steadily from grass to sand"), bMonotonic);
	TestEqual(TEXT("and is none on the sand"), Previous, 0.0f);
	TestTrue(TEXT("a vanishing potential gives a vanishing cover"), AcSeasonCoverFromBreakup(1e-4f, 0.0f) < 1e-3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonFarTerrainColourTest,
	"Mattekar.Seasons.TerrainCover.FarTerrainColour",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonFarTerrainColourTest::RunTest(const FString&)
{
	using namespace AcFarTerrainMesh;
	// The tiles carry the map colour and their winter cover whatever the season; the material applies the season's
	// eased weight to the cover, so a toggle never rebuilds them (ADR 0062 section 8).
	const uint8 Grass = 1;
	const auto SameGround = [](const FLinearColor& A, const FLinearColor& B)
	{
		return A.R == B.R && A.G == B.G && A.B == B.B;
	};
	TestTrue(TEXT("the colour is exactly the map colour"), SameGround(SeasonalTypeColor(Grass, 1.0f, 1.0f), TypeColor(Grass)));
	TestEqual(TEXT("no cover carries none"), SeasonalTypeColor(Grass, 0.0f, 1.0f).A, 0.0f);
	TestEqual(TEXT("full cover on flat ground carries all of it"), SeasonalTypeColor(Grass, 1.0f, 1.0f).A, 1.0f);
	TestEqual(TEXT("a near-vertical cliff carries none"), SeasonalTypeColor(Grass, 1.0f, 0.3f).A, 0.0f);
	// #8589: a 60 degree face carries its ledges' share, as the near terrain draws them.
	const float SteepFace = SeasonalTypeColor(Grass, 1.0f, 0.5f).A;
	TestTrue(FString::Printf(TEXT("a steep face carries broken cover (%.2f)"), SteepFace), SteepFace > 0.1f && SteepFace < 0.4f);
	TestEqual(TEXT("half cover carries half"), SeasonalTypeColor(7, 0.5f, 1.0f).A, 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonSiteCoverTest,
	"Mattekar.Seasons.TerrainCover.LatitudeAndElevation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonSiteCoverTest::RunTest(const FString&)
{
	// Absolute AC northings and ground elevations in metres, sampled along the town route.
	const float Grass = AcSeasonWinterCover(Grassland);
	const float South = AcSeasonSiteCover(Grass, 16419.0f, 20.0f);
	const float Rithwic = AcSeasonSiteCover(Grass, 27070.0f, 22.0f);
	const float Holtburg = AcSeasonSiteCover(Grass, 34723.0f, 66.0f);
	const float North = AcSeasonSiteCover(Grass, 40946.0f, 78.0f);
	const float High = AcSeasonSiteCover(Grass, 10080.0f, 158.0f);
	TestTrue(TEXT("snow deepens northward"), South > 0.0f && South < Rithwic && Rithwic < Holtburg && Holtburg < North);
	TestEqual(TEXT("Holtburg keeps its calibrated cover"), Holtburg, Grass);
	TestTrue(TEXT("a high southern pass holds more than the northern lowlands"), High > North);
	TestEqual(TEXT("load preserves fractional terrain in deep snow"), AcSeasonSiteCover(0.5f, 10080.0f, 158.0f),
		AcSeasonSiteScale(10080.0f, 158.0f) * 0.5f);
	TestEqual(TEXT("Holtburg keeps even the most windblown site"), AcSeasonPatchRetention(Holtburg, 1.0f), 1.0f);
	TestEqual(TEXT("southern snow remains in pockets"), AcSeasonPatchRetention(South, 0.2f), 1.0f);
	TestEqual(TEXT("Rithwic still exposes dry ground"), AcSeasonPatchRetention(Rithwic, 0.8f), 0.0f);
	TestTrue(TEXT("a patch recedes gradually between the southern towns"),
		AcSeasonPatchRetention(South, 0.58f) < AcSeasonPatchRetention(Rithwic, 0.58f));
	float ThawSteepest = 0.0f;
	float ThawLast = AcSeasonPatchRetention(South, 0.0f);
	for (int32 Step = 1; Step <= 100; ++Step)
	{
		const float Retention = AcSeasonPatchRetention(South, Step / 100.0f);
		ThawSteepest = FMath::Max(ThawSteepest, FMath::Abs(Retention - ThawLast));
		ThawLast = Retention;
	}
	TestEqual(TEXT("southern thaw patch interiors stay solid white"), AcSeasonPatchRetention(South, 0.45f), 1.0f);
	TestTrue(FString::Printf(TEXT("southern thaw patches feather softly (%.3f per 0.01 patch)"), ThawSteepest),
		ThawSteepest < 0.11f);
	TestEqual(TEXT("even high northern sand stays bare"), AcSeasonSiteCover(AcSeasonWinterCover(YellowSand),
		40946.0f, 220.0f), 0.0f);

	const auto Potential = [](float Site, float Winter)
	{
		return AcSeasonCoverPotential(Winter, Site, 1.0f, 1.0f, 1.0f, 1.0f);
	};
	TestEqual(TEXT("Default stays dry at altitude"), Potential(High, 0.0f), 0.0f);
	TestEqual(TEXT("the eased weight applies once"), Potential(North, 0.5f), North * 0.5f);
	TestTrue(TEXT("even southern grass still loses summer blooms"), South > 0.5f);
	TestTrue(TEXT("even full-affinity grass fills more scoured patches in the north"),
		CoveredShare(Potential(North, 1.0f)) > CoveredShare(Potential(Holtburg, 1.0f)));
	TestEqual(TEXT("deep snow cannot cover a cleared road"), AcSeasonCoverPotential(1.0f, High,
		AcSeasonRoadClearance(1.0f, 1.0f), 1.0f, 1.0f, 1.0f), 0.0f);

	// Exercise the actual far grid. It must sample global northing, including the shared tile edge,
	// and convert the authored height from centimetres. Dirt leaves headroom in the alpha channel.
	using namespace AcFarTerrainMesh;
	const auto Sample = [](uint32, int32, int32, float& OutHeightCm, uint8& OutType)
	{
		OutHeightCm = 2000.0f;
		OutType = 7;
		return true;
	};
	const auto Affinity = [](uint8 Type) { return AcSeasonWinterCover(Type); };
	FTileMesh SouthTile;
	FTileMesh NorthTile;
	BuildTile(10, 16, 1ull << (TileBlocks - 1), FBlockRect{}, Sample, Affinity, SouthTile);
	BuildTile(10, 17, 1ull, FBlockRect{}, Sample, Affinity, NorthTile);
	TestEqual(TEXT("far cover at the shared edge"), SouthTile.Colors[TileVerts - 1].A, NorthTile.Colors[0].A);
	TestEqual(TEXT("far alpha uses ground metres and absolute northing"), NorthTile.Colors[0].A,
		AcSeasonSiteCover(AcSeasonWinterCover(PackedDirt), 17 * TileBlocks * 192.0f, 20.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringMeltTest,
	"Mattekar.Seasons.TerrainCover.SpringMelt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringMeltTest::RunTest(const FString&)
{
	const auto Mean = [](float Type, float Height, float Facing = 0.0f, float SnowWeight = 0.45f)
	{
		const float Affinity = AcSeasonTypeAffinity(Type, 15.0f, SnowWeight);
		return AcSeasonMeltMean(AcSeasonSiteCover(Affinity, 10080.0f, Height), Height, Facing, 1.0f,
			AcSeasonSnowFringe(Type, 15.0f, SnowWeight));
	};
	TestEqual(TEXT("a high meadow with no snow stays clear"), Mean(Grassland, 162.0f, -0.4f, 0.0f), 0.0f);
	TestEqual(TEXT("grass into dirt is not a snowline"), AcSeasonSnowFringe(Grassland, PackedDirt, 0.45f), 0.0f);
	TestEqual(TEXT("ice is not a snowline"), AcSeasonSnowFringe(2.0f, Grassland, 0.5f), 0.0f);
	TestEqual(TEXT("solid snow has no rim"), AcSeasonSnowFringe(Grassland, 15.0f, 1.0f), 0.0f);
	TestEqual(TEXT("swapping splat order keeps the same margin"),
		AcSeasonSnowFringe(Grassland, 15.0f, 0.25f), AcSeasonSnowFringe(15.0f, Grassland, 0.75f));
	const float Pass = Mean(Grassland, 158.0f);
	TestTrue(TEXT("a light fringe beside permanent snow"), Pass > 0.0f && Pass < 0.25f);
	TestTrue(TEXT("shady slopes retain more"), Mean(Grassland, 158.0f, -0.3f) > Mean(Grassland, 158.0f, 0.3f));
	TestEqual(TEXT("cold valley stays clear"), Mean(Grassland, 90.0f), 0.0f);
	TestEqual(TEXT("high sand"), Mean(YellowSand, 200.0f), 0.0f);
	TestEqual(TEXT("natural snow receives no extra layer"), Mean(15.0f, 200.0f), 0.0f);
	TestEqual(TEXT("high pond"), Mean(17.0f, 200.0f), 0.0f);
	TestEqual(TEXT("covered path"), AcSeasonCoverPotential(1.0f, Pass, AcSeasonRoadClearance(1.0f, 1.0f),
		1.0f, 1.0f, 1.0f), 0.0f);
	TestEqual(TEXT("under cover"), AcSeasonCoverPotential(1.0f, Pass, 1.0f, 1.0f, 0.0f, 1.0f), 0.0f);

	using namespace AcFarTerrainMesh;
	const auto Sample = [](uint32, int32, int32, float& OutHeightCm, uint8& OutType)
	{
		OutHeightCm = 15800.0f;
		OutType = 1;
		return true;
	};
	FTileMesh Tile;
	BuildTile(28, 6, 1ull, FBlockRect{223, 48, 223, 48}, Sample,
		[](uint8 Type) { return AcSeasonWinterCover(Type); }, Tile);
	if (!TestTrue(TEXT("alpine tiles include skirts"), Tile.SpringMeadow.Num() == Tile.Positions.Num() &&
		Tile.SpringMeadow.Num() > TileVerts * TileVerts))
	{
		return false;
	}
	TestEqual(TEXT("alpine Winter alpha stays capped"), Tile.Colors[0].A, 1.0f);
	TestEqual(TEXT("skirt continues the meadow"), Tile.SpringMeadow.Last(), Tile.SpringMeadow[0]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSnowShadeTest,
	"Mattekar.Seasons.TerrainCover.SnowShade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSnowShadeTest::RunTest(const FString&)
{
	constexpr float Daylight = 1.0f;
	TestEqual(TEXT("sunlit snow is untinted"), AcSnowShade(0.9f, Daylight), 0.0f);
	TestEqual(TEXT("snow turned from the sun is fully tinted"), AcSnowShade(-0.3f, Daylight), 1.0f);
	TestTrue(TEXT("grazing light tints part way"),
		AcSnowShade(0.2f, Daylight) > 0.0f && AcSnowShade(0.2f, Daylight) < 1.0f);
	TestEqual(TEXT("moonlit snow keeps its tint as the moon moves"), AcSnowShade(0.9f, 0.0f), AcSnowShade(-0.3f, 0.0f));
	TestTrue(TEXT("the tint fades in at twilight"), AcSnowShade(0.9f, 0.5f) > 0.0f &&
		AcSnowShade(0.9f, 0.5f) < AcSnowShade(0.9f, 0.0f));
	TestEqual(TEXT("near snow glints"), AcSnowGlintFade(300.0f), 1.0f);
	TestEqual(TEXT("far snow does not"), AcSnowGlintFade(5000.0f), 0.0f);

	// #8380 / #8268: moonlight keeps snow bright enough to read as white snow against bare ground
	// while trimming the excess blue cast that stacks on blue moonlight, and daytime stays untouched.
	TestEqual(TEXT("moonlight outer-space illuminance resolves as night"), AcSnowDaylightFactor(15.0f), 0.0f);
	TestEqual(TEXT("clear sun outer-space illuminance resolves as day"), AcSnowDaylightFactor(250.0f), 1.0f);
	const float Twilight = AcSnowDaylightFactor(80.0f);
	TestTrue(TEXT("twilight transitions smoothly between night and day"), Twilight > 0.0f && Twilight < 1.0f);
	TestEqual(TEXT("daytime snow tint passes through unchanged"),
		AcSnowTintChannel(0.83f, AcSnowNightTintG, 1.0f), 0.83f);
	const float NightR = 0.66f * AcSnowTintChannel(1.0f, AcSnowNightTintR, 0.0f);
	const float NightG = 0.70f * AcSnowTintChannel(1.0f, AcSnowNightTintG, 0.0f);
	const float NightB = 0.76f * AcSnowTintChannel(1.0f, AcSnowNightTintB, 0.0f);
	const float NightLuma = 0.2126f * NightR + 0.7152f * NightG + 0.0722f * NightB;
	TestTrue(TEXT("moonlit snow preserves high white-snow reflectance instead of crushing to dark ground"),
		NightLuma >= 0.45f && NightLuma <= 0.65f);
	TestTrue(TEXT("moonlit snow trims blue bias so blue moonlight does not turn it neon blue"),
		NightB < NightR && NightB >= 0.35f);

	// Settled snow cover mask is determined solely by season, terrain, road, slope, sky and breakup
	// and never changes with time of day.
	const float Potential = AcSeasonCoverPotential(1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f);
	TestEqual(TEXT("full winter potential yields full settled snow cover"),
		AcSeasonCoverFromBreakup(Potential, 0.25f), 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoreIceKeepTest,
	"Mattekar.Seasons.TerrainCover.ShoreIceKeep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #8144: a sand bar at river level took a partial frost in a current. Dithered per pixel, that frost was a sparse white
// speckle on the river. Frost now covers the bank whole or not at all, whatever the pixel's dither value.
bool FAcShoreIceKeepTest::RunTest(const FString&)
{
	int32 FrostFlips = 0;
	int32 EdgeKept = 0;
	constexpr int32 Samples = 64;
	for (int32 Index = 0; Index < Samples; ++Index)
	{
		const float Noise = (Index + 0.5f) / Samples;
		const bool bPartialFrost = AcShoreIceKeepsWater(0.0f, 0.0f, 0.3f, Noise);
		const bool bHeavyFrost = AcShoreIceKeepsWater(0.0f, 0.0f, 0.7f, Noise);
		FrostFlips += (bPartialFrost ? 1 : 0) + (bHeavyFrost ? 0 : 1);
		EdgeKept += AcShoreIceKeepsWater(0.5f, 0.0f, 0.0f, Noise) ? 1 : 0;
	}
	TestEqual(TEXT("frost keeps the whole bank or none of it, with no dither"), FrostFlips, 0);
	TestTrue(TEXT("the thin ice edge still dithers into a soft edge"), EdgeKept > 0 && EdgeKept < Samples);
	TestFalse(TEXT("open bank with no ice stays the bank's"), AcShoreIceKeepsWater(0.0f, 0.0f, 0.0f, 0.0f));
	TestTrue(TEXT("the clearing over dormant duckweed keeps the water"), AcShoreIceKeepsWater(0.0f, 1.0f, 0.0f, 0.99f));

	// #8186 / #8267: a row of water-typed vertices through a swamp dilutes the 3x3 marsh tint to ~0.28..0.48
	// while giving neighbouring marsh cells partial coverage that is no bank at all. Marsh terrain owns pond ice
	// from Marsh 0.28..0.52, so the dedicated sheet's ice and frost stand down continuously before 0.28 with no
	// per-pixel dither speckle.
	const float SwampKept = AcShoreIceOutsideMarsh(1.0f);
	TestEqual(TEXT("open banks keep their ice and frost"), AcShoreIceOutsideMarsh(0.0f), 1.0f);
	TestEqual(TEXT("the sheet's ice has stood down by the marsh pond start (0.28)"), AcShoreIceOutsideMarsh(0.28f), 0.0f);
	TestEqual(TEXT("a swamp keeps none of the sheet's ice"), SwampKept, 0.0f);
	TestFalse(TEXT("full frost over a swamp leaves the pixel to the terrain"),
		AcShoreIceKeepsWater(0.0f, 0.0f, 1.0f * SwampKept, 0.0f));
	TestFalse(TEXT("a marsh seam at 0.30 marsh tint keeps none of the sheet's bank frost"),
		AcShoreIceKeepsWater(0.0f, 0.0f, 1.0f * AcShoreIceOutsideMarsh(0.30f), 0.0f));
	const float Fringe = AcShoreIceOutsideMarsh(0.16f);
	TestTrue(TEXT("the transition before the marsh pond fades smoothly between 1 and 0"),
		Fringe > 0.0f && Fringe < 1.0f);
	// #8267: bank frost retracts continuously toward the waterline across Marsh 0.05..0.28 rather than
	// snapping off the whole bank at Marsh 0.165 (Frost == 0.5).
	constexpr float Bank = 0.455f;
	TestTrue(TEXT("open bank keeps frost near the dry edge"),
		AcShoreIceKeepsWater(0.0f, 0.0f, AcShoreIceBankFrost(0.10f, Bank, 0.0f, 0.5f), 0.0f));
	TestFalse(TEXT("mid-transition marsh has retracted frost away from the dry edge"),
		AcShoreIceKeepsWater(0.0f, 0.0f, AcShoreIceBankFrost(0.10f, Bank, 0.165f, 0.5f), 0.0f));
	TestTrue(TEXT("mid-transition marsh still keeps frost closer to the waterline"),
		AcShoreIceKeepsWater(0.0f, 0.0f, AcShoreIceBankFrost(0.35f, Bank, 0.165f, 0.5f), 0.0f));
	TestFalse(TEXT("by Marsh 0.28 bank frost has retracted completely to the waterline"),
		AcShoreIceKeepsWater(0.0f, 0.0f, AcShoreIceBankFrost(0.45f, Bank, 0.28f, 0.5f), 0.0f));
	// #8634: the bank's slush-to-snow run ends where the frost is whole, which the sheet keeps at any calm or Winter
	// weight that keeps frost at all, so the snow is whole where the terrain's snow takes over, also as the frost
	// retracts into marsh.
	for (const float Marsh : {0.0f, 0.10f, 0.165f, 0.22f})
	{
		const float Reach = AcShoreIceBankFrostReach(Bank, Marsh, 0.5f);
		if (Reach > 0.0f)
		{
			TestEqual(FString::Printf(TEXT("frost is whole at its reach (marsh %.3f)"), Marsh),
				AcShoreIceBankFrost(Bank - Reach, Bank, Marsh, 0.5f), 1.0f, 1.0e-4f);
			TestTrue(FString::Printf(TEXT("frost is not yet whole past its reach (marsh %.3f)"), Marsh),
				AcShoreIceBankFrost(Bank - Reach - 0.005f, Bank, Marsh, 0.5f) < 1.0f);
		}
	}
	TestTrue(TEXT("the reach shortens as the frost retracts into marsh"),
		AcShoreIceBankFrostReach(Bank, 0.20f, 0.5f) < AcShoreIceBankFrostReach(Bank, 0.0f, 0.5f));
	return true;
}

#if WITH_EDITORONLY_DATA
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonTerrainMastersTest,
	"Mattekar.Seasons.TerrainCover.MastersCarrySettledSnow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonTerrainMastersTest::RunTest(const FString&)
{
	// Every shipping terrain master -- the streamed splat and each regional copy of it, found as the materials that sample
	// the terrain array -- carries the settled-snow node (ue/Tools/terrain_splat_season.py), reading
	// both season weights and feeding Classic water through the tracks stage. A regional rebuild or a new copy
	// without it would leave its region bare in Winter and at the high passes in Spring.
	const TCHAR* const SnowDescription = TEXT("ADR 0062 settled winter snow (AcSeasonCover.ush)");
	const UMaterialParameterCollection* WorldCollection = LoadObject<UMaterialParameterCollection>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWorld.MPC_AcWorld"));
	if (!TestNotNull(TEXT("MPC_AcWorld"), WorldCollection))
	{
		return false;
	}
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FName> Referencers;
	Registry.GetReferencers(FName(TEXT("/Game/Mattekar/RuntimeContent/T_AcTerrainArrayDefault")), Referencers,
		UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
	// Match ue/Tools/public_closure.py. Local art auditions and developer
	// materials can sample the same array without shipping in the game.
	const auto IsShippingTerrainPackage = [](const FString& Path)
	{
		return Path.StartsWith(TEXT("/Game/Mattekar/RuntimeContent/")) ||
			(Path.StartsWith(TEXT("/Game/Mattekar/Rendition/")) &&
				!Path.StartsWith(TEXT("/Game/Mattekar/Rendition/BaseProof/")) &&
				!Path.StartsWith(TEXT("/Game/Mattekar/Rendition/Local/")));
	};
	TestFalse(TEXT("local auditions stay out"),
		IsShippingTerrainPackage(TEXT("/Game/_LocalArtAuditions/Blackmire/M_Wetland")));
	TestTrue(TEXT("regional terrain stays in"),
		IsShippingTerrainPackage(TEXT("/Game/Mattekar/Rendition/WorldArt/Wetland/Shared/M_WetlandGrass")));
	int32 Masters = 0;
	bool bSplat = false;
	for (const FName Package : Referencers)
	{
		if (!IsShippingTerrainPackage(Package.ToString()))
		{
			continue;
		}
		TArray<FAssetData> Assets;
		Registry.GetAssetsByPackageName(Package, Assets);
		for (const FAssetData& Asset : Assets)
		{
			if (Asset.AssetClassPath != UMaterial::StaticClass()->GetClassPathName())
			{
				continue;
			}
			const UMaterial* Material = Cast<UMaterial>(Asset.GetAsset());
			if (!TestNotNull(*Asset.GetObjectPathString(), Material))
			{
				continue;
			}
			++Masters;
			bSplat |= Asset.AssetName == TEXT("M_AcTerrainSplat");
			const FString Name = Asset.AssetName.ToString();
			const UMaterialExpressionCustom* Snow = nullptr;
			const UMaterialExpressionCustom* Water = nullptr;
			for (const TObjectPtr<UMaterialExpression>& Expression : Material->GetExpressions())
			{
				if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expression))
				{
					if (Custom->Description == SnowDescription)
					{
						Snow = Custom;
					}
					else if (Custom->Description.Contains(TEXT("wet bank rim")))
					{
						Water = Custom;
					}
				}
			}
			if (!TestNotNull(Name + TEXT(" carries settled snow"), Snow))
			{
				continue;
			}
			auto FindInput = [](const UMaterialExpressionCustom* Node, const TCHAR* InputName)
			{
				return Node ? Node->Inputs.FindByPredicate(
					[InputName](const FCustomInput& Input) { return Input.InputName == InputName; }) : nullptr;
			};
			for (const TCHAR* Season : {TEXT("Winter"), TEXT("Spring")})
			{
				const FCustomInput* Input = FindInput(Snow, Season);
				const UMaterialExpressionCollectionParameter* Driver = Input
					? Cast<UMaterialExpressionCollectionParameter>(Input->Input.Expression) : nullptr;
				const FString Parameter = FString(TEXT("Season")) + Season;
				TestTrue(Name + TEXT(" reads MPC_AcWorld.") + Parameter, Driver && Driver->Collection == WorldCollection &&
					Driver->ParameterName == FName(*Parameter));
			}
			const FCustomInput* Hollow = FindInput(Snow, TEXT("Hollow"));
			TestTrue(Name + TEXT(" supplies collection to Spring melt"), Hollow && Hollow->Input.Expression);
			const FCustomInput* Types = FindInput(Snow, TEXT("Types"));
			TestTrue(Name + TEXT(" supplies terrain types for blurred winter seam affinity"),
				Types && Types->Input.Expression);
			// #7941: the snow reaches Classic water through the tracks node, which presses the ADR 0016
			// compaction channel into the cover.
			const FCustomInput* Ground = FindInput(Water, TEXT("A"));
			const UMaterialExpressionCustom* Tracks = Ground
				? Cast<UMaterialExpressionCustom>(Ground->Input.Expression) : nullptr;
			const FCustomInput* TrackColor = FindInput(Tracks, TEXT("Color"));
			const FCustomInput* TrackCompaction = FindInput(Tracks, TEXT("Compaction"));
			TestTrue(Name + TEXT(": the snow feeds Classic water through its tracks"),
				TrackColor && TrackColor->Input.Expression == Snow && TrackCompaction &&
				TrackCompaction->Input.Expression != nullptr);
		}
	}
	TestTrue(TEXT("the streamed splat is among the terrain masters"), bSplat);
	TestTrue(TEXT("the regional copies were found too"), Masters > 1);
	return true;
}
#endif // WITH_EDITORONLY_DATA

#endif // WITH_DEV_AUTOMATION_TESTS
