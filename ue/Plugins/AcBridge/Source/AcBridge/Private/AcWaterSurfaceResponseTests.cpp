#include "AcWaterDomain.h"
#include "AcWorldStreamer.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcEnvironmentPresentationState.h"
#include "AcSurfaceResponseDomain.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarContentBootstrap.h"
#include "MattekarPlayerSettings.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "Editor.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "AcWaterDomainTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterSurfaceResponseHandoffTest,
	"Mattekar.Water.P2.SurfaceResponseAndBodyStatus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterSurfaceResponseHandoffTest::RunTest(const FString&)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	TestNotNull(TEXT("editor world is available"), World);
	if (!World) { return false; }
	UMaterialInterface* TerrainMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat.M_AcTerrainSplat"));
	UMaterialInterface* WaterMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface"));
	TestNotNull(TEXT("terrain ownership material was authored"), TerrainMaterial);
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

	// Map bodies to their bound landblocks so we can pick the two-region ocean body.
	TMap<FAcWaterDigest, TArray<uint32>> LandblocksByBody;
	for (const FAcWaterOwnershipRegionV1& Region :
		Group->GetIndexAndTiles().GetOwnershipRegions())
	{
		const FAcWaterMaskRegionV1* Mask = Group->GetMask().FindRegion(Region.RegionId);
		if (Mask)
		{
			LandblocksByBody.FindOrAdd(Region.BodyId).Add(Mask->BoundLandblock);
		}
	}
	FAcWaterDigest OceanBody;
	TArray<uint32> OceanLandblocks;
	for (const TPair<FAcWaterDigest, TArray<uint32>>& Pair : LandblocksByBody)
	{
		if (Pair.Value.Num() == 2)
		{
			OceanBody = Pair.Key;
			OceanLandblocks = Pair.Value;
			break;
		}
	}
	TestEqual(TEXT("fixture exposes a two-region ocean body"), OceanLandblocks.Num(), 2);
	if (OceanLandblocks.Num() != 2) { return false; }
	OceanLandblocks.Sort();
	const uint32 LandblockA = OceanLandblocks[0];
	const uint32 LandblockB = OceanLandblocks[1];

	AActor* TerrainA = AcWaterDomainTestsPrivate::SpawnWaterTerrainActorForTesting(World, TerrainMaterial);
	AActor* TerrainB = AcWaterDomainTestsPrivate::SpawnWaterTerrainActorForTesting(World, TerrainMaterial);
	TestNotNull(TEXT("terrain owner A allocates"), TerrainA);
	TestNotNull(TEXT("terrain owner B allocates"), TerrainB);
	if (!TerrainA || !TerrainB) { return false; }

	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	TStrongObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse(
		NewObject<UAcSurfaceResponseDomain>());
	TStrongObjectPtr<UAcWaterDomain> Domain(NewObject<UAcWaterDomain>());
	Streamer->SetTerrainActorForWaterTesting(LandblockA, TerrainA, 77);
	Streamer->SetTerrainActorForWaterTesting(LandblockB, TerrainB, 77);
	Domain->InitializeVisibleHandoffForTesting(World, Streamer.Get(), SurfaceResponse.Get());

	FMattekarWaterPresentationResolution Resolution =
		AcWaterDomainTestsPrivate::MakeWaterResolution(TEXT("water-surface-response"), 71);
	Resolution.RouteDefinitionPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/DA_AcWaterRoute_Restored.DA_AcWaterRoute_Restored");
	Resolution.RouteMaterialPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface");
	Resolution.SurfaceResponseMaterialPath = Resolution.RouteMaterialPath;
	TestTrue(TEXT("dedicated candidate commits"),
		Domain->CommitResolvedCandidate(Resolution, Acwr, Acwb, Acwt, Acwm, Error));

	// Partial residency: only the first ocean landblock is resident.
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{LandblockA});
	TestTrue(TEXT("first ocean region stages and commits dedicated"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, LandblockA, 5.0));

	const FWaterSurfaceResponseHandleV1 HandleA =
		Domain->GetSurfaceResponseHandleForTesting(LandblockA);
	TestTrue(TEXT("surface-response handle is registered on commit"), HandleA.IsValid());
	TestTrue(TEXT("one live surface handle exists on SurfaceResponse"),
		SurfaceResponse->HasLiveWaterSurfaceHandles());
	TestTrue(TEXT("handle carries a nonzero committed owner epoch"), HandleA.OwnerEpoch != 0);
	TestEqual(TEXT("handle composes the transferred dedicated rain cursor"),
		HandleA.RainRouteCursor.Renderer, EAcWaterRainRouteV1::DedicatedWater);
	TestTrue(TEXT("composed rain cursor is valid"), HandleA.RainRouteCursor.IsValid());

	// Duplicate registration for the same (region, owner epoch) fails (ADR 0031:482-489).
	FWaterSurfaceRegistrationDescV1 Duplicate;
	Duplicate.AcwmArtifactIdentity = HandleA.AcwmArtifactIdentity;
	Duplicate.OwnershipRegionId = HandleA.OwnershipRegionId;
	Duplicate.OwnerEpoch = HandleA.OwnerEpoch;
	Duplicate.RainRouteCursor = HandleA.RainRouteCursor;
	Duplicate.bResponseMaterialValid = true;
	FWaterSurfaceResponseHandleV1 DuplicateOut;
	TestFalse(TEXT("duplicate registration for a live region is rejected"),
		SurfaceResponse->RegisterWaterSurfaceV1(Duplicate, DuplicateOut));

	// A stale unregister is ignored without disturbing the live handle.
	FWaterSurfaceResponseHandleV1 Stale = HandleA;
	Stale.RegistrationSerial += 1000;
	TestTrue(TEXT("stale unregister returns without error"),
		SurfaceResponse->UnregisterWaterSurfaceV1(Stale));
	TestTrue(TEXT("stale unregister does not disturb the live handle"),
		SurfaceResponse->HasLiveWaterSurfaceHandles());

	// Neutral/base binding: the default environment is invalid, so the response inputs are dry.
	Domain->UpdateDedicatedSurfaceResponseBindingsForTesting();
	float RainIntensity = -1.0f;
	TestTrue(TEXT("dedicated MID exposes the response rain input"),
		Domain->GetDedicatedComponentScalarForTesting(
			LandblockA, TEXT("WaterRainIntensity"), RainIntensity));
	TestEqual(TEXT("invalid environment binds the dry baseline"), RainIntensity, 0.0f);

	// Weather Effects / Surface Detail Off leave the neutral baseline (ADR 0031 section 5).
	FAcEnvironmentPresentationState RainyEnv;
	RainyEnv.bValid = true;
	RainyEnv.bWeatherValid = true;
	RainyEnv.RainIntensity = 0.8f;
	RainyEnv.ExteriorExposure = 1.0f;
	RainyEnv.SurfaceWind = FVector2D(3.0f, -2.0f);
	RainyEnv.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::High;
	RainyEnv.Quality.SurfaceDetail = EAcSurfaceDetailV1::On;
	float GatedRain = -1.0f;
	FVector2D GatedWind = FVector2D::ZeroVector;
	TestTrue(TEXT("valid weather with quality on drives the rain response"),
		UAcWaterDomain::ComputeDedicatedRainResponseForTesting(
			RainyEnv, false, GatedRain, GatedWind));
	TestTrue(TEXT("rain response is nonzero when active"), GatedRain > 0.0f);
	TestTrue(TEXT("wind is bound while valid"), !GatedWind.IsNearlyZero());
	RainyEnv.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::Off;
	TestFalse(TEXT("Weather Effects Off disables the rain response"),
		UAcWaterDomain::ComputeDedicatedRainResponseForTesting(
			RainyEnv, false, GatedRain, GatedWind));
	TestEqual(TEXT("Weather Effects Off binds dry rain"), GatedRain, 0.0f);
	RainyEnv.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::Low;
	TestFalse(TEXT("Weather Effects Low excludes dedicated rain rings"),
		UAcWaterDomain::ComputeDedicatedRainResponseForTesting(
			RainyEnv, false, GatedRain, GatedWind));
	TestEqual(TEXT("Weather Effects Low binds dry rain response"), GatedRain, 0.0f);
	RainyEnv.Quality.WeatherEffects = EAcWeatherEffectsQualityV1::High;
	RainyEnv.Quality.SurfaceDetail = EAcSurfaceDetailV1::Off;
	TestFalse(TEXT("Surface Detail Off disables the rain response"),
		UAcWaterDomain::ComputeDedicatedRainResponseForTesting(
			RainyEnv, false, GatedRain, GatedWind));
	TestEqual(TEXT("Surface Detail Off binds dry rain"), GatedRain, 0.0f);

	// Body status: the ocean body is Mixed with one of two regions dedicated.
	TArray<FAcWaterBodyStatusV1> Bodies;
	Domain->GetWaterBodyStatus(Bodies);
	const FAcWaterBodyStatusV1* Ocean = Bodies.FindByPredicate(
		[&OceanBody](const FAcWaterBodyStatusV1& Body) { return Body.BodyId == OceanBody; });
	TestNotNull(TEXT("ocean body appears in body status"), Ocean);
	if (Ocean)
	{
		TestEqual(TEXT("ocean body denominator is both regions"), Ocean->TotalRegions, 2);
		TestEqual(TEXT("one ocean region is dedicated"), Ocean->DedicatedRegions, 1);
		TestEqual(TEXT("partial residency reports Mixed"),
			Ocean->Effective, EAcWaterBodyCoverageV1::Mixed);
	}
	TestTrue(TEXT("stats roll up at least one mixed body"),
		Domain->GetStagingStats().MixedBodyCount >= 1);

	// Full residency: both ocean regions dedicated -> DedicatedRestored.
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{LandblockA, LandblockB});
	TestTrue(TEXT("second ocean region commits dedicated"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, LandblockB, 5.0));
	Domain->GetWaterBodyStatus(Bodies);
	Ocean = Bodies.FindByPredicate(
		[&OceanBody](const FAcWaterBodyStatusV1& Body) { return Body.BodyId == OceanBody; });
	if (Ocean)
	{
		TestEqual(TEXT("full residency dedicates both regions"), Ocean->DedicatedRegions, 2);
		TestEqual(TEXT("fully resident ocean is DedicatedRestored"),
			Ocean->Effective, EAcWaterBodyCoverageV1::DedicatedRestored);
	}

	// Inverse Classic cut releases every surface handle and empties dedicated body status.
	Domain->ClearResolvedCandidateForTesting();
	TestFalse(TEXT("inverse cut unregisters all surface handles"),
		SurfaceResponse->HasLiveWaterSurfaceHandles());
	Domain->GetWaterBodyStatus(Bodies);
	TestEqual(TEXT("Classic mode reports no dedicated bodies"), Bodies.Num(), 0);

	Domain->Deinitialize();
	TerrainA->Destroy();
	TerrainB->Destroy();
	return true;
}

#endif
