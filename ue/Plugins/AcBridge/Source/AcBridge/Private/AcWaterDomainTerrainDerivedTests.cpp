// Issue #1164: terrain-derived water regions (the open sea / standing water) -- the runtime
// producer for landblocks the offline reconstruction has no ACWM region for. Split from
// AcWaterDomainTests.cpp to keep that file under the source-hygiene ceiling.
#include "AcWaterDomain.h"
#include "AcWorldStreamer.h"
#include "AcSurfaceResponseDomain.h"
#include "MattekarRenditionSubsystem.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Async/TaskGraphInterfaces.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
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

	bool PumpDerivedUntilDedicated(UAcWaterDomain& Domain, uint32 Landblock, double TimeoutSeconds)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		while (FPlatformTime::Seconds() < Deadline)
		{
			Domain.PumpStagingForTesting();
			if (Domain.HasDedicatedLandblock(Landblock)) { return true; }
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return false;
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
	TestTrue(TEXT("deep-sea sheet builds"), Streamer->BuildTerrainDerivedWaterSheet(SeaA, Sheet, Triangles));
	TestEqual(TEXT("deep-sea sheet covers all 81 vertices"), Sheet.Num(), VD * VD);
	TestEqual(TEXT("deep-sea sheet covers all 64 cells"), Triangles.Num(), 64 * 6);
	TestTrue(TEXT("mixed sheet builds"), Streamer->BuildTerrainDerivedWaterSheet(SeaB, Sheet, Triangles));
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
			Streamer->BuildTerrainDerivedWaterSheet(Pool, PoolSheet, PoolTriangles));
		TestEqual(TEXT("the pool sheet covers every cell"), PoolTriangles.Num(), 64 * 6);
		TestTrue(TEXT("faux water carries a fresh-water type weight"),
			UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x16) > 0.0f &&
			UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x16) <
				UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x12) &&
			UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x17) == 0.0f);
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
			PondStreamer->BuildTerrainDerivedWaterSheet(Pond, PondSheet, PondTriangles));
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
		FMath::IsNearlyEqual(Weight, UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x12), 0.001f));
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
		UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x14) >
		UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x12) &&
		UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x12) >
		UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x11) &&
		UAcWorldStreamer::TerrainDerivedWaterTypeWeight(0x01) == 0.0f);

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
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{SeaA, SeaB});
	TestTrue(TEXT("deep-sea block commits a terrain-derived dedicated surface"),
		PumpDerivedUntilDedicated(*Domain, SeaA, 5.0));
	TestTrue(TEXT("mixed block commits a terrain-derived dedicated surface"),
		PumpDerivedUntilDedicated(*Domain, SeaB, 5.0));
	TestTrue(TEXT("staged regions are marked terrain-derived"),
		Domain->IsTerrainDerivedLandblockForTesting(SeaA) &&
		Domain->IsTerrainDerivedLandblockForTesting(SeaB));
	TestEqual(TEXT("staging stats count both derived regions"),
		Domain->GetStagingStats().TerrainDerivedLandblockCount, 2);
	TestTrue(TEXT("derived sheets carry no collision, overlap, or navigation authority"),
		Domain->DedicatedComponentsArePresentationOnlyForTesting(SeaA));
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
		PumpDerivedUntilDedicated(*Domain, SeaA, 5.0));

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

#endif
