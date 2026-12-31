// A native DAT-exported tree stops the follow camera at its trunk, not at its cut-out leaves (#8963): the
// rule runs on runtime-built meshes shaped like retail trees (a closed trunk and crossed leaf cards, the
// trunk in opaque bark or in the leaves' own cut-out surface), placed as the world streamer places scenery.

#if WITH_DEV_AUTOMATION_TESTS
#include "AcFoliageCanopy.h"
#include "AcRuntimeStaticMesh.h"
#include "AcWeatherCanopies.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/Package.h"
#include "Util/AcMeshCollision.h"

static constexpr float NativeTrunkHalfWidth = 30.0f;
static constexpr float NativeTrunkTop = 500.0f;

static void AddNativeQuad(FAcRuntimeStaticMeshData& Data, const FVector3f& A, const FVector3f& B, const FVector3f& C,
	const FVector3f& D)
{
	const uint32 First = Data.Vertices.Num();
	const FVector3f Normal = FVector3f::CrossProduct(B - A, C - A).GetSafeNormal();
	for (const FVector3f& Corner : {A, B, C, D})
	{
		Data.Vertices.Add(FAcRuntimeStaticMeshVertex{Corner, Normal, FVector2f(0.0f, 0.0f)});
	}
	Data.Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
}

// Section 0: a square trunk, 60 cm across, to 5 m. Section 1: two crossed 4 m leaf cards from 3 m to 7 m.
static UStaticMesh* CreateNativeTree(UMaterialInterface& Bark, UMaterialInterface& Leaves)
{
	FAcRuntimeStaticMeshData Data;
	const float H = NativeTrunkHalfWidth;
	const FVector3f Corners[4] = {{-H, -H, 0.0f}, {H, -H, 0.0f}, {H, H, 0.0f}, {-H, H, 0.0f}};
	for (int32 Side = 0; Side < 4; ++Side)
	{
		const FVector3f& A = Corners[Side];
		const FVector3f& B = Corners[(Side + 1) % 4];
		const FVector3f Up(0.0f, 0.0f, NativeTrunkTop);
		AddNativeQuad(Data, A, B, B + Up, A + Up);
	}
	Data.Sections.Add(FAcRuntimeStaticMeshSection{0x08000001u, 0, static_cast<uint32>(Data.Indices.Num())});
	const uint32 LeafFirst = Data.Indices.Num();
	AddNativeQuad(Data, {-200.0f, 0.0f, 300.0f}, {200.0f, 0.0f, 300.0f}, {200.0f, 0.0f, 700.0f}, {-200.0f, 0.0f, 700.0f});
	AddNativeQuad(Data, {0.0f, -200.0f, 300.0f}, {0.0f, 200.0f, 300.0f}, {0.0f, 200.0f, 700.0f}, {0.0f, -200.0f, 700.0f});
	Data.Sections.Add(FAcRuntimeStaticMeshSection{0x08000002u, LeafFirst, Data.Indices.Num() - LeafFirst});
	FAcRuntimeStaticMeshLod Lod;
	Lod.Data = &Data;
	Lod.Materials = {&Bark, &Leaves};
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, MakeArrayView(&Lod, 1), Error);
}

