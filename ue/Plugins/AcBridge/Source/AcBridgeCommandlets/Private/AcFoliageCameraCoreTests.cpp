// Foliage stops the follow camera at its trunk, not at its leaves, branches or twigs: the rule runs on a
// synthetic tree (a closed trunk, a thin branch tube and a crown of leaf cards) and a trunkless bush.

#include "AcAuthoredMeshCollision.h"
#include "AcFoliageCameraCore.h"
#include "AcFoliageCanopy.h"
#include "AcFoliageTrunkCore.h"
#include "AcHoltburgPreviewLibrary.h"
#include "AcWeatherCanopies.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

static constexpr double TrunkRadius = 40.0;
static constexpr double TrunkTop = 600.0;

// A closed tube of Sides around (X, Y), from Bottom to Top in Rings rings, its faces outward.
static void AddTube(TArray<FVector>& Vertices, TArray<int32>& Triangles, double X, double Y, double Radius,
	double Bottom, double Top, int32 Sides, int32 Rings)
{
	const int32 First = Vertices.Num();
	for (int32 Ring = 0; Ring <= Rings; ++Ring)
	{
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const double Angle = UE_DOUBLE_TWO_PI * Side / Sides;
			Vertices.Add(FVector(X + Radius * FMath::Cos(Angle), Y + Radius * FMath::Sin(Angle),
				FMath::Lerp(Bottom, Top, static_cast<double>(Ring) / Rings)));
		}
	}
	for (int32 Ring = 0; Ring < Rings; ++Ring)
	{
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const int32 A = First + Ring * Sides + Side;
			const int32 B = First + Ring * Sides + (Side + 1) % Sides;
			Triangles.Append({A, B + Sides, B, A, A + Sides, B + Sides});
		}
	}
}

// A vertical 60 cm leaf card in the XZ plane centred on Center: open, so it never encloses an area.
static void AddCard(TArray<FVector>& Vertices, TArray<int32>& Triangles, const FVector& Center)
{
	const int32 First = Vertices.Num();
	Vertices.Append({Center + FVector(-30, 0, -30), Center + FVector(30, 0, -30), Center + FVector(30, 0, 30),
		Center + FVector(-30, 0, 30)});
	Triangles.Append({First, First + 1, First + 2, First, First + 2, First + 3});
}

static void AddCrown(TArray<FVector>& Vertices, TArray<int32>& Triangles, double Bottom)
{
	for (int32 X = -3; X <= 3; ++X)
	{
		for (int32 Y = -3; Y <= 3; ++Y)
		{
			AddCard(Vertices, Triangles, FVector(X * 100.0 + 10.0, Y * 100.0, Bottom + 50.0));
			AddCard(Vertices, Triangles, FVector(X * 100.0 + 10.0, Y * 100.0 + 50.0, Bottom + 200.0));
		}
	}
}

static UStaticMesh* BuildPlant(const TArray<FVector>& Vertices, const TArray<int32>& Triangles, UMaterialInterface* Material)
{
	TArray<FLinearColor> Colors;
	Colors.Init(FLinearColor::White, Vertices.Num());
	TArray<FVector2D> Uvs;
	Uvs.Init(FVector2D::ZeroVector, Vertices.Num());
	return UAcHoltburgPreviewLibrary::CreateGrassMesh(Vertices, Triangles, Colors, Uvs, Material, FString());
}

// The follow camera's query: ECC_Camera, complex, the body the mesh saved.
static UStaticMeshComponent* PlaceForCamera(UWorld& World, UStaticMesh& Mesh)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Component->SetStaticMesh(&Mesh);
	Component->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Component->SetCollisionResponseToAllChannels(ECR_Ignore);
	Component->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	Component->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block); // WeatherBlocker
	Component->RegisterComponent();
	return Component;
}

