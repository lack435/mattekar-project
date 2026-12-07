#include "AcWorldOverlayAnchor.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcRuntimeSkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldOverlayReferenceBoundsTest,
	"AcBridge.WorldOverlayAnchor.GrowthHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldOverlayReferenceBoundsTest::RunTest(const FString&)
{
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	// A humanoid and a short, wide creature: neither anchor assumes a human's height or a head bone.
	for (const FVector3f& Size : {FVector3f(20, 10, 180), FVector3f(120, 60, 40)})
	{
		FAcRuntimeSkeletalMeshData Data;
		FAcRuntimeSkeletalBone Root;
		Root.Name = TEXT("Root");
		Data.Bones.Add(Root);
		FAcRuntimeSkeletalBone Part;
		Part.Name = TEXT("Part00");
		Part.ParentIndex = 0;
		Data.Bones.Add(Part);
		const FVector3f Corners[] = {{-Size.X, -Size.Y, 0}, {Size.X, -Size.Y, 0},
			{Size.X, Size.Y, Size.Z}, {-Size.X, Size.Y, Size.Z}};
		for (const FVector3f& Corner : Corners)
		{
			FAcRuntimeSkinnedVertex Vertex;
			Vertex.Position = Corner;
			Vertex.BoneIndex = 1;
			Data.Vertices.Add(Vertex);
		}
		Data.Indices = {0, 1, 2, 0, 2, 3};
		USkeleton* Skeleton = nullptr;
		FString Error;
		TStrongObjectPtr<USkeletalMesh> Mesh(FAcRuntimeSkeletalMesh::Build(Data, Skeleton, Error));
		if (!TestNotNull(*Error, Mesh.Get()))
		{
			return false;
		}
		ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>();
		Actor->SetActorLocation(FVector(100, 200, 30));
		Actor->SetActorRotation(FRotator(0, 35, 0));
		Actor->SetActorScale3D(FVector(1.5));
		Actor->GetSkeletalMeshComponent()->SetSkeletalMesh(Mesh.Get());
		const FVector Head = AcWorldOverlayAnchor::HeadOffset(*Actor);
		const FVector Legs = AcWorldOverlayAnchor::LegsOffset(*Actor);
		TestTrue(TEXT("head respects geometry height and component scale"),
			FMath::IsNearlyEqual(Head.Z, Size.Z * 1.5));
		TestTrue(TEXT("legs respect geometry height and component scale"),
			FMath::IsNearlyEqual(Legs.Z, Size.Z * 0.25 * 1.5));
		const FBox Expanded(FVector(-300, -300, -100), FVector(300, 300, 400));
		FAcRuntimeSkeletalMesh::IncludeBounds(*Mesh, Expanded);
		FAcRuntimeSkeletalMesh::IncludeBounds(*Mesh, FBox(FVector(-400), FVector(500)));
		TestTrue(TEXT("render bounds still grow"), Mesh->GetBounds().GetBox().IsInsideOrOn(Expanded));
		TestTrue(TEXT("head ignores accumulated animation bounds"), AcWorldOverlayAnchor::HeadOffset(*Actor).Equals(Head));
		TestTrue(TEXT("legs ignore accumulated animation bounds"), AcWorldOverlayAnchor::LegsOffset(*Actor).Equals(Legs));
		// An outfit built after its shared rig grew starts with its own reference geometry, then includes that rig.
		TStrongObjectPtr<USkeletalMesh> Rebuilt(FAcRuntimeSkeletalMesh::Build(Data, Skeleton, Error));
		if (!TestNotNull(*Error, Rebuilt.Get()))
		{
			return false;
		}
		FAcRuntimeSkeletalMesh::IncludeBounds(*Rebuilt, Mesh->GetBounds().GetBox());
		Actor->GetSkeletalMeshComponent()->SetSkeletalMesh(Rebuilt.Get());
		TestTrue(TEXT("late outfit rebuild preserves the reference head"), AcWorldOverlayAnchor::HeadOffset(*Actor).Equals(Head));
		TestTrue(TEXT("late outfit rebuild preserves the reference legs"), AcWorldOverlayAnchor::LegsOffset(*Actor).Equals(Legs));
	}
	return true;
}

#endif