// The camera's own walk: step past every hit IsOpaqueCameraBlocker rejects. Null when nothing stops the ray.
static const UPrimitiveComponent* NativeTreeCameraBlocker(const UWorld& World, const FVector& Start, const FVector& End)
{
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcNativeFoliageCameraTest), true);
	Query.bReturnFaceIndex = true;
	const FVector Direction = (End - Start).GetSafeNormal();
	FVector From = Start;
	for (int32 Step = 0; Step < 16; ++Step)
	{
		FHitResult Hit;
		if (!World.LineTraceSingleByChannel(Hit, From, End, ECC_Camera, Query))
		{
			return nullptr;
		}
		if (AcUtil::IsOpaqueCameraBlocker(Hit))
		{
			return Hit.GetComponent();
		}
		From = Hit.Location + Direction;
	}
	return nullptr;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeFoliageCameraTest, "Mattekar.Rendering.Presentation.NativeFoliageCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeFoliageCameraTest::RunTest(const FString&)
{
	UMaterial* Leaves = NewObject<UMaterial>(GetTransientPackage());
	Leaves->BlendMode = BLEND_Masked;
	Leaves->TwoSided = true;
	UMaterialInterface* Bark = UMaterial::GetDefaultMaterial(MD_Surface);
	UStaticMesh* Tree = CreateNativeTree(*Bark, *Leaves);
	UStaticMesh* CutOutTree = CreateNativeTree(*Leaves, *Leaves);
	UStaticMesh* Column = CreateNativeTree(*Bark, *Bark);
	if (!TestNotNull(TEXT("native tree builds"), Tree) || !TestNotNull(TEXT("cut-out tree builds"), CutOutTree) ||
		!TestNotNull(TEXT("opaque column builds"), Column))
	{
		return false;
	}
	TestTrue(TEXT("a native tree takes a trunk core"), AcUtil::UseNativeFoliageCameraCore(*Tree));
	TestTrue(TEXT("and keeps it on the next placement"), AcUtil::UseNativeFoliageCameraCore(*Tree));
	TestTrue(TEXT("a tree whose trunk shares the leaves' surface takes one too"),
		AcUtil::UseNativeFoliageCameraCore(*CutOutTree));
	TestFalse(TEXT("an all-opaque mesh keeps its render-triangle body"), AcUtil::UseNativeFoliageCameraCore(*Column));
	TestTrue(TEXT("the core is the trunk alone"), Tree->GetBodySetup()->AggGeom.ConvexElems.Num() > 0 &&
		Tree->GetBodySetup()->CollisionTraceFlag == CTF_UseSimpleAsComplex);

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("preview world"), World))
	{
		return false;
	}
	// Placed as the world streamer places scenery: an instanced component with the camera body.
	const auto Place = [World](UStaticMesh& Mesh, const FVector& Location)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UInstancedStaticMeshComponent* Grove = NewObject<UInstancedStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Grove);
		Grove->SetStaticMesh(&Mesh);
		AcUtil::EnableCameraCollision(Grove);
		Grove->RegisterComponent();
		Grove->AddInstance(FTransform(Location), true);
		return Grove;
	};
	const UInstancedStaticMeshComponent* Placed = Place(*Tree, FVector::ZeroVector);
	const UInstancedStaticMeshComponent* CutOut = Place(*CutOutTree, FVector(0.0, 5000.0, 0.0));
	const UInstancedStaticMeshComponent* Opaque = Place(*Column, FVector(5000.0, 0.0, 0.0));

	TestTrue(TEXT("the camera stops at the trunk"),
		NativeTreeCameraBlocker(*World, FVector(-1000, 100, 200), FVector(1000, 100, 200)) == nullptr &&
		NativeTreeCameraBlocker(*World, FVector(-1000, 0, 200), FVector(1000, 0, 200)) == Placed);
	TestTrue(TEXT("the camera passes through the crown above the trunk"),
		NativeTreeCameraBlocker(*World, FVector(-1000, 50, 600), FVector(1000, 50, 600)) == nullptr);
	TestTrue(TEXT("and through the leaves beside the trunk"),
		NativeTreeCameraBlocker(*World, FVector(100, -1000, 400), FVector(100, 1000, 400)) == nullptr);
	TestTrue(TEXT("the cut-out tree stops the camera at its trunk"),
		NativeTreeCameraBlocker(*World, FVector(-1000, 5000, 200), FVector(1000, 5000, 200)) == CutOut);
	TestTrue(TEXT("and passes it through its crown"),
		NativeTreeCameraBlocker(*World, FVector(-1000, 5050, 600), FVector(1000, 5050, 600)) == nullptr);
	TestTrue(TEXT("an all-opaque mesh still stops the camera on the same faces"),
		NativeTreeCameraBlocker(*World, FVector(4000, 50, 600), FVector(6000, 50, 600)) == Opaque);

	// A component that registered with the mesh before it took its core (another placement path sharing the
	// mesh) is rebuilt from the core too.
	UStaticMesh* LateTree = CreateNativeTree(*Bark, *Leaves);
	if (!TestNotNull(TEXT("late tree builds"), LateTree))
	{
		World->DestroyWorld(false);
		return false;
	}
	const UInstancedStaticMeshComponent* Late = Place(*LateTree, FVector(-5000.0, 0.0, 0.0));
	TestTrue(TEXT("before its core the late tree's crown stops the camera"),
		NativeTreeCameraBlocker(*World, FVector(-6000, 50, 600), FVector(-4000, 50, 600)) == Late);
	TestTrue(TEXT("the late tree takes a trunk core"), AcUtil::UseNativeFoliageCameraCore(*LateTree));
	TestTrue(TEXT("its registered component then passes the camera through the crown"),
		NativeTreeCameraBlocker(*World, FVector(-6000, 50, 600), FVector(-4000, 50, 600)) == nullptr);
	TestTrue(TEXT("and stops it at the trunk"),
		NativeTreeCameraBlocker(*World, FVector(-6000, 0, 200), FVector(-4000, 0, 200)) == Late);

	// The leaves still keep the rain off: weather finds the tree by its trunk and reads its canopy.
	FAcWeatherCanopies Canopies;
	const FCollisionQueryParams WeatherQuery(SCENE_QUERY_STAT(AcNativeFoliageCanopyTest), true);
	const auto CoveredAt = [&](const FVector& Point)
	{
		Canopies.Gather(*World, FBox(Point - FVector(10.0), Point + FVector(10.0, 10.0, 5000.0)), WeatherQuery);
		double Fraction = 0.0;
		return Canopies.Intersect(Point, Point + FVector(0, 0, 100000), Fraction);
	};
	TestTrue(TEXT("weather finds the crown over a point under the native tree"), CoveredAt(FVector(150, 0, 100)));
	TestFalse(TEXT("and not over open ground"), CoveredAt(FVector(1500, 0, 100)));
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

#endif
