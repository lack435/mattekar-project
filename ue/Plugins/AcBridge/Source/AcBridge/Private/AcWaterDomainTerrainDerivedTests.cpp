// Issue #1164: terrain-derived water regions (the open sea / standing water) -- the runtime
// producer for landblocks the offline reconstruction has no ACWM region for. Split from
// AcWaterDomainTests.cpp to keep that file under the source-hygiene ceiling.
#include "AcUploadedMeshComponent.h"
#include "AcWaterDomain.h"
#include "AcWaterBuild.h"
#include "AcWaterDomainInternal.h"
#include "AcWaterDomainTestHelpers.h"
#include "AcWaterTerrainGrid.h"
#include "AcSeaSurfaceMesh.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerWaterFlow.h"
#include "AcSurfaceResponseDomain.h"
#include "Async/Async.h"
#include "MattekarRenditionSubsystem.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "Editor.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"

namespace
{
	FMattekarWaterPresentationResolution MakeDerivedWaterResolution(
		const TCHAR* CandidateIdentity, uint64 CatalogEpoch)
	{
		FMattekarWaterPresentationResolution Resolution;
		Resolution.TargetKey = {1, 7, 3, 1, 0, 0, 0, 1};
		Resolution.ProviderCandidateId = CandidateIdentity;
		Resolution.PackId = TEXT("water-domain-test");
		Resolution.Recipe = TEXT("water-domain-test-v1");
		Resolution.RecipeRevision = 1;
		Resolution.CatalogEpoch = CatalogEpoch;
		Resolution.ProviderRole = EMattekarRenditionPackRole::Base;
		Resolution.Requested = FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Classic);
		Resolution.Effective = Resolution.Requested;
		Resolution.Requested.Set(
			EMattekarRenditionFamily::Water, EMattekarRenditionChoiceV1::Restored);
		Resolution.Effective.Set(
			EMattekarRenditionFamily::Water, EMattekarRenditionChoiceV1::Restored);
		Resolution.RouteDefinitionPath = TEXT("/Game/Water/DA_Route.DA_Route");
		Resolution.RouteMaterialPath = TEXT("/Game/Water/M_Surface.M_Surface");
		Resolution.SurfaceResponseMaterialPath = TEXT("/Game/Water/M_Response.M_Response");
		Resolution.Family = EMattekarRenditionFamily::Water;
		Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Restored;
		return Resolution;
	}

	AActor* SpawnDerivedWaterTerrainActorForTesting(UWorld* World, UMaterialInterface* TerrainMaterial)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		AActor* Actor = World->SpawnActor<AActor>(
			AActor::StaticClass(), FTransform::Identity, Params);
		if (!Actor) { return nullptr; }
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Mesh->SetMaterial(0, TerrainMaterial);
		Mesh->RegisterComponent();
		return Actor;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPaintedWaterTest, "Mattekar.Water.Issue10251.PaintedWater",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPaintedWaterTest::RunTest(const FString&)
{
	using namespace AcWaterTerrainGrid;
	// West texels are sand with a little water, east texels water with a little sand.
	const uint8 Shore[4][2] = {{0x01, 0x11}, {0x11, 0x01}, {0x01, 0x11}, {0x11, 0x01}};
	const float Shares[4] = {0.1f, 0.1f, 0.1f, 0.1f};
	TestEqual(TEXT("the bank side"), PaintedWaterShare(Shore, Shares, 0.0f, 0.5f), 0.1f, 0.001f);
	TestEqual(TEXT("the water side"), PaintedWaterShare(Shore, Shares, 1.0f, 0.5f), 0.9f, 0.001f);
	TestEqual(TEXT("half way across"), PaintedWaterShare(Shore, Shares, 0.5f, 0.5f), 0.5f, 0.001f);
	const uint8 Water[4][2] = {{0x10, 0x14}, {0x14, 0x10}, {0x16, 0x11}, {0x12, 0x13}};
	TestEqual(TEXT("two kinds of water are all water"), PaintedWaterShare(Water, Shares, 0.3f, 0.7f), 1.0f, 0.001f);
	const uint8 Crowded[4][2] = {{0x01, 0x10}, {0x05, 0x11}, {0x01, 0x10}, {0x05, 0x11}};
	const float Third[4] = {0.3f, 0.3f, 0.3f, 0.3f};
	TestEqual(TEXT("water under two stronger types is not drawn"), PaintedWaterShare(Crowded, Third, 0.5f, 0.5f), 0.0f, 0.001f);
	TestFalse(TEXT("the dry bank shows no water"), IsPaintedWaterVisible(0.1f, 0.0f));
	TestTrue(TEXT("shallows show water"), IsPaintedWaterVisible(0.4f, 0.0f));
	TestFalse(TEXT("a road through water is dry"), IsPaintedWaterVisible(1.0f, 0.5f));
	TestTrue(TEXT("a road's faint edge is not"), IsPaintedWaterVisible(1.0f, 0.05f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterTerrainDerivedSeaSurfaceTest,
	"Mattekar.Water.Issue1164.TerrainDerivedSeaSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterTerrainDerivedSeaSurfaceTest::RunTest(const FString&)
{
	// Issue #1164: a landblock the offline reconstruction has no ACWM region for, whose terrain
	// record carries sea-typed vertices, gets a runtime-derived dedicated surface through the
	// same ownership transaction as an ACWT tile: planes and a flat sheet from the record, the
	// sea recipe, one shared body phase seed across landblocks, and a clean inverse.
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	TestNotNull(TEXT("editor world is available"), World);
	if (!World) { return false; }
	UMaterialInterface* TerrainMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat.M_AcTerrainSplat"));
	UMaterialInterface* WaterMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface"));
	TestNotNull(TEXT("terrain material was authored"), TerrainMaterial);
	TestNotNull(TEXT("dedicated water material was authored"), WaterMaterial);
	if (!TerrainMaterial || !WaterMaterial) { return false; }

	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("water"), TEXT("p0"),
		TEXT("contracts_v1")));
	TArray<uint8> Acwr, Acwb, Acwt, Acwm;
	FFileHelper::LoadFileToArray(Acwr, *FPaths::Combine(FixtureDirectory, TEXT("water_surface_registry.acwr")));
	FFileHelper::LoadFileToArray(Acwb, *FPaths::Combine(FixtureDirectory, TEXT("water_index.acwb")));
	FFileHelper::LoadFileToArray(Acwt, *FPaths::Combine(FixtureDirectory, TEXT("water_tiles.acwt")));
	FFileHelper::LoadFileToArray(Acwm, *FPaths::Combine(FixtureDirectory, TEXT("water_masks.acwm")));
	FString Error;
	const TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Group =
		FAcWaterArtifactGroup::Parse(Acwr, Acwb, Acwt, Acwm, Error);
	TestTrue(TEXT("fixture group validates"), Group.IsValid());
	if (!Group) { return false; }

	// Two adjacent landblocks the fixture ACWM does not bind (the sea beach neighbourhood of the
	// RESUME bookmarks, advanced until both are free).
	uint32 SeaA = 0x7865u;
	while (Group->GetMask().FindRegionByLandblock(SeaA) ||
		Group->GetMask().FindRegionByLandblock(SeaA + 0x100u))
	{
		SeaA += 0x100u;
	}
	const uint32 SeaB = SeaA + 0x100u; // +X neighbour

	// Synthetic terrain world: 9x9 records, 24 m cells, height index 0 = sea level, 1 = 10 m.
	constexpr int32 VD = 9;
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	Streamer->SetTerrainWorldForWaterTesting(VD, 24.0f, {0.0f, 10.0f});
	TArray<uint8> DeepHeights;
	TArray<uint8> DeepTypes;
	DeepHeights.Init(0, VD * VD);
	DeepTypes.Init(0x14, VD * VD);
	Streamer->SetTerrainRecordForWaterTesting(SeaA, DeepHeights, DeepTypes);
	// SeaB: the west half (vertex X < 4) is land 10 m up, the east half shallow sea at sea level.
	TArray<uint8> MixedHeights;
	TArray<uint8> MixedTypes;
	MixedHeights.SetNumZeroed(VD * VD);
	MixedTypes.SetNumZeroed(VD * VD);
	for (int32 X = 0; X < VD; ++X)
	{
		for (int32 Y = 0; Y < VD; ++Y)
		{
			MixedHeights[X * VD + Y] = X < 4 ? 1 : 0;
			MixedTypes[X * VD + Y] = X < 4 ? 0x01 : 0x12;
		}
	}
	Streamer->SetTerrainRecordForWaterTesting(SeaB, MixedHeights, MixedTypes);
	TestTrue(TEXT("a deep-sea record is terrain-derived water"), Streamer->HasTerrainDerivedWater(SeaA));
	TestTrue(TEXT("a mixed record is terrain-derived water"), Streamer->HasTerrainDerivedWater(SeaB));
	TestFalse(TEXT("a landblock without a record is not"), Streamer->HasTerrainDerivedWater(SeaA + 1u));

	// The flat sheet: every cell of an all-sea block; only cells with a water corner of the mixed
	// block, whose land corners (X = 3) take the neighbouring water height (sea level).
	TArray<FVector> Sheet;
	TArray<int32> Triangles;
	TestTrue(TEXT("deep-sea sheet builds"), AcWaterBuild::BuildTerrainDerivedSheet(Streamer->CaptureWaterTerrain(SeaA).View(), SeaA, Sheet, Triangles));
	TestEqual(TEXT("deep-sea sheet covers all 81 vertices"), Sheet.Num(), VD * VD);
	TestEqual(TEXT("deep-sea sheet covers all 64 cells"), Triangles.Num(), 64 * 6);
	TestTrue(TEXT("mixed sheet builds"), AcWaterBuild::BuildTerrainDerivedSheet(Streamer->CaptureWaterTerrain(SeaB).View(), SeaB, Sheet, Triangles));
	TestEqual(TEXT("mixed sheet covers the 40 cells with a water corner"), Triangles.Num(), 40 * 6);
	TestEqual(TEXT("mixed sheet uses the 6x9 corners of those cells"), Sheet.Num(), 6 * VD);
	bool bLevel = true;
	for (const FVector& P : Sheet)
	{
		bLevel &= FMath::IsNearlyZero(P.Z, 0.01);
	}
	TestTrue(TEXT("a land corner of a sea cell takes the sea height, not the bank"), bLevel);
	// Issue #1164 follow-up: a waterfall pool typed 0x16 FauxWaterRunning is water -- it derives a
	// sheet and a fresh-water type weight -- while 0x17 SeaSlime (rock) does not.
	{
		const uint32 Pool = SeaA + 0x200u;
		TArray<uint8> PoolTypes;
		PoolTypes.Init(0x16, VD * VD);
		Streamer->SetTerrainRecordForWaterTesting(Pool, DeepHeights, PoolTypes);
		TArray<uint8> SlimeTypes;
		SlimeTypes.Init(0x17, VD * VD);
		Streamer->SetTerrainRecordForWaterTesting(Pool + 1u, DeepHeights, SlimeTypes);
		TestTrue(TEXT("a FauxWaterRunning pool is terrain-derived water"),
			Streamer->HasTerrainDerivedWater(Pool));
		TestFalse(TEXT("SeaSlime is not water"), Streamer->HasTerrainDerivedWater(Pool + 1u));
		TArray<FVector> PoolSheet;
		TArray<int32> PoolTriangles;
		TestTrue(TEXT("the pool sheet builds"),
			AcWaterBuild::BuildTerrainDerivedSheet(Streamer->CaptureWaterTerrain(Pool).View(), Pool, PoolSheet, PoolTriangles));
		TestEqual(TEXT("the pool sheet covers every cell"), PoolTriangles.Num(), 64 * 6);
		TestTrue(TEXT("faux water carries a fresh-water type weight"),
			AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x16) > 0.0f &&
			AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x16) <
				AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x12) &&
			AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x17) == 0.0f);
	}
	// Issue #7686: inland freshwater (0x11) keeps gentle bank corners coplanar with the terrain
	// (0 < TerrainZ - WaterZ <= 400 cm) so sloped shore triangles never z-fight or crease, while
	// steep cliffs (> 400 cm) remain flat at pond level.
	{
		TStrongObjectPtr<UAcWorldStreamer> PondStreamer(NewObject<UAcWorldStreamer>());
		// Height index 0 = 0 m (pond surface), 1 = 2 m (gentle bank), 2 = 10 m (steep cliff).
		PondStreamer->SetTerrainWorldForWaterTesting(VD, 24.0f, {0.0f, 2.0f, 10.0f});
		const uint32 Pond = SeaA + 0x400u;
		TArray<uint8> PondTypes;
		PondTypes.Init(0x11, VD * VD);
		TArray<uint8> PondHeights;
		PondHeights.Init(0, VD * VD);
		// Vertex (0, 0) is a gentle +200 cm grass bank; vertex (8, 8) is a +1000 cm steep cliff.
		PondTypes[0] = 0x01;
		PondHeights[0] = 1;
		PondTypes[8 * VD + 8] = 0x01;
		PondHeights[8 * VD + 8] = 2;
		PondStreamer->SetTerrainRecordForWaterTesting(Pond, PondHeights, PondTypes);
		TArray<FVector> PondSheet;
		TArray<int32> PondTriangles;
		TestTrue(TEXT("inland pond sheet builds"),
			AcWaterBuild::BuildTerrainDerivedSheet(PondStreamer->CaptureWaterTerrain(Pond).View(), Pond, PondSheet, PondTriangles));
		TestEqual(TEXT("inland pond covers all 81 vertices"), PondSheet.Num(), VD * VD);
		TestTrue(TEXT("gentle inland bank stays coplanar with terrain"),
			FMath::IsNearlyEqual(PondSheet[0].Z, 200.0, 0.01));
		TestTrue(TEXT("steep inland cliff stays level at pond height"),
			FMath::IsNearlyEqual(PondSheet[8 * VD + 8].Z, 0.0, 0.01));
	}
	// Coverage / type weight at absolute positions: block SeaB starts at x = 0x79 * 19200 cm.
	const double BlockCm = 24.0 * 100.0 * (VD - 1);
	const double BX = static_cast<double>((SeaB >> 8) & 0xffu) * BlockCm;
	const double BY = static_cast<double>(SeaB & 0xffu) * BlockCm;
	float Land = -1.0f;
	float Weight = -1.0f;
	Streamer->SampleTerrainDerivedWater(BX + 6.5 * 2400.0, BY + 4.5 * 2400.0, Land, Weight);
	TestTrue(TEXT("open shallow sea is water"), FMath::IsNearlyZero(Land));
	TestTrue(TEXT("shallow sea carries the shallow type weight"),
		FMath::IsNearlyEqual(Weight, AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x12), 0.001f));
	Streamer->SampleTerrainDerivedWater(BX + 1.5 * 2400.0, BY + 4.5 * 2400.0, Land, Weight);
	TestTrue(TEXT("the bank is land"), FMath::IsNearlyEqual(Land, 1.0f));
	Streamer->SampleTerrainDerivedWater(BX + 3.5 * 2400.0, BY + 4.5 * 2400.0, Land, Weight);
	TestTrue(TEXT("the waterline cell ramps"), Land > 0.25f && Land < 0.75f);
	// Issue #1581: the water surface height a wading body is measured against follows the same
	// sheet rule: sea level over every water cell, including under the bank of the waterline
	// cell, and nothing over a cell with no water corner or over a landblock with no record.
	const double AX = static_cast<double>((SeaA >> 8) & 0xffu) * BlockCm;
	const double AY = static_cast<double>(SeaA & 0xffu) * BlockCm;
	float SurfaceCm = -1.0f;
	TestTrue(TEXT("the open sea has a water surface"),
		Streamer->GetWaterSurfaceHeightAtAcCm(AX + 4.5 * 2400.0, AY + 4.5 * 2400.0, SurfaceCm));
	TestTrue(TEXT("the sea surface is sea level"), FMath::IsNearlyZero(SurfaceCm, 0.01f));
	TestTrue(TEXT("the shallows have a water surface"),
		Streamer->GetWaterSurfaceHeightAtAcCm(BX + 6.5 * 2400.0, BY + 4.5 * 2400.0, SurfaceCm));
	TestTrue(TEXT("the shallows surface is sea level"), FMath::IsNearlyZero(SurfaceCm, 0.01f));
	TestTrue(TEXT("the waterline cell has a water surface under its bank"),
		Streamer->GetWaterSurfaceHeightAtAcCm(BX + 3.2 * 2400.0, BY + 4.5 * 2400.0, SurfaceCm));
	TestTrue(TEXT("the waterline surface stays level, not the bank height"),
		FMath::IsNearlyZero(SurfaceCm, 0.01f));
	TestFalse(TEXT("a cell of dry bank has no water surface"),
		Streamer->GetWaterSurfaceHeightAtAcCm(BX + 1.5 * 2400.0, BY + 4.5 * 2400.0, SurfaceCm));
	TestFalse(TEXT("a landblock without a record has no water surface"),
		Streamer->GetWaterSurfaceHeightAtAcCm(AX + 4.5 * 2400.0, AY - 0.5 * 2400.0, SurfaceCm));
	TestTrue(TEXT("deep sea outranks the shallows in the type weight"),
		AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x14) >
		AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x12) &&
		AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x12) >
		AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x11) &&
		AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x01) == 0.0f);

	// The visible handoff, end to end, on both blocks.
	AActor* TerrainA = SpawnDerivedWaterTerrainActorForTesting(World, TerrainMaterial);
	AActor* TerrainB = SpawnDerivedWaterTerrainActorForTesting(World, TerrainMaterial);
	TestNotNull(TEXT("terrain owner A allocates"), TerrainA);
	TestNotNull(TEXT("terrain owner B allocates"), TerrainB);
	if (!TerrainA || !TerrainB) { return false; }
	TStrongObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse(
		NewObject<UAcSurfaceResponseDomain>());
	TStrongObjectPtr<UAcWaterDomain> Domain(NewObject<UAcWaterDomain>());
	Streamer->SetTerrainActorForWaterTesting(SeaA, TerrainA, 77);
	Streamer->SetTerrainActorForWaterTesting(SeaB, TerrainB, 77);
	Domain->InitializeVisibleHandoffForTesting(World, Streamer.Get(), SurfaceResponse.Get());
	FMattekarWaterPresentationResolution Resolution =
		MakeDerivedWaterResolution(TEXT("water-terrain-derived-sea"), 91);
	Resolution.RouteDefinitionPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/DA_AcWaterRoute_Restored.DA_AcWaterRoute_Restored");
	Resolution.RouteMaterialPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface");
	Resolution.SurfaceResponseMaterialPath = Resolution.RouteMaterialPath;
	TestTrue(TEXT("dedicated candidate commits"),
		Domain->CommitResolvedCandidate(Resolution, Acwr, Acwb, Acwt, Acwm, Error));
	// #8123: winter litter follows the frost sheet only where the water is terrain-derived.
	TestTrue(TEXT("a block without an ACWM region uses terrain-derived water"), Domain->UsesTerrainDerivedWater(SeaA));
	TArray<FAcWaterDigest> MaskRegions;
	Group->GetMask().GetRegionIds(MaskRegions);
	if (const FAcWaterMaskRegionV1* Masked = MaskRegions.IsEmpty() ? nullptr : Group->GetMask().FindRegion(MaskRegions[0]))
	{
		TestFalse(TEXT("an ACWM-bound block does not"), Domain->UsesTerrainDerivedWater(Masked->BoundLandblock));
	}
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{SeaA, SeaB});
	TestTrue(TEXT("deep-sea block commits a terrain-derived dedicated surface"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, SeaA));
	TestTrue(TEXT("mixed block commits a terrain-derived dedicated surface"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, SeaB));
	float FloatingHeight = -1.0f;
	TestTrue(TEXT("the shallow side admits small floating details"),
		Domain->TryGetFlatWaterHeight(SeaB, FVector2D(BX + 6.5 * 2400.0, -BY - 4.5 * 2400.0), FloatingHeight));
	TestEqual(TEXT("floating details use the shallow sheet height"), FloatingHeight, 0.0f);
	TestFalse(TEXT("the dry side of the same sheet stays clear"),
		Domain->TryGetFlatWaterHeight(SeaB, FVector2D(BX + 1.5 * 2400.0, -BY - 4.5 * 2400.0), FloatingHeight));
	TestTrue(TEXT("the sheet is drawn over the open shallows"),
		Domain->IsSheetDrawnAt(FVector2D(BX + 6.5 * 2400.0, -BY - 4.5 * 2400.0)));
	TestTrue(TEXT("the sea's sheet reaches in toward the shore"),
		Domain->IsSheetDrawnAt(FVector2D(BX + 3.8 * 2400.0, -BY - 4.5 * 2400.0)));
	TestFalse(TEXT("the sheet is not drawn on the bank of the waterline cell"),
		Domain->IsSheetDrawnAt(FVector2D(BX + 3.2 * 2400.0, -BY - 4.5 * 2400.0)));
	TestTrue(TEXT("staged regions are marked terrain-derived"),
		Domain->IsTerrainDerivedLandblockForTesting(SeaA) &&
		Domain->IsTerrainDerivedLandblockForTesting(SeaB));
	TestEqual(TEXT("staging stats count both derived regions"),
		Domain->GetStagingStats().TerrainDerivedLandblockCount, 2);
	TestTrue(TEXT("derived sheets carry no collision, overlap, or navigation authority"),
		Domain->DedicatedComponentsArePresentationOnlyForTesting(SeaA));
	// #8140: a flat sheet's own displaced crests occluded its flat bounds, so the tile flickered out.
	TestTrue(TEXT("derived water section bounds cover the wave displacement"),
		Domain->GetDedicatedMinWaterSectionHalfHeightForTesting(SeaA) >= AcSeaSurfaceMesh::WaveBoundsPadCm);
	float Crest = -1.0f;
	TestTrue(TEXT("derived MID exposes the wave crest"),
		Domain->GetDedicatedComponentScalarForTesting(SeaA, TEXT("WaterWaveCrestTroughCm"), Crest));
	TestEqual(TEXT("derived regions run the sea recipe"), Crest,
		UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(8));
	float Foam = -1.0f;
	Domain->GetDedicatedComponentScalarForTesting(SeaA, TEXT("WaterFoamClassGate"), Foam);
	TestEqual(TEXT("derived regions carry the full foam band"), Foam, 1.0f);
	float SeedA = -1.0f;
	float SeedB = -2.0f;
	Domain->GetDedicatedComponentScalarForTesting(SeaA, TEXT("WaterBodyPhaseSeed"), SeedA);
	Domain->GetDedicatedComponentScalarForTesting(SeaB, TEXT("WaterBodyPhaseSeed"), SeedB);
	TestEqual(TEXT("every derived region shares one body phase seed (continuous swell)"), SeedA, SeedB);
	Domain->UpdateDedicatedSurfaceResponseBindingsForTesting();
	float NeighborPosX = -1.0f;
	TestTrue(TEXT("derived MID exposes the +X neighbour owner"),
		Domain->GetDedicatedComponentScalarForTesting(SeaA, TEXT("WaterNeighborPosX"), NeighborPosX));
	TestEqual(TEXT("an adjacent derived region is a same-body dedicated neighbour"), NeighborPosX, 1.0f);
	TArray<FAcWaterBodyStatusV1> Bodies;
	Domain->GetWaterBodyStatus(Bodies);
	const FAcWaterBodyStatusV1* Derived = Bodies.FindByPredicate(
		[](const FAcWaterBodyStatusV1& Body)
		{
			return Body.BodyId == UAcWorldStreamer::TerrainDerivedWaterBodyId();
		});
	TestNotNull(TEXT("body status reports the terrain-derived body"), Derived);
	if (Derived)
	{
		TestEqual(TEXT("both resident derived regions are dedicated"), Derived->DedicatedRegions, 2);
		TestEqual(TEXT("the derived body reads fully dedicated"),
			Derived->Effective, EAcWaterBodyCoverageV1::DedicatedRestored);
	}

	// Issue #8567: far sea uses a coarse unsubdivided wave-free mesh + MI_AcWaterSurface_Far at
	// quality-scaled distances (Low < Medium < High < Ultra) with hysteresis.
	{
		const AcWaterDomainInternal::FAcFarSeaDistanceRangeCm LowRange =
			AcWaterDomainInternal::ComputeFarSeaDistanceRangeCm(EAcWaterQuality::Low, -1.0f);
		const AcWaterDomainInternal::FAcFarSeaDistanceRangeCm MedRange =
			AcWaterDomainInternal::ComputeFarSeaDistanceRangeCm(EAcWaterQuality::Medium, -1.0f);
		const AcWaterDomainInternal::FAcFarSeaDistanceRangeCm HighRange =
			AcWaterDomainInternal::ComputeFarSeaDistanceRangeCm(EAcWaterQuality::High, -1.0f);
		const AcWaterDomainInternal::FAcFarSeaDistanceRangeCm UltraRange =
			AcWaterDomainInternal::ComputeFarSeaDistanceRangeCm(EAcWaterQuality::Ultra, -1.0f);
		TestTrue(TEXT("far sea cutoffs scale monotonically with quality"),
			LowRange.EnterFarCm < MedRange.EnterFarCm &&
			MedRange.EnterFarCm < HighRange.EnterFarCm &&
			HighRange.EnterFarCm < UltraRange.EnterFarCm);
		TestTrue(TEXT("far sea hysteresis keeps exit strictly below enter"),
			LowRange.ExitFarCm < LowRange.EnterFarCm && LowRange.FadeStartCm < LowRange.FadeEndCm);
		const AcWaterDomainInternal::FAcFarSeaDistanceRangeCm ZeroRange =
			AcWaterDomainInternal::ComputeFarSeaDistanceRangeCm(EAcWaterQuality::High, 0.0f);
		TestTrue(TEXT("zero-distance override keeps exit strictly below zero"),
			ZeroRange.EnterFarCm == 0.0f && ZeroRange.ExitFarCm < 0.0f);

		const int32 NearTris = Domain->GetDedicatedSeaTriangleCountForTesting(SeaA, false);
		const int32 FarTris = Domain->GetDedicatedSeaTriangleCountForTesting(SeaA, true);
		TestTrue(TEXT("coarse far sea mesh has far fewer triangles than subdivided near sea"),
			FarTris > 0 && NearTris > FarTris * 10);
		TestFalse(TEXT("MI_AcWaterSurface_Far strips WorldPositionOffset"),
			Domain->DoesFarSeaMaterialUseWpoForTesting(SeaA));

		Domain->SetWaterQuality(EAcWaterQuality::Low);
		const double SeaAMinX = static_cast<double>((SeaA >> 8) & 0xFFu) * 19200.0;
		const double SeaAMinY = static_cast<double>(SeaA & 0xFFu) * 19200.0;
		// Camera right inside SeaA: must stay on near subdivided mesh.
		Domain->SetCameraSampleForTesting(true, FVector(SeaAMinX + 9600.0, -(SeaAMinY + 9600.0), 500.0));
		Domain->UpdateSeaMeshLodsForTesting();
		TestFalse(TEXT("nearby sea tile uses near subdivided mesh"),
			Domain->IsUsingFarSeaLodForTesting(SeaA));
		// Camera 350 m west of SeaA (past Low 270 m enter threshold): swaps to coarse far mesh.
		Domain->SetCameraSampleForTesting(true, FVector(SeaAMinX - 35000.0, -(SeaAMinY + 9600.0), 500.0));
		Domain->UpdateSeaMeshLodsForTesting();
		TestTrue(TEXT("distant sea tile swaps to coarse far mesh at Low"),
			Domain->IsUsingFarSeaLodForTesting(SeaA));
		// Inside hysteresis band (250 m, between 230 m exit and 270 m enter): stays far.
		Domain->SetCameraSampleForTesting(true, FVector(SeaAMinX - 25000.0, -(SeaAMinY + 9600.0), 500.0));
		Domain->UpdateSeaMeshLodsForTesting();
		TestTrue(TEXT("hysteresis holds far sea inside dead band"),
			Domain->IsUsingFarSeaLodForTesting(SeaA));
		// Switching to High (500 m exit) at 250 m brings the tile back to near immediately.
		Domain->SetWaterQuality(EAcWaterQuality::High);
		TestFalse(TEXT("raising quality restores near sea within High cutoff"),
			Domain->IsUsingFarSeaLodForTesting(SeaA));
		// Zero-distance override must hold far LOD without toggling when camera is inside SeaA (Dist == 0).
		if (IConsoleVariable* FarDistVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.water.FarSeaDistanceM")))
		{
			const float SavedFarDist = FarDistVar->GetFloat();
			FarDistVar->Set(0.0f, ECVF_SetByCode);
			Domain->SetCameraSampleForTesting(true, FVector(SeaAMinX + 9600.0, -(SeaAMinY + 9600.0), 500.0));
			Domain->UpdateSeaMeshLodsForTesting();
			TestTrue(TEXT("zero-distance override enters far sea at Dist == 0"),
				Domain->IsUsingFarSeaLodForTesting(SeaA));
			Domain->UpdateSeaMeshLodsForTesting();
			TestTrue(TEXT("zero-distance override holds far sea on consecutive update at Dist == 0"),
				Domain->IsUsingFarSeaLodForTesting(SeaA));
			FarDistVar->Set(SavedFarDist, ECVF_SetByCode);
		}
		Domain->SetCameraSampleForTesting(false, FVector::ZeroVector);
	}

	// WorldGone (bridge loss) must release the derived DedicatedWater cursor even though it skips
	// the terrain restore: re-staging the SAME synthetic region afterwards has to commit again,
	// which requires that cursor to be free.
	Domain->OnBridgeLost();
	TestFalse(TEXT("WorldGone releases the derived owner"), Domain->HasDedicatedLandblock(SeaA));
	FWaterRainRouteHandleV1 Probe;
	TestTrue(TEXT("WorldGone freed the derived rain-route cursor"),
		SurfaceResponse->RegisterTerrainDerivedWaterRainRoute(
			Group->GetMask().GetArtifactIdentity(),
			UAcWorldStreamer::TerrainDerivedWaterRegionId(SeaA), Probe));
	SurfaceResponse->UnregisterWaterRainRoute(Probe);
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{SeaA, SeaB});
	TestTrue(TEXT("the same derived region commits again after WorldGone"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, SeaA));
	// WorldGone leaves both blocks' textures in place; only a block that committed again gives its own back below.
	TestTrue(TEXT("the neighbor commits again after WorldGone"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, SeaB));

	Domain->ClearResolvedCandidateForTesting();
	TestFalse(TEXT("inverse releases the derived owner"), Domain->HasDedicatedLandblock(SeaA));
	TestTrue(TEXT("inverse frees the derived rain-route cursor"),
		SurfaceResponse->RegisterTerrainDerivedWaterRainRoute(
			Group->GetMask().GetArtifactIdentity(),
			UAcWorldStreamer::TerrainDerivedWaterRegionId(SeaA), Probe));
	SurfaceResponse->UnregisterWaterRainRoute(Probe);
	TestEqual(TEXT("inverse releases the ownership textures"),
		Streamer->GetWaterOwnershipResourceCount(), 0);
	TestFalse(TEXT("inverse leaves no live surface handle"),
		SurfaceResponse->HasLiveWaterSurfaceHandles());

	Domain->Deinitialize();
	TerrainA->Destroy();
	TerrainB->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterTerrainDerivedTypeWeightDilationTest,
	"Mattekar.Water.Issue8445.TypeWeightDilation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterTerrainDerivedTypeWeightDilationTest::RunTest(const FString&)
{
	// Issue #8445: terrain-derived TypeWeight dilates outward into adjacent dry derived texels so
	// bilinear filtering across a sea-to-dry cell edge never crosses the freshwater shore-ice band
	// (0.26..0.32), while freshwater banks keep 77 and dry non-derived neighbours never bleed 255.
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	TestNotNull(TEXT("editor world is available"), World);
	if (!World) { return false; }
	UMaterialInterface* TerrainMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat.M_AcTerrainSplat"));
	TestNotNull(TEXT("terrain material was authored"), TerrainMaterial);
	if (!TerrainMaterial) { return false; }

	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("water"), TEXT("p0"),
		TEXT("contracts_v1")));
	TArray<uint8> Acwr, Acwb, Acwt, Acwm;
	FFileHelper::LoadFileToArray(Acwr, *FPaths::Combine(FixtureDirectory, TEXT("water_surface_registry.acwr")));
	FFileHelper::LoadFileToArray(Acwb, *FPaths::Combine(FixtureDirectory, TEXT("water_index.acwb")));
	FFileHelper::LoadFileToArray(Acwt, *FPaths::Combine(FixtureDirectory, TEXT("water_tiles.acwt")));
	FFileHelper::LoadFileToArray(Acwm, *FPaths::Combine(FixtureDirectory, TEXT("water_masks.acwm")));
	FString Error;
	const TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Group =
		FAcWaterArtifactGroup::Parse(Acwr, Acwb, Acwt, Acwm, Error);
	TestTrue(TEXT("fixture group validates"), Group.IsValid());
	if (!Group) { return false; }

	uint32 SeaBlock = 0x7965u;
	while (Group->GetMask().FindRegionByLandblock(SeaBlock))
	{
		SeaBlock += 0x100u;
	}
	uint32 FreshBlock = SeaBlock + 0x200u;
	while (Group->GetMask().FindRegionByLandblock(FreshBlock) ||
		Group->GetMask().FindRegionByLandblock(FreshBlock - 0x100u))
	{
		FreshBlock += 0x100u;
	}

	constexpr int32 VertexDim = 9;
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	Streamer->SetTerrainWorldForWaterTesting(VertexDim, 24.0f, {0.0f, 1.0f});

	// Sea coast: X < 4 dry desert sand (0x0A), X >= 4 shallow still sea (0x13, TypeWeight 0.40 -> 102).
	// Waterline cell is X = 3..4 (texels 48..63 of 128); dry sand cells are X = 0..2 (texels 0..47).
	TArray<uint8> Heights;
	TArray<uint8> SeaTypes;
	TArray<uint8> FreshTypes;
	Heights.Init(0, VertexDim * VertexDim);
	SeaTypes.SetNumZeroed(VertexDim * VertexDim);
	FreshTypes.SetNumZeroed(VertexDim * VertexDim);
	for (int32 X = 0; X < VertexDim; ++X)
	{
		for (int32 Y = 0; Y < VertexDim; ++Y)
		{
			SeaTypes[X * VertexDim + Y] = X < 4 ? 0x0A : 0x13;
			FreshTypes[X * VertexDim + Y] = X < 4 ? 0x01 : 0x11;
		}
	}
	Streamer->SetTerrainRecordForWaterTesting(SeaBlock, Heights, SeaTypes);
	Streamer->SetTerrainRecordForWaterTesting(FreshBlock, Heights, FreshTypes);

	AActor* SeaTerrain = SpawnDerivedWaterTerrainActorForTesting(World, TerrainMaterial);
	AActor* FreshTerrain = SpawnDerivedWaterTerrainActorForTesting(World, TerrainMaterial);
	auto DestroyTerrains = [&]()
	{
		if (SeaTerrain)
		{
			SeaTerrain->Destroy();
			SeaTerrain = nullptr;
		}
		if (FreshTerrain)
		{
			FreshTerrain->Destroy();
			FreshTerrain = nullptr;
		}
	};
	TestNotNull(TEXT("sea terrain actor allocates"), SeaTerrain);
	TestNotNull(TEXT("fresh terrain actor allocates"), FreshTerrain);
	if (!SeaTerrain || !FreshTerrain)
	{
		DestroyTerrains();
		return false;
	}
	Streamer->SetTerrainActorForWaterTesting(SeaBlock, SeaTerrain, 11);
	Streamer->SetTerrainActorForWaterTesting(FreshBlock, FreshTerrain, 11);

	const uint8 ExpectedSea = static_cast<uint8>(
		FMath::RoundToInt(255.0f * AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x13)));
	const uint8 ExpectedFresh = static_cast<uint8>(
		FMath::RoundToInt(255.0f * AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(0x11)));

	// 1) Sea coastline: 4 dry texels outside the cell boundary inherit sea weight (102); further dry
	//    texels remain 0.
	{
		FAcWaterTerrainOwnershipBindingV1 Binding;
		const bool bPrepared =
			Streamer->PrepareTerrainDerivedWaterBinding(*Group, SeaBlock, 1, Binding, Error) &&
			AcWaterBuild::FillTerrainDerivedCoverage(Streamer->CaptureWaterTerrain(SeaBlock).View(), Binding);
		TestTrue(TEXT("sea binding prepares"), bPrepared);
		if (!bPrepared)
		{
			DestroyTerrains();
			return false;
		}
		TArray<uint8> CoverageValidity;
		TArray<uint8> RouteBoundary;
		TArray<uint8> ShoreBand;
		TArray<uint8> TypeWeight;
		const bool bBuilt = Streamer->BuildPaddedWaterOwnershipPlanesForTesting(
			Binding, *Group, CoverageValidity, RouteBoundary, ShoreBand, Error, &TypeWeight);
		TestTrue(TEXT("sea padded planes build"), bBuilt);
		const int32 GridSide = static_cast<int32>(Binding.GridSide);
		const int32 Gutter = AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
		const int32 PaddedSide = GridSide + 2 * Gutter;
		const bool bExpectedSize = bBuilt && TypeWeight.Num() == PaddedSide * PaddedSide;
		TestTrue(TEXT("sea TypeWeight plane matches padded dimensions"), bExpectedSize);
		if (!bExpectedSize)
		{
			DestroyTerrains();
			return false;
		}
		const int32 MidRow = Gutter + GridSide / 2;
		const int32 WaterEdgeCol = Gutter + (GridSide * 3) / 8; // first texel of cell X = 3..4
		TestEqual(TEXT("waterline edge carries shallow sea weight"),
			TypeWeight[MidRow * PaddedSide + WaterEdgeCol], ExpectedSea);
		for (int32 Offset = 1; Offset <= 4; ++Offset)
		{
			TestEqual(FString::Printf(TEXT("dry texel -%d from sea cell edge inherits sea weight"), Offset),
				TypeWeight[MidRow * PaddedSide + (WaterEdgeCol - Offset)], ExpectedSea);
		}
		TestEqual(TEXT("far dry desert texel stays zero"),
			TypeWeight[MidRow * PaddedSide + (WaterEdgeCol - 6)], static_cast<uint8>(0));
	}

	// 2) Freshwater bank: 4 dry texels outside the cell boundary inherit freshwater weight (77), and
	//    the empty non-derived west neighbour (TypeWeight 255, coverage 0) does not bleed 255 in.
	{
		FAcWaterTerrainOwnershipBindingV1 Binding;
		const bool bPrepared =
			Streamer->PrepareTerrainDerivedWaterBinding(*Group, FreshBlock, 1, Binding, Error) &&
			AcWaterBuild::FillTerrainDerivedCoverage(Streamer->CaptureWaterTerrain(FreshBlock).View(), Binding);
		TestTrue(TEXT("freshwater binding prepares"), bPrepared);
		if (!bPrepared)
		{
			DestroyTerrains();
			return false;
		}
		TArray<uint8> CoverageValidity;
		TArray<uint8> RouteBoundary;
		TArray<uint8> ShoreBand;
		TArray<uint8> TypeWeight;
		const bool bBuilt = Streamer->BuildPaddedWaterOwnershipPlanesForTesting(
			Binding, *Group, CoverageValidity, RouteBoundary, ShoreBand, Error, &TypeWeight);
		TestTrue(TEXT("freshwater padded planes build"), bBuilt);
		const int32 GridSide = static_cast<int32>(Binding.GridSide);
		const int32 Gutter = AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
		const int32 PaddedSide = GridSide + 2 * Gutter;
		const bool bExpectedSize = bBuilt && TypeWeight.Num() == PaddedSide * PaddedSide;
		TestTrue(TEXT("freshwater TypeWeight plane matches padded dimensions"), bExpectedSize);
		if (!bExpectedSize)
		{
			DestroyTerrains();
			return false;
		}
		const int32 MidRow = Gutter + GridSide / 2;
		const int32 WaterEdgeCol = Gutter + (GridSide * 3) / 8;
		TestEqual(TEXT("freshwater edge carries freshwater weight"),
			TypeWeight[MidRow * PaddedSide + WaterEdgeCol], ExpectedFresh);
		for (int32 Offset = 1; Offset <= 4; ++Offset)
		{
			TestEqual(FString::Printf(TEXT("dry texel -%d from freshwater edge keeps freshwater weight"), Offset),
				TypeWeight[MidRow * PaddedSide + (WaterEdgeCol - Offset)], ExpectedFresh);
		}
		TestEqual(TEXT("derived dry texel beside empty non-derived neighbour stays zero (no 255 bleed)"),
			TypeWeight[MidRow * PaddedSide + Gutter], static_cast<uint8>(0));
	}

	DestroyTerrains();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterWorkerBuildTest,
	"Mattekar.Water.Issue9361.WorkerBuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A block built from the copied neighbourhood matches one built from the whole world, for a sea, a
