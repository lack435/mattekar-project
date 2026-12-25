#include "AcWaterDomain.h"
#include "AcWaterDomainInternal.h"
#include "AcWorldStreamer.h"
#include "AcWaterTerrainGrid.h"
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

namespace
{
	FAcWaterDigest MakeWaterBodyId(uint8 Seed)
	{
		FAcWaterDigest Digest;
		for (int32 Index = 0; Index < Digest.Bytes.Num(); ++Index)
		{
			Digest.Bytes[Index] = static_cast<uint8>(Seed + Index);
		}
		return Digest;
	}

	FAcWaterFieldGateV1 MakeCoherentGate(uint64 WorldEpoch, bool bReduced = false)
	{
		FAcWaterFieldGateV1 Gate;
		Gate.WorldEpoch = WorldEpoch;
		Gate.SourceEpoch.BridgeEpoch = 1;
		Gate.SourceEpoch.WorldEpoch = WorldEpoch;
		Gate.bCoherent = true;
		Gate.bReducedMotion = bReduced;
		return Gate;
	}

	FAcWaterWakeInputV1 MakeWake(const FAcWaterDigest& BodyId, uint32 ObjectId, bool bPlayer)
	{
		FAcWaterWakeInputV1 Wake;
		Wake.BodyId = BodyId;
		Wake.WakeOwner = 2;
		Wake.SourceObjectId = ObjectId;
		Wake.ObjectEpoch = 1;
		Wake.StartAbsoluteCm = FVector(0, 0, 0);
		Wake.EndAbsoluteCm = FVector(100, 0, 0);
		Wake.RadiusCm = 80.0f;
		Wake.bPlayer = bPlayer;
		return Wake;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterInteractionFieldTest,
	"Mattekar.Water.P3B.InteractionField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterInteractionFieldTest::RunTest(const FString&)
{
	const FAcWaterDigest BodyA = MakeWaterBodyId(10);
	const FAcWaterDigest BodyB = MakeWaterBodyId(200);
	FAcWaterInteractionFieldV1 Field;

	// One player + two creature wakes + one rain ring; player-first in the shader stamps.
	TArray<FAcWaterWakeInputV1> Wakes{
		MakeWake(BodyA, 0x1001, false), MakeWake(BodyA, 0x1002, false),
		MakeWake(BodyA, 0x2001, true)};
	FAcWaterRainInputV1 Rain;
	Rain.BodyId = BodyA;
	Rain.CenterAbsoluteCm = FVector(50, 0, 0);
	Rain.ImpactEpoch = 7;
	Rain.ImpactId = 3;
	Field.Update(MakeCoherentGate(1), Wakes, {Rain}, 0.016f);
	TArray<FAcWaterFieldStampV1> Stamps;
	Field.GetShaderStamps(Stamps);
	TestTrue(TEXT("coherent frame stamps the observations"), Stamps.Num() >= 4);
	TestTrue(TEXT("player wake sorts first"), Stamps.Num() > 0 && Stamps[0].bPlayer);
	TestTrue(TEXT("stamps keep their body tag"), Stamps[0].BodyId == BodyA);

	// Reduced motion suppresses wakes but keeps rain rings.
	FAcWaterInteractionFieldV1 Reduced;
	FAcWaterRainInputV1 Rain2 = Rain;
	Rain2.ImpactId = 9;
	Reduced.Update(MakeCoherentGate(1, true), Wakes, {Rain2}, 0.016f);
	Reduced.GetShaderStamps(Stamps);
	TestEqual(TEXT("reduced motion drops all wake stamps"), Stamps.Num(), 1);
	TestEqual(TEXT("reduced motion keeps the rain ring"),
		Stamps.Num() == 1 ? Stamps[0].Kind : EAcWaterFieldStampKindV1::Wake,
		EAcWaterFieldStampKindV1::RainRing);

	// Wake dedup by (objid, epoch) and the creature cap.
	FAcWaterInteractionFieldV1 Capped;
	TArray<FAcWaterWakeInputV1> ManyWakes;
	for (uint32 Index = 0; Index < 20; ++Index)
	{
		ManyWakes.Add(MakeWake(BodyA, 0x3000 + Index, false));
	}
	ManyWakes.Add(MakeWake(BodyA, 0x3000, false)); // duplicate of the first
	Capped.Update(MakeCoherentGate(1), ManyWakes, {}, 0.016f);
	int32 CreatureCount = 0;
	TArray<FAcWaterFieldStampV1> AllCapped;
	Capped.GetShaderStamps(AllCapped);
	TestTrue(TEXT("shader stamps never exceed the bound"),
		AllCapped.Num() <= static_cast<int32>(FAcWaterInteractionFieldV1::MaxShaderStamps));
	TestTrue(TEXT("retained creature wakes respect the per-frame cap"),
		Capped.GetStampCount() <=
			static_cast<int32>(FAcWaterInteractionFieldV1::MaxWakeCreaturePerFrame));

	// Incoherent frame adds nothing new.
	FAcWaterInteractionFieldV1 Incoherent;
	FAcWaterFieldGateV1 Bad = MakeCoherentGate(1);
	Bad.bCoherent = false;
	Incoherent.Update(Bad, Wakes, {Rain}, 0.016f);
	TestEqual(TEXT("incoherent frame stamps nothing"), Incoherent.GetStampCount(), 0);

	// Epoch edge (world epoch change) clears stamps and advances the field epoch.
	FAcWaterInteractionFieldV1 Edged;
	Edged.Update(MakeCoherentGate(1), Wakes, {}, 0.016f);
	const uint64 EpochBefore = Edged.GetFieldEpoch();
	Edged.Update(MakeCoherentGate(2), {}, {}, 0.016f);
	TestTrue(TEXT("world-epoch edge advances the field epoch"),
		Edged.GetFieldEpoch() > EpochBefore);
	TestEqual(TEXT("world-epoch edge clears prior stamps"), Edged.GetStampCount(), 0);

	// Decay expires stamps past their lifetime.
	FAcWaterInteractionFieldV1 Decaying;
	Decaying.Update(MakeCoherentGate(1), {MakeWake(BodyA, 0x4001, true)}, {}, 0.016f);
	TestTrue(TEXT("a fresh wake is retained"), Decaying.GetStampCount() > 0);
	Decaying.Update(MakeCoherentGate(1), {},
		{}, FAcWaterInteractionFieldV1::StampLifetimeSeconds + 0.1f);
	TestEqual(TEXT("expired stamps are dropped"), Decaying.GetStampCount(), 0);

	// Distinct bodies keep distinct tags (creature wakes so the player cap of 1 keeps both).
	FAcWaterInteractionFieldV1 TwoBodies;
	TwoBodies.Update(MakeCoherentGate(1),
		{MakeWake(BodyA, 0x5001, false), MakeWake(BodyB, 0x5002, false)}, {}, 0.016f);
	TwoBodies.GetShaderStamps(Stamps);
	bool bHasA = false;
	bool bHasB = false;
	for (const FAcWaterFieldStampV1& Stamp : Stamps)
	{
		bHasA |= Stamp.BodyId == BodyA;
		bHasB |= Stamp.BodyId == BodyB;
	}
	TestTrue(TEXT("both body tags are preserved"), bHasA && bHasB);
	(void)CreatureCount;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureWakeTrailTest, "Mattekar.Water.CreatureWakeTrail",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreatureWakeTrailTest::RunTest(const FString&)
{
	FAcWaterInteractionFieldV1 Field;
	FAcWaterFieldGateV1 Gate = MakeCoherentGate(1);
	FAcWaterWakeInputV1 Wake = MakeWake(MakeWaterBodyId(10), 7, false);
	TArray<FAcWaterFieldStampV1> Stamps;
	const auto Step = [&](double X, double Y)
	{
		Wake.StartAbsoluteCm = Wake.EndAbsoluteCm;
		Wake.EndAbsoluteCm += FVector(X, Y, 0);
		Field.Update(Gate, {Wake}, {}, 1.0f / 60.0f);
		Field.GetShaderStamps(Stamps);
	};
	Step(0, 0);
	TestTrue(TEXT("Standing does not generate foam"), Stamps.IsEmpty());
	for (int32 Frame = 0; Frame < 40; ++Frame)
	{
		Step(4, 0);
	}
	if (!TestEqual(TEXT("4 cm per frame is a walk"), Stamps.Num(), 1))
	{
		return false;
	}
	const float Deep = Stamps[0].Strength01;
	const FVector2D Point = Stamps[0].Trail[0].Position;
	Wake.Depth01 = 0.25f;
	for (int32 Frame = 0; Frame < 16; ++Frame)
	{
		Step(0, 4);
	}
	if (!TestEqual(TEXT("Turning retains one wake"), Stamps.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("Bow follows new direction"), Stamps[0].Direction.Y > 0.8);
	TestTrue(TEXT("Shallow wake is weaker"), Stamps[0].Strength01 < Deep);
	TestTrue(TEXT("Prior leg stays anchored"), Stamps[0].Trail[1].Position.Equals(Point));
	const float Moving = Stamps[0].Strength01;
	Step(0, 0);
	TestTrue(TEXT("Stop lets foam settle"), Stamps.Num() == 1 && Stamps[0].Strength01 < Moving);
	for (int32 Frame = 0; Frame < 16; ++Frame)
	{
		Step(0, -4);
	}
	TestTrue(TEXT("Bow reverses with the mover"), Stamps.Num() == 1 && Stamps[0].Direction.Y < -0.8);
	++Wake.ObjectEpoch;
	Step(0, 4);
	TestTrue(TEXT("Reused object cannot inherit path"), Stamps.Num() == 1 && Stamps[0].Trail[1].Strength == 0.0f);
	for (int32 Frame = 0; Frame < 18; ++Frame)
	{
		Step(0, 4);
	}
	TestTrue(TEXT("New trail retains its owner"), Stamps.Num() == 1 &&
		Stamps[0].WakeOwner == 2 && Stamps[0].Trail[1].Strength > 0.0f);
	Wake.BodyId = MakeWaterBodyId(20);
	Wake.WakeOwner = 3;
	Step(0, 4);
	TestTrue(TEXT("Crossing into another body drops the old track"), Stamps.Num() == 1 &&
		Stamps[0].WakeOwner == 3 && Stamps[0].Trail[1].Strength == 0.0f);
	Gate.bCreatureWakes = false;
	Step(0, 4);
	TestTrue(TEXT("Quality reduction clears creature trail immediately"), Stamps.IsEmpty());

	Gate.bCreatureWakes = true;
	TArray<FAcWaterWakeInputV1> Crowd;
	for (uint32 Index = 0; Index < 10; ++Index)
	{
		FAcWaterWakeInputV1& Other = Crowd.Add_GetRef(MakeWake(Wake.BodyId, Index + 1, false));
		Other.DistanceCm = 4000.0f - Index * 300.0f;
	}
	Field.Update(Gate, Crowd, {}, 0.1f);
	Field.GetShaderStamps(Stamps);
	TestEqual(TEXT("Bound visible bodies"), Stamps.Num(), FAcWaterInteractionFieldV1::MaxVisibleWakes);
	TestTrue(TEXT("Closest selected ahead of object order"), !Stamps.IsEmpty() && Stamps[0].SourceObjectId == 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterWaveRecipeTest,
	"Mattekar.Water.P3A.WaveRecipes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterWaveRecipeTest::RunTest(const FString&)
{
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

	// Map body class -> sorted bound landblocks so we can commit representative bodies.
	TMap<uint8, TArray<uint32>> LandblocksByClass;
	for (const FAcWaterOwnershipRegionV1& Region :
		Group->GetIndexAndTiles().GetOwnershipRegions())
	{
		const FAcWaterMaskRegionV1* Mask = Group->GetMask().FindRegion(Region.RegionId);
		if (Mask)
		{
			LandblocksByClass.FindOrAdd(Region.BodyClass).Add(Mask->BoundLandblock);
		}
	}
	TestTrue(TEXT("reader retains body class on ownership regions"),
		LandblocksByClass.Contains(1) && LandblocksByClass.Contains(2));
	const TArray<uint32>* OceanLandblocks = LandblocksByClass.Find(1); // Ocean/coastal
	const TArray<uint32>* LakeLandblocks = LandblocksByClass.Find(2);  // Lake
	const TArray<uint32>* RiverLandblocks = LandblocksByClass.Find(3); // River (still in P3A)
	if (!OceanLandblocks || OceanLandblocks->Num() < 2 || !LakeLandblocks ||
		LakeLandblocks->IsEmpty() || !RiverLandblocks || RiverLandblocks->IsEmpty())
	{
		AddError(TEXT("fixture is missing the expected ocean/lake/river bodies"));
		return false;
	}
	TArray<uint32> Oceans = *OceanLandblocks;
	Oceans.Sort();
	const uint32 OceanA = Oceans[0];
	const uint32 OceanB = Oceans[1];
	const uint32 Lake = (*LakeLandblocks)[0];
	const uint32 River = (*RiverLandblocks)[0];

	TMap<uint32, AActor*> Terrains;
	for (uint32 Landblock : {OceanA, OceanB, Lake, River})
	{
		Terrains.Add(Landblock, AcWaterDomainTestsPrivate::SpawnWaterTerrainActorForTesting(World, TerrainMaterial));
	}
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	TStrongObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse(
		NewObject<UAcSurfaceResponseDomain>());
	TStrongObjectPtr<UAcWaterDomain> Domain(NewObject<UAcWaterDomain>());
	for (const TPair<uint32, AActor*>& Pair : Terrains)
	{
		TestNotNull(TEXT("terrain owner allocates"), Pair.Value);
		if (!Pair.Value) { return false; }
		Streamer->SetTerrainActorForWaterTesting(Pair.Key, Pair.Value, 77);
	}
	Domain->InitializeVisibleHandoffForTesting(World, Streamer.Get(), SurfaceResponse.Get());
	FMattekarWaterPresentationResolution Resolution =
		AcWaterDomainTestsPrivate::MakeWaterResolution(TEXT("water-wave-recipes"), 81);
	Resolution.RouteDefinitionPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/DA_AcWaterRoute_Restored.DA_AcWaterRoute_Restored");
	Resolution.RouteMaterialPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface");
	Resolution.SurfaceResponseMaterialPath = Resolution.RouteMaterialPath;
	TestTrue(TEXT("dedicated candidate commits"),
		Domain->CommitResolvedCandidate(Resolution, Acwr, Acwb, Acwt, Acwm, Error));

	auto NeighborSum = [](const FLinearColor& C)
	{
		return C.R + C.G + C.B + C.A;
	};

	// Only OceanA resident: it has no dedicated cardinal neighbor yet.
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{OceanA});
	TestTrue(TEXT("first ocean region commits dedicated"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, OceanA));
	TestEqual(TEXT("isolated dedicated region reports no dedicated neighbors"),
		NeighborSum(Streamer->GetWaterNeighborOwners(OceanA)), 0.0f);

	// Both adjacent ocean regions resident: OceanA now sees exactly one dedicated neighbor.
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{OceanA, OceanB, Lake, River});
	TestTrue(TEXT("second ocean region commits dedicated"),
		AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, OceanB));
	TestTrue(TEXT("lake region commits dedicated"), AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, Lake));
	TestTrue(TEXT("river region commits dedicated"), AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, River));
	TestEqual(TEXT("adjacent dedicated region is reported as a dedicated neighbor"),
		NeighborSum(Streamer->GetWaterNeighborOwners(OceanA)), 1.0f);

	// Recipe params differ by body class (Ocean swell vs Lake fetch-limited vs River flowing).
	float OceanCrest = -1.0f;
	float LakeCrest = -1.0f;
	float RiverCrest = -1.0f;
	TestTrue(TEXT("ocean MID exposes the wave crest param"),
		Domain->GetDedicatedComponentScalarForTesting(OceanA, TEXT("WaterWaveCrestTroughCm"), OceanCrest));
	Domain->GetDedicatedComponentScalarForTesting(Lake, TEXT("WaterWaveCrestTroughCm"), LakeCrest);
	Domain->GetDedicatedComponentScalarForTesting(River, TEXT("WaterWaveCrestTroughCm"), RiverCrest);
	TestEqual(TEXT("ocean recipe uses the swell crest bound"), OceanCrest, 90.0f);
	TestEqual(TEXT("lake recipe uses the fetch-limited crest bound"), LakeCrest, 14.0f);
	TestEqual(TEXT("river recipe uses the flowing crest bound"), RiverCrest, 12.0f);
	// Issue #1632: the swell, the surface's only vertex displacement, reaches the ocean MID; the
	// lake keeps flat geometry.
	FLinearColor OceanSwell;
	FLinearColor LakeSwell;
	TestTrue(TEXT("ocean MID exposes the swell param"),
		Domain->GetDedicatedComponentVectorForTesting(OceanA, TEXT("WaterWaveSwell"), OceanSwell));
	Domain->GetDedicatedComponentVectorForTesting(Lake, TEXT("WaterWaveSwell"), LakeSwell);
	TestEqual(TEXT("ocean swell amplitude is the recipe's"),
		OceanSwell.R, AcWaterDomainInternal::OpenWaterSwellV1.AmplitudeCm);
	TestEqual(TEXT("ocean swell wavelength is the recipe's"),
		OceanSwell.G, AcWaterDomainInternal::OpenWaterSwellV1.WavelengthCm);
	TestEqual(TEXT("lake swell is flat"), LakeSwell.R, 0.0f);

	// All tiles of one body share the phase seed; distinct bodies differ.
	float SeedOceanA = -1.0f;
	float SeedOceanB = -2.0f;
	float SeedLake = -3.0f;
	Domain->GetDedicatedComponentScalarForTesting(OceanA, TEXT("WaterBodyPhaseSeed"), SeedOceanA);
	Domain->GetDedicatedComponentScalarForTesting(OceanB, TEXT("WaterBodyPhaseSeed"), SeedOceanB);
	Domain->GetDedicatedComponentScalarForTesting(Lake, TEXT("WaterBodyPhaseSeed"), SeedLake);
	TestEqual(TEXT("same-body tiles share the phase seed"), SeedOceanA, SeedOceanB);
	TestTrue(TEXT("distinct bodies use distinct phase seeds"),
		!FMath::IsNearlyEqual(SeedOceanA, SeedLake));

	// The shared wake collection must address the same body on both sides of the
	// ownership cut. Two sheets can overlap in XY and have the same waterline.
	const auto CheckWakeOwner = [&](uint32 Landblock)
	{
		float SurfaceOwner = 0.0f;
		float TerrainOwner = 0.0f;
		TestTrue(TEXT("Dedicated water has a bound authored wake owner"),
			Domain->GetDedicatedComponentScalarForTesting(Landblock, TEXT("WaterWakeOwner"), SurfaceOwner) &&
			SurfaceOwner >= 2.0f);
		const UProceduralMeshComponent* Mesh = Cast<UProceduralMeshComponent>(
			Terrains.FindChecked(Landblock)->GetRootComponent());
		const UMaterialInterface* Terrain = Mesh ? Mesh->GetMaterial(0) : nullptr;
		TestTrue(TEXT("Terrain carries the same wake owner"), Terrain &&
			Terrain->GetScalarParameterValue(FMaterialParameterInfo(TEXT("WaterWakeOwner")), TerrainOwner) &&
			TerrainOwner == SurfaceOwner);
		return SurfaceOwner;
	};
	const float OceanOwner = CheckWakeOwner(OceanA);
	TestEqual(TEXT("Wake crosses same-body tiles"), CheckWakeOwner(OceanB), OceanOwner);
	TestNotEqual(TEXT("Ocean wake excludes the lake"), CheckWakeOwner(Lake), OceanOwner);

	// P3B: the regenerated material exposes the interaction-field params and the domain writes
	// them. With no contacts/rain driven here the field is empty (count 0), but the params exist.
	Domain->UpdateDedicatedSurfaceResponseBindingsForTesting();
	float NeighborNegX = -1.0f;
	float NeighborPosX = -1.0f;
	float NeighborNegY = -1.0f;
	float NeighborPosY = -1.0f;
	TestTrue(TEXT("water MID exposes scalar -X neighbor owner"),
		Domain->GetDedicatedComponentScalarForTesting(
			OceanA, TEXT("WaterNeighborNegX"), NeighborNegX));
	TestTrue(TEXT("water MID exposes scalar +X neighbor owner"),
		Domain->GetDedicatedComponentScalarForTesting(
			OceanA, TEXT("WaterNeighborPosX"), NeighborPosX));
	TestTrue(TEXT("water MID exposes scalar -Y neighbor owner"),
		Domain->GetDedicatedComponentScalarForTesting(
			OceanA, TEXT("WaterNeighborNegY"), NeighborNegY));
	TestTrue(TEXT("water MID exposes scalar +Y neighbor owner"),
		Domain->GetDedicatedComponentScalarForTesting(
			OceanA, TEXT("WaterNeighborPosY"), NeighborPosY));
	TestEqual(TEXT("scalar neighbor parameters preserve all four owner bits"),
		NeighborNegX + NeighborPosX + NeighborNegY + NeighborPosY,
		NeighborSum(Streamer->GetWaterNeighborOwners(OceanA)));
	float StampCount = -1.0f;
	float WakeGate = -1.0f;
	TestTrue(TEXT("water MID exposes the P3B stamp-count param"),
		Domain->GetDedicatedComponentScalarForTesting(OceanA, TEXT("WaterStampCount"), StampCount));
	TestEqual(TEXT("no stamps without observations"), StampCount, 0.0f);
	float StampRadius = -1.0f;
	float StampKind = -1.0f;
	TestTrue(TEXT("water MID exposes scalar stamp radius"),
		Domain->GetDedicatedComponentScalarForTesting(
			OceanA, TEXT("WaterStamp0_Radius"), StampRadius));
	TestTrue(TEXT("water MID exposes scalar stamp kind"),
		Domain->GetDedicatedComponentScalarForTesting(
			OceanA, TEXT("WaterStamp0_Kind"), StampKind));
	TestEqual(TEXT("empty stamp radius is zero"), StampRadius, 0.0f);
	TestEqual(TEXT("empty stamp kind is zero"), StampKind, 0.0f);
	TestTrue(TEXT("water MID exposes the P3B wake gate"),
		Domain->GetDedicatedComponentScalarForTesting(OceanA, TEXT("WaterWakeGate"), WakeGate));

	Domain->Deinitialize();
	for (const TPair<uint32, AActor*>& Pair : Terrains)
	{
		if (Pair.Value) { Pair.Value->Destroy(); }
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterWaveRecipeAcceptDeferTest,
	"Mattekar.Water.P4C.WaveRecipeAcceptDefer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterWaveRecipeAcceptDeferTest::RunTest(const FString&)
{
	// ADR 0031 P4C accept-or-defer at the runtime boundary. Deferred classes (Interior 6,
	// Special 7, Unknown 255) select a still recipe (crest/trough 0); the accepted minimal classes
	// (Pond 4, Wetland 5) select a small bounded crest/trough; River 3 (flowing since the #1009
	// night recert; flow direction still deferred) sits between the minimal classes and Lake 2;
	// Ocean 1 is largest. Wetland's nonzero-but-minimal value is the "accept with minimal
	// displacement" decision made visible.
	const float Ocean = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(1);
	const float Lake = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(2);
	const float River = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(3);
	const float Pond = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(4);
	const float Wetland = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(5);
	const float Interior = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(6);
	const float Special = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(7);
	const float Unknown = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(255);
	TestTrue(TEXT("River is flowing: above the minimal classes, at or below Lake"),
		River > Pond && River > Wetland && River <= Lake);
	TestEqual(TEXT("Interior selects a still recipe"), Interior, 0.0f);
	TestEqual(TEXT("Special fluid selects a still recipe"), Special, 0.0f);
	TestEqual(TEXT("Unknown selects a still recipe"), Unknown, 0.0f);
	TestTrue(TEXT("Wetland is accepted with minimal (nonzero, bounded) displacement"),
		Wetland > 0.0f && Wetland <= 8.0f);
	TestTrue(TEXT("Pond is accepted with minimal (nonzero, bounded) displacement"),
		Pond > 0.0f && Pond <= 8.0f);
	TestTrue(TEXT("Lake exceeds the minimal classes"), Lake > Wetland);
	TestTrue(TEXT("Ocean exceeds Lake"), Ocean > Lake);
	// Issue #7686: seafoam belongs only to coastal/ocean water (Ocean and the terrain-derived
	// sea class, where the shader also gates out 0x11 standing fresh water). Fresh inland bodies
	// (Lake, River, Pond, Wetland) and still classes carry zero seafoam.
	const float OceanFoam = UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(1);
	const float LakeFoam = UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(2);
	const float RiverFoam = UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(3);
	const float PondFoam = UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(4);
	TestEqual(TEXT("Ocean foam is the full band"), OceanFoam, 1.0f);
	TestEqual(TEXT("Lake has no seafoam"), LakeFoam, 0.0f);
	TestEqual(TEXT("River has no seafoam"), RiverFoam, 0.0f);
	TestEqual(TEXT("Pond has no seafoam"), PondFoam, 0.0f);
	TestEqual(TEXT("Wetland has no shore foam"),
		UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(5), 0.0f);
	TestEqual(TEXT("Interior has no shore foam"),
		UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(6), 0.0f);
	TestEqual(TEXT("Unknown has no shore foam"),
		UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(255), 0.0f);
	TestEqual(TEXT("MarshSparseSwamp yields full marsh water tint"),
		AcWaterTerrainGrid::WaterMarshWeightForTerrainType(4), 1.0f);
	TestEqual(TEXT("Swamp yields full marsh water tint"),
		AcWaterTerrainGrid::WaterMarshWeightForTerrainType(24), 1.0f);
	TestTrue(TEXT("MudRichDirt yields partial marsh water tint"),
		AcWaterTerrainGrid::WaterMarshWeightForTerrainType(5) > 0.5f &&
		AcWaterTerrainGrid::WaterMarshWeightForTerrainType(5) < 1.0f);
	TestEqual(TEXT("Grassland yields zero marsh water tint"),
		AcWaterTerrainGrid::WaterMarshWeightForTerrainType(1), 0.0f);
	TestEqual(TEXT("SandYellow yields zero marsh water tint"),
		AcWaterTerrainGrid::WaterMarshWeightForTerrainType(10), 0.0f);
	// Issue #1164: the runtime-only terrain-derived sea class (8) is an open-sea swell -- at least
	// the coastal crest bound and the full foam band -- and stays outside the ACWB class space.
	const float Sea = UAcWaterDomain::GetWaveRecipeCrestTroughForTesting(8);
	TestTrue(TEXT("terrain-derived sea crest is at least the coastal swell bound"), Sea >= Ocean);
	TestEqual(TEXT("terrain-derived sea foam is the full band"),
		UAcWaterDomain::GetWaveRecipeFoamStrengthForTesting(8), 1.0f);
	// Issue #7686: wind drift phase integrates smoothly across wind-strength ramps without surging
	// or reversing when wind speed drops.
	{
		FVector2D Drift = FVector2D::ZeroVector;
		const FVector2D CalmWind(0.25, 0.0);
		const FVector2D GaleWind(1.0, 0.0);
		const FVector2D StepCalm = AcWaterDomainInternal::AdvanceWaterWindDrift(Drift, 0.1, CalmWind, 0.0f);
		const FVector2D StepGale = AcWaterDomainInternal::AdvanceWaterWindDrift(StepCalm, 0.1, GaleWind, 0.0f);
		const FVector2D StepRampDown = AcWaterDomainInternal::AdvanceWaterWindDrift(StepGale, 0.1, CalmWind, 0.0f);
		const double CalmDelta = StepCalm.X - Drift.X;
		const double GaleDelta = StepGale.X - StepCalm.X;
		const double DownDelta = StepRampDown.X - StepGale.X;
		TestTrue(TEXT("calm wind advances drift forward"), CalmDelta > 0.09 && CalmDelta < 0.11);
		TestTrue(TEXT("gale wind accelerates drift smoothly"), GaleDelta > 0.58 && GaleDelta < 0.62);
		TestTrue(TEXT("ramping wind back down never reverses drift"),
			FMath::IsNearlyEqual(DownDelta, CalmDelta, 1e-6));
		const FVector2D StepReduced = AcWaterDomainInternal::AdvanceWaterWindDrift(Drift, 0.1, GaleWind, 1.0f);
		TestTrue(TEXT("reduced motion scales wind drift down"),
			FMath::IsNearlyEqual(StepReduced.X, GaleDelta * 0.4, 1e-6));
		TestEqual(TEXT("non-positive dt leaves drift unchanged"),
			AcWaterDomainInternal::AdvanceWaterWindDrift(StepGale, -0.5, GaleWind, 0.0f), StepGale);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterWaveGeometryBandLimitTest,
	"Mattekar.Water.P3A.WaveGeometryBandLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterWaveGeometryBandLimitTest::RunTest(const FString&)
{
	// Issue #1632: the dedicated mesh has one vertex per 24 m cell, so the swell is the only
	// vertex displacement and it must span at least four cells or the geometry aliases again. It
	// must also fit inside the crest/trough clamp, which would otherwise flatten its crests.
	const uint8 SeaClass = AcWaterDomainInternal::TerrainDerivedSeaBodyClass;
	const uint8 Classes[] = {1, 2, 3, 4, 5, 6, 7, SeaClass, 255};
	for (const uint8 BodyClass : Classes)
	{
		const AcWaterDomainInternal::FAcWaterWaveRecipeV1 Recipe =
			AcWaterDomainInternal::SelectWaterWaveRecipe(BodyClass);
		if (Recipe.Swell.AmplitudeCm <= 0.0f)
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("class %d swell spans at least four vertex cells"), BodyClass),
			Recipe.Swell.WavelengthCm >= AcWaterDomainInternal::MinimumGeometricWavelengthCm);
		TestTrue(FString::Printf(TEXT("class %d swell fits its crest/trough bound"), BodyClass),
			2.0f * Recipe.Swell.AmplitudeCm <= Recipe.CrestTroughCm);
	}
	// Open water carries the swell, and the ACWM ocean and the derived sea carry the same one so
	// the landblock border where they meet has no vertical step. Everything else is flat geometry.
	const AcWaterDomainInternal::FAcWaterWaveBandV1 Ocean =
		AcWaterDomainInternal::SelectWaterWaveRecipe(1).Swell;
	const AcWaterDomainInternal::FAcWaterWaveBandV1 Sea =
		AcWaterDomainInternal::SelectWaterWaveRecipe(SeaClass).Swell;
	TestTrue(TEXT("Ocean/coastal has a swell"), Ocean.AmplitudeCm > 0.0f);
	TestTrue(TEXT("the derived sea shares the ocean swell"),
		Sea.AmplitudeCm == Ocean.AmplitudeCm && Sea.WavelengthCm == Ocean.WavelengthCm &&
		Sea.DirectionRad == Ocean.DirectionRad);
	const uint8 FlatClasses[] = {2, 3, 4, 5, 6, 7, 255};
	for (const uint8 BodyClass : FlatClasses)
	{
		TestEqual(FString::Printf(TEXT("class %d geometry is flat"), BodyClass),
			AcWaterDomainInternal::SelectWaterWaveRecipe(BodyClass).Swell.AmplitudeCm, 0.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterUnderwaterPassTest,
	"Mattekar.Water.P4A.UnderwaterPass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterUnderwaterPassTest::RunTest(const FString&)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	TestNotNull(TEXT("editor world is available"), World);
	if (!World) { return false; }
	UMaterialInterface* TerrainMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat.M_AcTerrainSplat"));
	UMaterialInterface* WaterMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface"));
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
	if (!Group || Group->GetIndexAndTiles().GetOwnershipRegions().IsEmpty()) { return false; }
	const FAcWaterMaskRegionV1* Mask = Group->GetMask().FindRegion(
		Group->GetIndexAndTiles().GetOwnershipRegions()[0].RegionId);
	if (!Mask) { return false; }
	const uint32 Landblock = Mask->BoundLandblock;

	// F8 regression: the ACWM reader retains the parsed bank bit as a runtime plane.
	TestEqual(TEXT("ACWM retains a per-sample bank plane"),
		Mask->Bank.Num(), Mask->Coverage.Num());

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* TerrainActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!TerrainActor) { return false; }
	UProceduralMeshComponent* TerrainMesh = NewObject<UProceduralMeshComponent>(TerrainActor);
	TerrainActor->SetRootComponent(TerrainMesh);
	TerrainMesh->SetMaterial(0, TerrainMaterial);
	TerrainMesh->RegisterComponent();

	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	TStrongObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse(NewObject<UAcSurfaceResponseDomain>());
	TStrongObjectPtr<UAcWaterDomain> Domain(NewObject<UAcWaterDomain>());
	Streamer->SetTerrainActorForWaterTesting(Landblock, TerrainActor, 77);
	Domain->InitializeVisibleHandoffForTesting(World, Streamer.Get(), SurfaceResponse.Get());
	FMattekarWaterPresentationResolution Resolution =
		AcWaterDomainTestsPrivate::MakeWaterResolution(TEXT("water-underwater-p4a"), 61);
	Resolution.RouteDefinitionPath =
		TEXT("/Game/Mattekar/RuntimeContent/Water/DA_AcWaterRoute_Restored.DA_AcWaterRoute_Restored");
	Resolution.RouteMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface");
	Resolution.SurfaceResponseMaterialPath = Resolution.RouteMaterialPath;
	if (!Domain->CommitResolvedCandidate(Resolution, Acwr, Acwb, Acwt, Acwm, Error)) { return false; }
	Domain->SetResidentLandblocksForTesting(TSet<uint32>{Landblock});
	if (!AcWaterDomainTestsPrivate::PumpUntilDedicated(*Domain, Landblock)) { return false; }

	// F7/F9: a freshly committed region is underwater-eligible.
	TestTrue(TEXT("committed region is underwater-eligible"),
		Domain->IsRegionUnderwaterEligibleForTesting(Landblock));

	FVector Center; float BaseLow = 0.0f, BaseHigh = 0.0f; uint8 BodyClass = 0; FAcWaterDigest BodyId;
	if (!Domain->GetUnderwaterProbeForTesting(Landblock, Center, BaseLow, BaseHigh, BodyClass, BodyId))
	{
		return false;
	}
	Domain->SetWaterQuality(EAcWaterQuality::High);
	Domain->SetUnderwaterReviewedBodiesForTesting(TArray<FAcWaterDigest>{BodyId});

	// The verdict enables only for a near-level ordinary-water class over clean interior water.
	// The contracts_v1 fixture body determines whether the geometric enable path is exercisable;
	// the gating assertions below hold regardless.
	const bool bClassSupported = (BodyClass == 1 || BodyClass == 2 || BodyClass == 4);
	const FVector BelowBand(Center.X, Center.Y, BaseLow - 200.0f);
	Domain->SetCameraSampleForTesting(true, BelowBand);
	float VLow = 0.0f, VHigh = 0.0f;
	const bool bGeometryEnables =
		bClassSupported && Domain->ComputeUnderwaterVerdictForTesting(BelowBand, VLow, VHigh);

	if (bGeometryEnables)
	{
		// Below the band -> submerged; blend rises.
		Domain->UpdateUnderwaterPassForTesting(1.0f);
		TestTrue(TEXT("camera below the base envelope submerges the pass"),
			Domain->GetUnderwaterBlendWeightForTesting() > 0.0f);
		TestTrue(TEXT("submerged frame creates the Water-owned post-process volume"),
			Domain->IsUnderwaterVolumeLiveForTesting());

		// F8: a sample inside the uncertainty band disables even from a submerged prior frame.
		const FVector InBand(Center.X, Center.Y, BaseLow);
		Domain->SetCameraSampleForTesting(true, InBand);
		Domain->UpdateUnderwaterPassForTesting(1.0f);
		TestTrue(TEXT("in-band camera disables the pass (blend decays to 0)"),
			Domain->GetUnderwaterBlendWeightForTesting() < 1.0f);
		float DummyLow = 0.0f, DummyHigh = 0.0f;
		TestFalse(TEXT("in-band verdict is false"),
			Domain->ComputeUnderwaterVerdictForTesting(InBand, DummyLow, DummyHigh));

		// Above the band -> not submerged.
		const FVector AboveBand(Center.X, Center.Y, BaseHigh + 200.0f);
		TestFalse(TEXT("camera above the base envelope is not submerged"),
			Domain->ComputeUnderwaterVerdictForTesting(AboveBand, DummyLow, DummyHigh));

		// Original View suppresses immediately and holds until a new post-return commit.
		Domain->SetCameraSampleForTesting(true, BelowBand);
		Domain->NotifyOriginalViewEnteredForTesting();
		TestTrue(TEXT("OV entry sets the suppression fence"), Domain->IsOvSuppressedForTesting());
		Domain->UpdateUnderwaterPassForTesting(1.0f);
		TestTrue(TEXT("OV holds the pass off regardless of geometry"),
			Domain->GetUnderwaterBlendWeightForTesting() <= 0.0f);
		TestFalse(TEXT("OV-suppressed verdict is false"),
			Domain->ComputeUnderwaterVerdictForTesting(BelowBand, DummyLow, DummyHigh));
		// A new candidate commit (Remastered, since no live LegacyView) releases the fence.
		Domain->NotifyCandidateCommittedForTesting();
		Domain->UpdateUnderwaterPassForTesting(1.0f);
		TestFalse(TEXT("a new post-return commit releases the OV fence"),
			Domain->IsOvSuppressedForTesting());

		// F5: an empty reviewed-body allowlist is fail-closed.
		Domain->SetUnderwaterReviewedBodiesForTesting(TArray<FAcWaterDigest>{});
		TestFalse(TEXT("empty allowlist disables the pass (fail-closed)"),
			Domain->ComputeUnderwaterVerdictForTesting(BelowBand, DummyLow, DummyHigh));
		Domain->SetUnderwaterReviewedBodiesForTesting(TArray<FAcWaterDigest>{BodyId});

		// Quality gate: declared at High/Ultra only.
		Domain->SetWaterQuality(EAcWaterQuality::Low);
		TestFalse(TEXT("Water Quality Low does not declare the pass"),
			Domain->ComputeUnderwaterVerdictForTesting(BelowBand, DummyLow, DummyHigh));
		Domain->SetWaterQuality(EAcWaterQuality::High);
	}
	else
	{
		AddInfo(FString::Printf(
			TEXT("fixture body class %u is not a near-level ordinary-water class or its centre is "
				"not clean interior water; the geometric enable path is covered by the PIE smoke"),
			BodyClass));
	}

	// F7/F11: a route clear invalidates eligibility and clears the optical pass; it does not
	// re-enable while the transition is unresolved.
	Domain->ClearResolvedCandidateForTesting();
	TestTrue(TEXT("route clear leaves the pass off"),
		Domain->GetUnderwaterBlendWeightForTesting() <= 0.0f);

	Domain->SetCameraSampleForTesting(false, FVector::ZeroVector);
	Domain->Deinitialize();
	TestFalse(TEXT("deinitialize releases the underwater volume"),
		Domain->IsUnderwaterVolumeLiveForTesting());
	if (TerrainActor) { TerrainActor->Destroy(); }
	return true;
}

#endif
