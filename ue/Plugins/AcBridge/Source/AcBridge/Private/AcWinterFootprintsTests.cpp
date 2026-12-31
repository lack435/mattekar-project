#include "AcWinterFootprints.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeStaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcMeshCollision.h"

static UStaticMesh* CreatePrintTestSlab(float Size, float Depth)
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	const auto AddQuad = [&Data](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
	{
		const uint32 First = Data.Vertices.Num();
		for (const FVector3f& Corner : {A, B, C, D})
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = Corner;
			Vertex.Normal = FVector3f(0.0f, 0.0f, 1.0f);
			Vertex.Uv = FVector2f(0.0f, 0.0f);
		}
		Data.Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
	};
	const float Half = Size * 0.5f;
	AddQuad({-Half, -Half, 0.0f}, {Half, -Half, 0.0f}, {Half, Half, 0.0f}, {-Half, Half, 0.0f});
	AddQuad({-Half, -Half, -Depth}, {-Half, Half, -Depth}, {Half, Half, -Depth}, {Half, -Half, -Depth});
	Section.IndexCount = Data.Indices.Num();
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

static UStaticMeshComponent* SpawnPrintTestSlab(UWorld& World, UStaticMesh& Mesh, const FVector& Location)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Component->SetMobility(EComponentMobility::Static);
	Component->SetWorldLocation(Location);
	Component->SetStaticMesh(&Mesh);
	AcUtil::EnableCameraCollision(Component);
	Component->RegisterComponent();
	return Component;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterStrideTest, "Mattekar.Seasons.WinterFootprints.Stride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterStrideTest::RunTest(const FString&)
{
	FAcWinterStride Stride;
	TArray<FVector> Steps;
	TArray<FVector2D> Directions;
	TArray<bool> Sides;
	const auto Record = [&](const FVector& Position, const FVector2D& Forward, bool bRight)
	{
		Steps.Add(Position);
		Directions.Add(Forward);
		Sides.Add(bRight);
	};
	Stride.Advance(FVector::ZeroVector, FVector(50, 0, 0), 180, Record);
	Stride.Advance(FVector(50, 0, 0), FVector(50, 0, 0), 0, Record);
	TestTrue(TEXT("No print from standing or a partial pace"), Steps.IsEmpty());
	Stride.Advance(FVector(50, 0, 0), FVector(150, 0, 0), 180, Record);
	Stride.Advance(FVector(150, 0, 0), FVector(150, 305, 0), 1000, Record);
	if (!TestEqual(TEXT("Two walking steps and two longer running steps"), Steps.Num(), 4))
	{
		return false;
	}
	TestEqual(TEXT("Split frames retain distance"), Steps[0].X, 70.0);
	TestEqual(TEXT("Run after corner carries remainder"), FMath::RoundToDouble(Steps[2].Y), 145.0);
	TestTrue(TEXT("Direction follows the path"), Directions[1].Equals(FVector2D(1, 0)) &&
		Directions[2].Equals(FVector2D(0, 1)));
	TestTrue(TEXT("Alternate across speed and heading changes"), !Sides[0] && Sides[1] && !Sides[2] && Sides[3]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterPressBudgetTest, "Mattekar.Seasons.WinterFootprints.PressBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterPressBudgetTest::RunTest(const FString&)
{
	UAcWinterFootprints* Footprints = NewObject<UAcWinterFootprints>();
	Footprints->Grass.SetNum(3);
	TArray<FAcBiomeRestingPressV1::FStamp> Presses;
	Presses.SetNum(FAcBiomeRestingPressV1::MaxShaderStamps - 1);
	Presses.Last().Priority = FAcBiomeRestingPressV1::EPriority::RemotePlayer;
	Presses.Last().bCharacter = true;
	const int32 LastContact = Presses.Num() - 1;
	Footprints->AddGrassPresses(Presses);
	TestEqual(TEXT("Only the spare slot is used"), Presses.Num(), FAcBiomeRestingPressV1::MaxShaderStamps);
	Footprints->AddGrassPresses(Presses);
	TestEqual(TEXT("A full array stays bounded"), Presses.Num(), FAcBiomeRestingPressV1::MaxShaderStamps);
	TestTrue(TEXT("The last remote contact keeps its slot"), Presses[LastContact].bCharacter);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterPrintGroundTraceTest, "Mattekar.Seasons.WinterFootprints.GroundTrace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterPrintGroundTraceTest::RunTest(const FString&)
{
	UStaticMesh* SlabMesh = CreatePrintTestSlab(400.0f, 10.0f);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Slab builds"), SlabMesh) || !TestNotNull(TEXT("Preview world creates"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};

	// Drawn snow terrain at Z = 1000, bridge deck at Z = 1150 beside it.
	UStaticMeshComponent* Terrain = SpawnPrintTestSlab(*World, *SlabMesh, FVector(0.0, 0.0, 1000.0));
	Terrain->GetOwner()->Tags.Add(TEXT("AcTerrainSurface"));
	SpawnPrintTestSlab(*World, *SlabMesh, FVector(1000.0, 0.0, 1150.0));

	bool bBilinearCalled = false;
	const auto FarBilinear = [&bBilinearCalled](float& OutBilinear)
	{
		bBilinearCalled = true;
		OutBilinear = 810.0f; // 190 cm off drawn terrain, matching Holtburg slope (#8214)
		return true;
	};

	// 1. Drawn hillside where bilinear heightfield is 190 cm below drawn terrain: trace lands on drawn Z.
	float Ground = 0.0f;
	TestTrue(TEXT("Hillside print lands on drawn terrain despite 190 cm bilinear error"),
		UAcWinterFootprints::ResolvePrintGround(*World, FVector(0.0, 0.0, 1010.0), FarBilinear, Ground));
	TestNearlyEqual(TEXT("Hillside print Z matches drawn terrain"), Ground, 1000.0f, 0.05f);
	TestFalse(TEXT("Traced terrain hit skips bilinear fallback"), bBilinearCalled);

	// 2. Uphill mover sunk 40 cm into drawn slope still resolves onto drawn surface.
	TestTrue(TEXT("Sunk uphill mover resolves onto drawn terrain"),
		UAcWinterFootprints::ResolvePrintGround(*World, FVector(0.0, 0.0, 960.0), FarBilinear, Ground));
	TestNearlyEqual(TEXT("Sunk mover print Z matches drawn terrain"), Ground, 1000.0f, 0.05f);

	// 3. Airborne jump 60 cm above terrain is rejected.
	TestFalse(TEXT("Airborne mover above drawn terrain drops print"),
		UAcWinterFootprints::ResolvePrintGround(*World, FVector(0.0, 0.0, 1060.0), FarBilinear, Ground));

	// 4. Bridge deck (no AcTerrainSurface tag) is rejected.
	TestFalse(TEXT("Bridge deck drops snow footprint"),
		UAcWinterFootprints::ResolvePrintGround(*World, FVector(1000.0, 0.0, 1155.0), FarBilinear, Ground));

	// 5. Hidden stand-in above terrain is passed through to terrain.
	UStaticMeshComponent* HiddenStandIn = SpawnPrintTestSlab(*World, *SlabMesh, FVector(0.0, 0.0, 1020.0));
	HiddenStandIn->SetVisibility(false);
	TestTrue(TEXT("Hidden stand-in passes through to terrain"),
		UAcWinterFootprints::ResolvePrintGround(*World, FVector(0.0, 0.0, 1005.0), FarBilinear, Ground));
	TestNearlyEqual(TEXT("Pass-through print Z matches drawn terrain"), Ground, 1000.0f, 0.05f);

	// 6. Missing collision falls back to bilinear heightfield within 32 cm and rejects farther away.
	const auto FlatBilinear = [](float& OutBilinear)
	{
		OutBilinear = 1000.0f;
		return true;
	};
	TestTrue(TEXT("Missing collision falls back to bilinear within tolerance"),
		UAcWinterFootprints::ResolvePrintGround(*World, FVector(3000.0, 0.0, 1015.0), FlatBilinear, Ground));
	TestNearlyEqual(TEXT("Fallback Z uses bilinear height"), Ground, 1000.0f, 0.05f);
	TestFalse(TEXT("Missing collision rejects airborne mover past 32 cm"),
		UAcWinterFootprints::ResolvePrintGround(*World, FVector(3000.0, 0.0, 1050.0), FlatBilinear, Ground));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterPrintWaterlineTest, "Mattekar.Seasons.WinterFootprints.Waterline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterPrintWaterlineTest::RunTest(const FString&)
{
	const auto NoWater = [](float&) { return false; };
	const auto Lake = [](float& OutSurface)
	{
		OutSurface = 1000.0f;
		return true;
	};
	TestTrue(TEXT("Dry ground away from water prints"), UAcWinterFootprints::IsAboveWaterline(1000.0f, NoWater));
	TestFalse(TEXT("A flooded cell's terrain at the surface does not print"),
		UAcWinterFootprints::IsAboveWaterline(1000.0f, Lake));
	TestFalse(TEXT("A lakebed below the surface does not print"), UAcWinterFootprints::IsAboveWaterline(910.0f, Lake));
	TestFalse(TEXT("The wet margin of a bank does not print"), UAcWinterFootprints::IsAboveWaterline(1005.0f, Lake));
	TestTrue(TEXT("A bank above the waterline prints"), UAcWinterFootprints::IsAboveWaterline(1040.0f, Lake));
	return true;
}
#endif