// river and a shore block, and its sections match the ones the engine makes from the same sheet.
bool FAcWaterWorkerBuildTest::RunTest(const FString&)
{
	const FString Fixture = FPaths::ProjectDir() / TEXT("../tests/water/p0/contracts_v1");
	TArray<uint8> Acwr, Acwb, Acwt, Acwm;
	FFileHelper::LoadFileToArray(Acwr, *(Fixture / TEXT("water_surface_registry.acwr")));
	FFileHelper::LoadFileToArray(Acwb, *(Fixture / TEXT("water_index.acwb")));
	FFileHelper::LoadFileToArray(Acwt, *(Fixture / TEXT("water_tiles.acwt")));
	FFileHelper::LoadFileToArray(Acwm, *(Fixture / TEXT("water_masks.acwm")));
	FString Error;
	const TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Group =
		FAcWaterArtifactGroup::Parse(Acwr, Acwb, Acwt, Acwm, Error);
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	UMaterialInterface* TerrainMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat.M_AcTerrainSplat"));
	if (!TestTrue(TEXT("fixture, world and terrain material load"), Group.IsValid() && World && TerrainMaterial))
	{
		return false;
	}
	// Columns 0x40..0x46 are sea, 0x47 the coast (land from x = 4), then land with a river along y = 4.
	constexpr int32 VertexDim = 9;
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	AcWaterBuild::FTerrain Whole;
	Whole.VertexDim = VertexDim;
	Whole.CellSizeM = 24.0f;
	Whole.HeightTable = {0.0f, 1.0f, 2.0f, 6.0f};
	Streamer->SetTerrainWorldForWaterTesting(VertexDim, Whole.CellSizeM, Whole.HeightTable);
	for (uint32 Column = 0x40u; Column <= 0x4Eu; ++Column)
	{
		for (uint32 Row = 0x90u; Row <= 0x9Au; ++Row)
		{
			TArray<uint8> Heights;
			TArray<uint8> Types;
			FAcLandblockTerrain Record;
			for (int32 X = 0; X < VertexDim; ++X)
			{
				for (int32 Y = 0; Y < VertexDim; ++Y)
				{
					const bool bSea = Column < 0x47u || (Column == 0x47u && X < 4);
					const bool bRiver = !bSea && FMath::Abs(Y - 4) <= 1;
					// Swamp and sand banks, and water depths that differ block to block.
					Types.Add(bSea ? (((Column + Row) & 1u) != 0u ? 0x14 : 0x12) : bRiver ? 0x10 : (Row & 1u) != 0u ? 0x18 : 0x0A);
					Heights.Add(static_cast<uint8>(bSea ? 0 : bRiver ? 1 : 2 + (X * 3 + Y) % 2));
					Record.Height.Add(Heights.Last());
					Record.Terrain.Add(static_cast<uint16>(Types.Last() << 2));
				}
			}
			const uint32 Landblock = (Column << 8) | Row;
			Streamer->SetTerrainRecordForWaterTesting(Landblock, Heights, Types);
			Whole.World.Add(Landblock, MoveTemp(Record));
		}
	}
	Streamer->BuildRiverFlowForWaterTesting();
	AcWorldStreamerWaterFlow::BuildRiverFlowField(Whole.World, Whole.HeightTable, VertexDim, Whole.RiverFlow);
	TestTrue(TEXT("the river flows"), !Whole.RiverFlow.IsEmpty());

	struct FBlock
	{
		const TCHAR* Name;
		uint32 Landblock;
		bool bSea;
		bool bShore;
	};
	for (const FBlock& Block : {FBlock{TEXT("sea"), 0x4295u, true, false}, FBlock{TEXT("shore"), 0x4795u, true, true},
		FBlock{TEXT("river"), 0x4B95u, false, true}})
	{
		AActor* TerrainActor = SpawnDerivedWaterTerrainActorForTesting(World, TerrainMaterial);
		ON_SCOPE_EXIT { TerrainActor->Destroy(); };
		Streamer->SetTerrainActorForWaterTesting(Block.Landblock, TerrainActor, 11);
		FAcWaterTerrainOwnershipBindingV1 Binding;
		if (!TestTrue(FString::Printf(TEXT("%s binding prepares: %s"), Block.Name, *Error),
			Streamer->PrepareTerrainDerivedWaterBinding(*Group, Block.Landblock, 1, Binding, Error)))
		{
			continue;
		}
		AcWaterBuild::FPlanes Planes[2];
		AcWaterBuild::FSurface Surfaces[2];
		const AcWaterBuild::FTerrain Copied = Streamer->CaptureWaterTerrain(Block.Landblock);
		const AcWaterBuild::FTerrain* Terrains[2] = {&Copied, &Whole};
		bool bBuilt = true;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			bBuilt &= AcWaterBuild::FillTerrainDerivedCoverage(Terrains[Index]->View(), Binding) &&
				AcWaterBuild::BuildPlanes(*Terrains[Index], Binding, *Group, Planes[Index], Error) &&
				AcWaterBuild::BuildTerrainDerivedSurface(Terrains[Index]->View(), Binding, Block.bSea,
					Planes[Index].SurfProximity, Surfaces[Index], Error);
		}
		if (!TestTrue(FString::Printf(TEXT("%s block builds: %s"), Block.Name, *Error), bBuilt))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s planes match"), Block.Name),
			Planes[0].Coverage == Planes[1].Coverage && Planes[0].Boundary == Planes[1].Boundary &&
			Planes[0].Shore == Planes[1].Shore && Planes[0].SurfProximity == Planes[1].SurfProximity);
		TestEqual(FString::Printf(TEXT("%s has a shore"), Block.Name), !Planes[0].SurfProximity.IsEmpty(), Block.bShore);

		const auto Matches = [](const FProcMeshSection& A, const FProcMeshSection& B)
		{
			bool bMatches = A.ProcIndexBuffer == B.ProcIndexBuffer && A.ProcVertexBuffer.Num() == B.ProcVertexBuffer.Num() &&
				A.SectionLocalBox == B.SectionLocalBox && A.bEnableCollision == B.bEnableCollision;
			for (int32 Index = 0; bMatches && Index < A.ProcVertexBuffer.Num(); ++Index)
			{
				const FProcMeshVertex& Va = A.ProcVertexBuffer[Index];
				const FProcMeshVertex& Vb = B.ProcVertexBuffer[Index];
				bMatches = Va.Position == Vb.Position && Va.Normal == Vb.Normal && Va.UV0 == Vb.UV0 && Va.UV1 == Vb.UV1 &&
					Va.UV2 == Vb.UV2 && Va.UV3 == Vb.UV3 && Va.Color == Vb.Color &&
					Va.Tangent.TangentX == Vb.Tangent.TangentX && Va.Tangent.bFlipTangentY == Vb.Tangent.bFlipTangentY;
			}
			return bMatches;
		};
		const AcWaterBuild::FMesh& Mesh = Surfaces[0].Meshes[0];
		TestTrue(FString::Printf(TEXT("%s meshes match"), Block.Name),
			Matches(Mesh.Near, Surfaces[1].Meshes[0].Near) && Matches(Mesh.Far, Surfaces[1].Meshes[0].Far) &&
			Matches(Mesh.Spray, Surfaces[1].Meshes[0].Spray) && Surfaces[0].BaseZcm == Surfaces[1].BaseZcm);
		TestEqual(FString::Printf(TEXT("%s has a far mesh"), Block.Name), !Mesh.Far.ProcVertexBuffer.IsEmpty(), Block.bSea);
		TestEqual(FString::Printf(TEXT("%s has spray"), Block.Name),
			!Mesh.Spray.ProcVertexBuffer.IsEmpty(), Block.bSea && Block.bShore);

		TArray<FVector> Positions;
		TArray<FVector> Normals;
		TArray<FVector2D> UVs;
		TArray<int32> Triangles;
		AcWaterBuild::BuildTerrainDerivedSheet(Whole.View(), Block.Landblock, Positions, Triangles);
		const double Side = Binding.MaximumXcm - Binding.MinimumXcm;
		for (FVector& Position : Positions)
		{
			const FVector2D Local(Position.X - Binding.MinimumXcm, Position.Y - Binding.MinimumYcm);
			Position = FVector(Local.X, -Local.Y, Position.Z);
			Normals.Add(FVector::UpVector);
			UVs.Emplace(Local.X / Side, Local.Y / Side);
		}
		if (Block.bSea)
		{
			AcSeaSurfaceMesh::Subdivide(Positions, Normals, UVs, Triangles, Planes[1].SurfProximity);
		}
		UProceduralMeshComponent* Engine = NewObject<UProceduralMeshComponent>();
		Engine->CreateMeshSection(0, Positions, Triangles, Normals, UVs, {}, {}, false);
		AcSeaSurfaceMesh::PadWaveBounds(*Engine->GetProcMeshSection(0));
		TestTrue(FString::Printf(TEXT("%s section matches the engine's"), Block.Name),
			Matches(Mesh.Near, *Engine->GetProcMeshSection(0)));

		// Packed on a worker, as the water domain does.
		Async(EAsyncExecution::ThreadPool, [&Surfaces]() { AcWaterBuild::PackSurface(Surfaces[0]); }).Wait();
		AcWaterBuild::FMesh& Packed = Surfaces[0].Meshes[0];
		TestTrue(FString::Printf(TEXT("%s frees the sections it packs"), Block.Name), Packed.Near.ProcVertexBuffer.IsEmpty());
		TestEqual(FString::Printf(TEXT("%s packs a far mesh"), Block.Name), !Packed.PackedFar.IsEmpty(), Block.bSea);
		TestEqual(FString::Printf(TEXT("%s packs spray"), Block.Name), !Packed.PackedSpray.IsEmpty(), Block.bSea && Block.bShore);
		UAcUploadedMeshComponent* Component = NewObject<UAcUploadedMeshComponent>();
		Component->SetSection(0, MoveTemp(Packed.PackedNear));
		TestEqual(FString::Printf(TEXT("%s draws the engine's triangles"), Block.Name), Component->GetSectionTriangleCount(0),
			Engine->GetProcMeshSection(0)->ProcIndexBuffer.Num() / 3);
		TestTrue(FString::Printf(TEXT("%s keeps the padded box"), Block.Name),
			Component->GetSectionBox(0) == Engine->GetProcMeshSection(0)->SectionLocalBox);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterHoldStagingOrderTest,
	"Mattekar.Water.Issue8607.HoldStagingOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Behind a portal tunnel the water nearest the arrival stages first; otherwise landblocks stage in word order.
bool FAcWaterHoldStagingOrderTest::RunTest(const FString&)
{
	const TArray<uint32> Resident = {0x7F66u, 0x7B62u, 0x7D65u, 0x7C63u, 0x7D64u, 0x0102u};
	TArray<uint32> Plain = Resident;
	AcWaterDomainInternal::SortNearestFirst(Plain, 0);
	TestEqual(TEXT("no focus keeps word order"), Plain, TArray<uint32>({0x0102u, 0x7B62u, 0x7C63u, 0x7D64u, 0x7D65u, 0x7F66u}));
	TArray<uint32> Held = Resident;
	AcWaterDomainInternal::SortNearestFirst(Held, 0x7D64u);
	TestEqual(TEXT("a hold stages the arrival, its ring, then farther rings"), Held,
		TArray<uint32>({0x7D64u, 0x7C63u, 0x7D65u, 0x7B62u, 0x7F66u, 0x0102u}));
	return true;
}

#endif
