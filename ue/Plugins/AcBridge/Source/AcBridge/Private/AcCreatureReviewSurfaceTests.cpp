#include "AcCreatureReviewSurface.h"
#include "AcCreatureReviewSession.h"
#include "AcCreaturePilotComponent.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureReviewSurfaceTest,
	"AcBridge.CreaturePilot.ReviewSurfacePicking", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreatureReviewSurfaceTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Data;
	Data.Bones = {{TEXT("Root"), INDEX_NONE, FTransform::Identity}, {TEXT("Moving"), 0, FTransform::Identity}};
	for (int32 Layer = 0; Layer < 2; ++Layer)
	{
		for (const FVector2f XY : {FVector2f(-10,-10), FVector2f(10,-10), FVector2f(0,10)})
		{
			FAcRuntimeSkinnedVertex V;
			V.Position = FVector3f(XY.X, XY.Y, Layer * 10);
			V.UV = (XY + FVector2f(10,10)) / 20;
			V.BoneIndex = Layer;
			Data.Vertices.Add(V);
		}
	}
	// Far triangle first; reverse the near winding so picking cannot depend on it.
	Data.Indices = {0,1,2,3,5,4};
	USkeleton* Skeleton = nullptr;
	FString Error;
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(Data, Skeleton, Error);
	if (!TestNotNull(*Error, Mesh)) { return false; }
	auto* Component = NewObject<UAcCreaturePilotComponent>();
	Component->SetSkeletalMesh(Mesh);
	TestTrue(TEXT("standalone fixture allocates pose buffers"), Component->AllocateTransformData());
	Component->RefreshBoneTransforms();
	const FTransform World(FRotator(0,40,0), FVector(100,200,300), FVector(2,1.5,3));
	Component->SetWorldTransform(World);
	const FVector Origin = World.TransformPosition(FVector(0,0,20));
	const FVector Direction = World.TransformVectorNoScale(FVector(0,0,-1));
	FAcCreatureReviewSurfacePoint Point;
	if (!TestTrue(TEXT("pick deformed mesh in transformed component"), AcPickCreatureReviewSurface(*Component, Origin, Direction, Point))) { return false; }
	TestEqual(TEXT("nearest triangle wins over first triangle"), Point.Triangle, 1);
	TestTrue(TEXT("interpolated source UV"), Point.UV.Equals(FVector2D(.5,.5), 0.0001));
	FVector Position;
	TestTrue(TEXT("marker resolves on surface"), AcCreatureReviewSurfacePosition(*Component, Point, Position));
	TestTrue(TEXT("near surface location"), Position.Equals(World.TransformPosition(FVector(0,0,10)), 0.001));
	Component->SetBoneTransformByName(TEXT("Moving"), FTransform(FVector(0,0,5)), EBoneSpaces::ComponentSpace);
	Component->RefreshBoneTransforms();
	TestTrue(TEXT("marker survives pose change"), AcCreatureReviewSurfacePosition(*Component, Point, Position));
	TestTrue(TEXT("marker follows skinned triangle"), Position.Equals(World.TransformPosition(FVector(0,0,15)), 0.001));
	TestTrue(TEXT("repick uses current posed geometry"), AcPickCreatureReviewSurface(*Component, Origin, Direction, Point));
	AcCreatureReviewSurfacePosition(*Component, Point, Position);
	TestTrue(TEXT("repick hits posed surface"), Position.Equals(World.TransformPosition(FVector(0,0,15)), 0.001));
	TestTrue(TEXT("opposite view selects its near side"), AcPickCreatureReviewSurface(*Component,
		World.TransformPosition(FVector(0,0,-20)), -Direction, Point));
	TestEqual(TEXT("back view selects other triangle"), Point.Triangle, 0);
	TestFalse(TEXT("empty space is not a hand-depth plane"), AcPickCreatureReviewSurface(*Component,
		World.TransformPosition(FVector(100,0,20)), Direction, Point));
	TestFalse(TEXT("zero direction refused"), AcPickCreatureReviewSurface(*Component, Origin, FVector::ZeroVector, Point));
	TestFalse(TEXT("behind ray refused"), AcPickCreatureReviewSurface(*Component, Origin, -Direction, Point));

	auto Session = MakeShared<FAcCreatureReviewSession>();
	Session->Pilot = Component;
	Session->SetPointing(true);
	TestTrue(TEXT("shared review path picks without a wielded item"), Session->PickMarker(Origin, Direction));
	TestFalse(TEXT("successful pick exits marking mode"), Session->IsPointing());
	TSharedPtr<FJsonObject> Status;
	TestTrue(TEXT("status parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Session->Status()), Status));
	if (Status)
	{
		TestEqual(TEXT("status exposes independent UV for mask feedback"), Status->GetArrayField(TEXT("marker_uv")).Num(), 2);
		TestEqual(TEXT("status exposes hit triangle"), Status->GetNumberField(TEXT("marker_triangle")), 1.0);
	}
	Component->SetSkeletalMesh(nullptr);
	TestFalse(TEXT("departed mesh does not leave a stale surface marker"), Session->GetMarker(Position));
	return true;
}
#endif
