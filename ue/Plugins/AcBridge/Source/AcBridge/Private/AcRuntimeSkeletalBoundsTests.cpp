#include "AcRuntimeSkeletalMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSkeletalAnimatedBoundsTest,
	"Mattekar.RuntimeContent.SkeletalMesh.AnimatedBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Two keys of a door clip: the leaf part closed, then turned EndDegrees about its Z hinge. */
static TArray<uint8> MakeDoorStream(float EndDegrees)
{
	TArray<uint8> Stream;
	for (int32 Key = 0; Key < 2; ++Key)
	{
		const float Radians = FMath::DegreesToRadians(Key == 0 ? 0.0f : EndDegrees);
		const FTransform3f Poses[] = {FTransform3f::Identity,
			FTransform3f(FQuat4f(FVector3f::UpVector, Radians), FVector3f::ZeroVector)};
		Stream.Append(reinterpret_cast<const uint8*>(Poses), sizeof(Poses));
	}
	return Stream;
}

// A door: one leaf part hinged at the origin, 100 cm wide along +X and 200 cm tall. Open (90 deg
// about Z) the leaf lies along +Y, wholly outside its closed-pose box.
bool FAcRuntimeSkeletalAnimatedBoundsTest::RunTest(const FString&)
{
	FAcRuntimeSkeletalMeshData Data;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FAcRuntimeSkeletalBone Bone;
		Bone.Name = FName(*FString::Printf(TEXT("Bone%d"), Index));
		Bone.ParentIndex = Index == 0 ? INDEX_NONE : 0;
		Data.Bones.Add(Bone);
	}
	const FVector3f Corners[] = {{0, 0, 0}, {100, 0, 0}, {100, 5, 200}, {0, 5, 200}};
	for (const FVector3f& Corner : Corners)
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = Corner;
		Vertex.BoneIndex = 1;
		Data.Vertices.Add(Vertex);
	}
	Data.Indices = {0, 1, 2, 0, 2, 3};

	const FVector ClosedLeaf(90, 2, 100);
	const FVector OpenLeaf(-2, 90, 100);
	const FAcRuntimeSkeletalBoundsBasis Basis = FAcRuntimeSkeletalMesh::MakeBoundsBasis(Data);
	// Its underside (#10178) is the foot of the leaf, from end to end, each cell at its lowest.
	FBox3f Underside(ForceInit);
	bool bOnTheFloor = !Basis.Soles.IsEmpty();
	for (const FAcRuntimeSkeletalBoundsBasis::FSole& Sole : Basis.Soles)
	{
		Underside += Sole.Point;
		bOnTheFloor = bOnTheFloor && Sole.Bone == 1 && FMath::IsNearlyZero(Sole.Point.Z, 0.1f);
	}
	TestTrue(TEXT("the underside is the foot of the leaf"), bOnTheFloor);
	TestTrue(TEXT("from end to end"), FMath::IsNearlyZero(Underside.Min.X, 0.1f) && FMath::IsNearlyEqual(Underside.Max.X, 100.0f, 0.1f));
	const TArray<uint8> OpenStream = MakeDoorStream(90.0f);
	const FBox Measured = FAcRuntimeSkeletalMesh::MeasurePoseStream(Basis, OpenStream, 2, 2);
	TestTrue(TEXT("measured box is valid"), bool(Measured.IsValid));
	TestTrue(TEXT("measured box holds the closed leaf"), Measured.IsInsideOrOn(ClosedLeaf));
	TestTrue(TEXT("measured box holds the open leaf"), Measured.IsInsideOrOn(OpenLeaf));
	TestFalse(TEXT("a stream that does not match its counts is not measured"),
		bool(FAcRuntimeSkeletalMesh::MeasurePoseStream(Basis, OpenStream, 2, 3).IsValid));
	// Neither key of a 170 deg swing reaches +Y past 18 cm; playback passes near the open pose
	// between them. (A full half turn is ambiguous: shortest-path blending may swing either way.)
	TestTrue(TEXT("a swing between keys is measured"),
		FAcRuntimeSkeletalMesh::MeasurePoseStream(Basis, MakeDoorStream(170.0f), 2, 2).IsInsideOrOn(OpenLeaf));
	// A rig driven pose by pose (the creature pilot, #2458) measures component-space poses.
	const FTransform OpenPose[] = {FTransform::Identity,
		FTransform(FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0)), FVector::ZeroVector)};
	const FBox OpenMeasured = FAcRuntimeSkeletalMesh::MeasureComponentPose(Basis, MakeArrayView(OpenPose));
	TestTrue(TEXT("a component-space pose holds the open leaf"), OpenMeasured.IsInsideOrOn(OpenLeaf));
	TestFalse(TEXT("a component-space pose is only its own pose"), OpenMeasured.IsInsideOrOn(ClosedLeaf));
	TestFalse(TEXT("a pose that misses a bone is not measured"),
		bool(FAcRuntimeSkeletalMesh::MeasureComponentPose(Basis, MakeArrayView(OpenPose, 1)).IsValid));

	USkeleton* Skeleton = nullptr;
	FString Error;
	TStrongObjectPtr<USkeletalMesh> Mesh(FAcRuntimeSkeletalMesh::Build(Data, Skeleton, Error));
	if (!TestNotNull(*Error, Mesh.Get()))
	{
		return false;
	}
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(World);
	Component->SetSkeletalMesh(Mesh.Get());
	Component->RegisterComponentWithWorld(World);

	TestFalse(TEXT("rest-pose bounds miss the open leaf"), Component->Bounds.GetBox().IsInsideOrOn(OpenLeaf));
	FAcRuntimeSkeletalMesh::IncludeBounds(*Mesh, Measured);
	const FBox Widened = Mesh->GetBounds().GetBox();
	TestTrue(TEXT("widened bounds hold the open leaf"), Widened.IsInsideOrOn(OpenLeaf));
	TestTrue(TEXT("widened bounds keep the closed leaf"), Widened.IsInsideOrOn(ClosedLeaf));
	TestTrue(TEXT("a component already using the mesh is refreshed"),
		Component->Bounds.GetBox().IsInsideOrOn(OpenLeaf));
	FAcRuntimeSkeletalMesh::IncludeBounds(*Mesh, FBox(FVector(10), FVector(20)));
	TestTrue(TEXT("a smaller box never shrinks the bounds"), Mesh->GetBounds().GetBox().Equals(Widened));
	// #4389: the widened bounds cover every pose played, so a shot frames the pose drawn now instead.
	const FBox Drawn = FAcRuntimeSkeletalMesh::MeasureDrawnPose(Basis, *Component);
	TestTrue(TEXT("the drawn (closed) pose holds the closed leaf"), bool(Drawn.IsValid) && Drawn.IsInsideOrOn(ClosedLeaf));
	TestFalse(TEXT("the drawn pose is not every pose played"), Drawn.IsInsideOrOn(OpenLeaf));
	const FAcRuntimeSkeletalBoundsBasis OtherRig{{INDEX_NONE}, {FTransform::Identity}, {FBox3f(FVector3f(0), FVector3f(1))}};
	TestFalse(TEXT("a basis for another rig is not measured"),
		bool(FAcRuntimeSkeletalMesh::MeasureDrawnPose(OtherRig, *Component).IsValid));
	return true;
}

#endif