static bool CameraRayHits(const UWorld& World, const FVector& Start, const FVector& End, FHitResult& OutHit)
{
	return World.LineTraceSingleByChannel(OutHit, Start, End, ECC_Camera,
		FCollisionQueryParams(SCENE_QUERY_STAT(AcFoliageCameraCoreTest), true));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFoliageCameraCoreTest, "Mattekar.Rendering.Presentation.FoliageCameraCore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFoliageCameraCoreTest::RunTest(const FString&)
{
	UMaterial* Foliage = NewObject<UMaterial>(GetTransientPackage());
	Foliage->SetShadingModel(MSM_TwoSidedFoliage);
	UMaterial* MaskedCard = NewObject<UMaterial>(GetTransientPackage());
	MaskedCard->BlendMode = BLEND_Masked;
	MaskedCard->TwoSided = true;
	UMaterialInterface* Opaque = UMaterial::GetDefaultMaterial(MD_Surface);
	TestTrue(TEXT("two-sided foliage shading is foliage"), AcFoliageCameraCore::IsFoliageMaterial(Foliage));
	TestFalse(TEXT("a two-sided masked cut-out (a door grille, a reed shade) is not foliage"),
		AcFoliageCameraCore::IsFoliageMaterial(MaskedCard));
	TestFalse(TEXT("an opaque surface is not"), AcFoliageCameraCore::IsFoliageMaterial(Opaque));

	// A tree: a 40 cm trunk to 6 m, a 4 cm branch tube in the crown, and cards around and above both.
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	AddTube(Vertices, Triangles, 0.0, 0.0, TrunkRadius, 0.0, TrunkTop, 16, 6);
	AddTube(Vertices, Triangles, 150.0, 0.0, 4.0, 450.0, 750.0, 8, 3);
	AddCrown(Vertices, Triangles, 550.0);
	AddCard(Vertices, Triangles, FVector(100.0, 0.0, 250.0));

	TArray<FVector3f> Positions;
	for (const FVector& Vertex : Vertices)
	{
		Positions.Add(FVector3f(Vertex));
	}
	TArray<uint32> Indices;
	for (const int32 Index : Triangles)
	{
		Indices.Add(static_cast<uint32>(Index));
	}
	const TArray<FKConvexElem> Core = AcFoliageTrunkCore::DeriveTrunkCore(Positions, Indices);
	if (!TestTrue(TEXT("the trunk yields a core"), Core.Num() > 0))
	{
		return false;
	}
	double Lowest = TNumericLimits<double>::Max();
	double Highest = TNumericLimits<double>::Lowest();
	double Widest = 0.0;
	for (const FKConvexElem& Hull : Core)
	{
		for (const FVector& Point : Hull.VertexData)
		{
			Lowest = FMath::Min(Lowest, Point.Z);
			Highest = FMath::Max(Highest, Point.Z);
			Widest = FMath::Max(Widest, FVector2D(Point.X, Point.Y).Size());
		}
	}
	TestTrue(TEXT("the core reaches the trunk's foot"), Lowest <= 1.0);
	TestTrue(TEXT("the core climbs most of the trunk"), Highest >= 0.75 * TrunkTop);
	TestTrue(TEXT("the core ends where the trunk does"), Highest <= TrunkTop);
	TestTrue(TEXT("the core keeps to the trunk, not the branch or the cards"), Widest <= TrunkRadius + 1.0);

	UStaticMesh* Tree = BuildPlant(Vertices, Triangles, Foliage);
	UStaticMesh* Bush = nullptr;
	{
		TArray<FVector> BushVertices;
		TArray<int32> BushTriangles;
		AddTube(BushVertices, BushTriangles, 0.0, 0.0, 3.0, 0.0, 120.0, 8, 2);
		AddCrown(BushVertices, BushTriangles, 0.0);
		Bush = BuildPlant(BushVertices, BushTriangles, Foliage);
	}
	UStaticMesh* Column = BuildPlant(Vertices, Triangles, Opaque);
	if (!TestNotNull(TEXT("tree mesh builds"), Tree) || !TestNotNull(TEXT("bush mesh builds"), Bush) ||
		!TestNotNull(TEXT("opaque mesh builds"), Column))
	{
		return false;
	}
	TestTrue(TEXT("the tree is foliage"), AcFoliageCameraCore::IsFoliageMesh(*Tree));
	TestFalse(TEXT("the same shape in an opaque material is not"), AcFoliageCameraCore::IsFoliageMesh(*Column));
	TestFalse(TEXT("a mesh that is not foliage keeps its body"), AcFoliageCameraCore::ApplyFoliageCollision(*Column));
	TestTrue(TEXT("the tree's render-triangle body is refused"),
		AcAuthoredMeshCollision::Check(*Tree).Contains(TEXT("is foliage")));
	TestTrue(TEXT("the tree saves a trunk core"), AcFoliageCameraCore::ApplyFoliageCollision(*Tree));
	TestFalse(TEXT("saving it again changes nothing"), AcFoliageCameraCore::ApplyFoliageCollision(*Tree));
	TestTrue(TEXT("the tree's trunk core passes"), AcAuthoredMeshCollision::Check(*Tree).IsEmpty());
	TestTrue(TEXT("the bush saves a core"), AcFoliageCameraCore::ApplyFoliageCollision(*Bush));
	TestEqual(TEXT("a bush with no trunk has an empty core"), Bush->GetBodySetup()->AggGeom.GetElementCount(), 0);
	TestTrue(TEXT("an empty core passes for foliage"), AcAuthoredMeshCollision::Check(*Bush).IsEmpty());

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("preview world"), World))
	{
		return false;
	}
	PlaceForCamera(*World, *Tree);
	FHitResult Hit;
	TestTrue(TEXT("the camera stops at the trunk"),
		CameraRayHits(*World, FVector(-1000, 0, 300), FVector(1000, 0, 300), Hit) &&
		FMath::IsNearlyEqual(Hit.Location.X, -TrunkRadius, 5.0));
	TestFalse(TEXT("the camera passes the low card beside the trunk"),
		CameraRayHits(*World, FVector(100, -1000, 250), FVector(100, 1000, 250), Hit));
	TestFalse(TEXT("the camera passes through the crown"),
		CameraRayHits(*World, FVector(-1000, 0, 750), FVector(1000, 0, 750), Hit));
	TestFalse(TEXT("the camera passes the branch"),
		CameraRayHits(*World, FVector(150, -1000, 650), FVector(150, 1000, 650), Hit));

	// Weather still treats the crown as cover: the shelter test's upward ray and a slanted rain drop.
	const UAcFoliageCanopy* Canopy = AcFoliageCameraCore::FindCanopy(*Tree);
	if (TestNotNull(TEXT("the tree saves a canopy"), Canopy))
	{
		double Fraction = 0.0;
		TestTrue(TEXT("the canopy covers a point under the crown"),
			Canopy->IntersectSegment(FVector(200, 200, 150), FVector(200, 200, 100000), Fraction));
		TestFalse(TEXT("the canopy does not cover open ground beside the tree"),
			Canopy->IntersectSegment(FVector(1000, 0, 150), FVector(1000, 0, 100000), Fraction));
		const FVector DropStart(200, 200, 2000);
		const FVector DropEnd(400, 200, 0);
		const bool bDropLands = Canopy->IntersectSegment(DropStart, DropEnd, Fraction);
		const double LandingZ = FMath::Lerp(DropStart, DropEnd, Fraction).Z;
		TestTrue(TEXT("a slanted drop lands in the crown, not on the ground under it"),
			bDropLands && LandingZ >= 570.0 && LandingZ <= 781.0);
	}
	TestNotNull(TEXT("the bush saves a canopy"), AcFoliageCameraCore::FindCanopy(*Bush));

	// The weather query finds the tree by its trunk body, placed alone or as an instance.
	UInstancedStaticMeshComponent* Grove = NewObject<UInstancedStaticMeshComponent>(World->SpawnActor<AActor>());
	Grove->SetStaticMesh(Tree);
	Grove->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Grove->SetCollisionResponseToAllChannels(ECR_Ignore);
	Grove->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block); // WeatherBlocker
	Grove->RegisterComponent();
	Grove->AddInstance(FTransform(FRotator(0, 90, 0), FVector(5000, 0, 0), FVector(2.0)), true);
	FAcWeatherCanopies Canopies;
	const FCollisionQueryParams WeatherQuery(SCENE_QUERY_STAT(AcFoliageCanopyTest), true);
	const auto CoveredAt = [&](const FVector& Point)
	{
		Canopies.Gather(*World, FBox(Point - FVector(10.0), Point + FVector(10.0, 10.0, 5000.0)), WeatherQuery);
		double Fraction = 0.0;
		return Canopies.Intersect(Point, Point + FVector(0, 0, 100000), Fraction);
	};
	TestTrue(TEXT("weather finds the crown over a point under the placed tree"), CoveredAt(FVector(200, 200, 150)));
	TestFalse(TEXT("and not over open ground"), CoveredAt(FVector(2500, 0, 150)));
	// The instance turns 90 degrees and doubles: its crown spans about 640 cm around it.
	TestTrue(TEXT("weather finds the crown of an instanced tree"), CoveredAt(FVector(5000 - 500, 500, 150)));
	TestFalse(TEXT("and not past its scaled crown"), CoveredAt(FVector(5000 + 900, 0, 150)));
	// A drop path outside the gathered footprint asks for a wider gather; height does not.
	TestTrue(TEXT("a gather holds a path over its footprint at any height"),
		Canopies.HoldsFootprint(FBox(FVector(5900, 0, -9000), FVector(5905, 5, 9000))));
	TestFalse(TEXT("but not one that drifts past it"),
		Canopies.HoldsFootprint(FBox(FVector(5900, 0, 0), FVector(6500, 0, 100))));
	World->DestroyWorld(false);

	// An importer's own capsule stays the core.
	UBodySetup& Authored = *Bush->GetBodySetup();
	FKSphylElem& Capsule = Authored.AggGeom.SphylElems.AddDefaulted_GetRef();
	Capsule.Radius = 10.0f;
	Capsule.Length = 50.0f;
	TestTrue(TEXT("an authored capsule is an authored core"), AcFoliageCameraCore::HasAuthoredCore(Authored));
	TestFalse(TEXT("and is kept"), AcFoliageCameraCore::ApplyFoliageCollision(*Bush));
	TestEqual(TEXT("the capsule survives"), Authored.AggGeom.SphylElems.Num(), 1);
	return !HasAnyErrors();
}

#endif
