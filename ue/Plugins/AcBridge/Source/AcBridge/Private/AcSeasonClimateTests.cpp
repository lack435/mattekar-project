// #7913: Winter's snow climate (the gate classification) and the snow-history fence at a season change.

#include "AcAssetLibrary.h"
#include "AcSeasonDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "Util/AcClimateSettle.h"
#include "Util/AcSurfaceMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

#include "AcSurfaceResponseInternal.h"

/** Seasons offered (ac.Seasons.Available), with ac.Seasons.ForceWinter at ForceWinter. */
static FAcSeasonInputs SeasonInputs(int32 ForceWinter)
{
	FAcSeasonInputs Inputs;
	Inputs.bAvailable = true;
	Inputs.ForceWinter = ForceWinter;
	return Inputs;
}

static UAcSeasonDomain* MakeSeasonDomain(int32 ForceWinter)
{
	UAcSeasonDomain* Season = NewObject<UAcSeasonDomain>();
	Season->PublishInputsForTesting(SeasonInputs(ForceWinter));
	return Season;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonSnowClimateGateTest,
	"Mattekar.Seasons.SnowClimate.GateClassification",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonSnowClimateGateTest::RunTest(const FString&)
{
	constexpr uint32 Holtburg = 0xA9B4;
	constexpr uint32 DesertCorner = 0x211E;
	constexpr uint32 VolcanicStudy = 0xB9EE;
	constexpr uint8 Grassland = 1;
	constexpr uint8 PackedDirt = 7;
	constexpr uint8 RockStrewnSand = 12;
	constexpr uint8 Snow = 15;

	UAcSeasonDomain* Winter = MakeSeasonDomain(1);
	TestEqual(TEXT("forced winter is effective"), Winter->GetEffectiveSeason(), EAcSeason::Winter);
	TestTrue(TEXT("covered grassland is snow climate in winter"), Winter->IsSeasonalSnowClimate(Grassland, Holtburg));
	TestTrue(TEXT("partly covered dirt is snow climate too"), Winter->IsSeasonalSnowClimate(PackedDirt, Holtburg));
	TestFalse(TEXT("sand stays bare"), Winter->IsSeasonalSnowClimate(RockStrewnSand, Holtburg));
	TestFalse(TEXT("the desert corner keeps its dust, whatever lies in it"),
		Winter->IsSeasonalSnowClimate(Grassland, DesertCorner));
	TestFalse(TEXT("the volcanic study keeps its ash"), Winter->IsSeasonalSnowClimate(Grassland, VolcanicStudy));
	TestFalse(TEXT("existing snow is left to its exported climate"), Winter->IsSeasonalSnowClimate(Snow, Holtburg));

	// The gate's per-type flags feed the same blend as authored snow: roads stay cleared.
	const bool bGrassSnow = Winter->IsSeasonalSnowClimate(Grassland, Holtburg);
	TestEqual(TEXT("open winter grassland settles fully"),
		AcSurfaceMath::SnowGate(bGrassSnow, bGrassSnow, 0.0f, 0.0f, 1.0f), 1.0f);
	TestEqual(TEXT("a road through winter grassland stays clear"),
		AcSurfaceMath::SnowGate(bGrassSnow, bGrassSnow, 0.0f, 1.0f, 1.0f), 0.0f);

	UAcSeasonDomain* Default = MakeSeasonDomain(0);
	TestEqual(TEXT("forced default is effective"), Default->GetEffectiveSeason(), EAcSeason::Default);
	TestFalse(TEXT("Default leaves grassland's climate alone"), Default->IsSeasonalSnowClimate(Grassland, Holtburg));
	TestFalse(TEXT("Default leaves dirt's climate alone"), Default->IsSeasonalSnowClimate(PackedDirt, Holtburg));

	// The weather classifies each sample before settling, so the hold still works at a winter edge: walking out of
	// covered land, a blizzard holds while a third of the area is still covered instead of flipping per frame.
	TArray<EAcTerrainClimate> EdgeSamples;
	EdgeSamples.Init(EAcTerrainClimate::None, 25);
	for (int32 Index = 0; Index < 9; ++Index)
	{
		EdgeSamples[Index] = Winter->IsSeasonalSnowClimate(Grassland, Holtburg) ? EAcTerrainClimate::Snow
			: EAcTerrainClimate::None;
	}
	TestEqual(TEXT("held winter snow climate survives at the edge"), AcClimateSettle::Settle<EAcTerrainClimate>(
		EAcTerrainClimate::Snow, EdgeSamples, EAcTerrainClimate::None), EAcTerrainClimate::Snow);
	TestEqual(TEXT("held clear climate survives the same edge from the other side"),
		AcClimateSettle::Settle<EAcTerrainClimate>(EAcTerrainClimate::None, EdgeSamples, EAcTerrainClimate::None),
		EAcTerrainClimate::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonSnowFenceTest,
	"Mattekar.Seasons.SnowClimate.HistoryFence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonSnowFenceTest::RunTest(const FString&)
{
	constexpr uint32 Block = 0xA9B4;
	constexpr int32 GateTexelsPerBlock = AcSurfaceResponsePrivate::SnowSettlementTexelsPerBlock;
	constexpr int32 GateResolution = AcSurfaceResponsePrivate::SnowWindowBlocks * GateTexelsPerBlock;
	const float DepthTolerance = AcSurfaceMath::MaxDepth / 255.0f;

	UAcSeasonDomain* Season = MakeSeasonDomain(0);
	UAcSurfaceResponseDomain* Domain = NewObject<UAcSurfaceResponseDomain>();
	Domain->Season = Season;
	Domain->TerrainSnowDepthHistory.Init(0.0f, 65536);
	Domain->TerrainSnowHistoryTotalIntegral.Init(0.0, 65536);
	Domain->TerrainSnowHistoryFallIntegral.Init(0.0, 65536);
	Domain->TerrainSnowHistoryDryIntegral.Init(0.0, 65536);

	// A placement with powder on it, and a block the player left before the storm (its cursor is at 0).
	UAcSurfaceResponseDomain::FAcStaticSnowHistory Placement;
	Placement.DepthM = 0.1f;
	Domain->StaticSnowHistory.Add(1, Placement);
	Domain->StaticSnowGateCache.Add(Block, TArray<uint8>());
	Domain->bHaveSnowAnchor = false;

	// A storm falls for 50 s of a minute while the season is Default; then Winter is applied mid-storm.
	Domain->TerrainSnowTotalIntegral = 60.0;
	Domain->TerrainSnowFallIntegral = 50.0;
	Domain->TerrainSnowDryIntegral = 10.0;
	Season->PublishInputsForTesting(SeasonInputs(1));
	Domain->FenceSnowGateChange(true);
	TestEqual(TEXT("the change is fenced"), Domain->SeasonFences.Num(), 1);
	TestEqual(TEXT("the fence is the change's weather time"), Domain->SeasonFences[0].FallIntegral, 50.0);
	TestEqual(TEXT("the fence remembers Default held before it"), Domain->SeasonFences[0].SeasonBefore,
		static_cast<uint8>(EAcSeason::Default));
	TestTrue(TEXT("cached gates are dropped"), Domain->StaticSnowGateCache.IsEmpty());
	const UAcSurfaceResponseDomain::FAcStaticSnowHistory& Rebased = Domain->StaticSnowHistory.FindChecked(1);
	TestEqual(TEXT("a placement keeps its powder (no global reset)"), Rebased.DepthM, 0.1f);
	TestEqual(TEXT("a placement's cursor moves to the change"), Rebased.FallIntegral, 50.0);

	// Gate tiles are built in dry weather too (#9431), so losing the world drops them even with no snow buffer yet.
	Domain->SnowSettlementGateCache.Add(Block, TArray<uint8>());
	Domain->ReleaseSurfaceResources();
	TestTrue(TEXT("gate tiles built ahead of the snow are dropped with the world"), Domain->SnowSettlementGateCache.IsEmpty());

	// Five more seconds of snow under Winter, then the player walks back into the block, whose gate Winter opened.
	Domain->TerrainSnowTotalIntegral = 65.0;
	Domain->TerrainSnowFallIntegral = 55.0;
	Domain->bHaveSnowAnchor = true;
	Domain->SnowMinBlockX = static_cast<int32>((Block >> 8) & 0xff) - 1;
	Domain->SnowMinBlockY = static_cast<int32>(Block & 0xff) - 1;
	Domain->SnowGateCpu.Init(255, GateResolution * GateResolution);
	Domain->AdvanceTerrainSnowTile(Block, 1, 1);
	TestNearlyEqual(TEXT("only the snow after the change settles: no ghost deposit from the earlier storm"),
		Domain->TerrainSnowDepthHistory[Block], AcSurfaceMath::AccumPerSec * 5.0f, DepthTolerance);
	TestEqual(TEXT("the revisited block's cursor is current"), Domain->TerrainSnowHistoryFallIntegral[Block], 55.0);

	// Winter goes off: a second fence, remembering Winter, so a tile stale across it keeps Winter's snow (the
	// span settles through Winter's gate; AcSurfaceMath's fence asserts pin that arithmetic).
	Season->PublishInputsForTesting(SeasonInputs(0));
	Domain->FenceSnowGateChange(true);
	TestEqual(TEXT("Winter going off is fenced too"), Domain->SeasonFences.Num(), 2);
	TestEqual(TEXT("that fence remembers Winter held before it"), Domain->SeasonFences[1].SeasonBefore,
		static_cast<uint8>(EAcSeason::Winter));
	TestEqual(TEXT("the gates are Default's again"), Domain->SnowGateSeason, static_cast<uint8>(EAcSeason::Default));

	// Once no lazy record predates the changes, they are dropped and catch-up is exactly what it was before seasons.
	Domain->TerrainSnowHistoryTotalIntegral.Init(65.0, 65536);
	Domain->TerrainSnowTiles.Reset();
	Domain->PruneSeasonFences();
	TestTrue(TEXT("fences no cursor predates are pruned"), Domain->SeasonFences.IsEmpty());

	// A never-visited landblock (cursor 0) predates every change, so only the cap bounds the list; the collapsed
	// oldest span settles through Default's gate, never Winter's.
	Domain->TerrainSnowHistoryTotalIntegral.Init(0.0, 65536);
	const int32 Changes = UAcSurfaceResponseDomain::MaxSeasonFences + 2;
	for (int32 Index = 0; Index < Changes; ++Index)
	{
		const double At = 100.0 + Index;
		Domain->SeasonFences.Add({At, At, 0.0, static_cast<uint8>(Index % 2 == 0 ? EAcSeason::Winter : EAcSeason::Default)});
	}
	Domain->PruneSeasonFences();
	TestEqual(TEXT("the fence list is capped"), Domain->SeasonFences.Num(), UAcSurfaceResponseDomain::MaxSeasonFences);
	TestEqual(TEXT("the collapsed oldest span settles through Default's gate"), Domain->SeasonFences[0].SeasonBefore,
		static_cast<uint8>(EAcSeason::Default));
	TestEqual(TEXT("the newest changes are kept as they were"), Domain->SeasonFences.Last().TotalIntegral,
		100.0 + Changes - 1);
	return true;
}

#endif
