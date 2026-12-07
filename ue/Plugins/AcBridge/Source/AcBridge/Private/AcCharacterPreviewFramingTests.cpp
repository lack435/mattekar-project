#include "AcCharacterPreviewStage.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterPreviewFaceBoundsTest,
	"Mattekar.UI.PreWorld.FaceFramingIgnoresBoundsGrowth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterPreviewFaceBoundsTest::RunTest(const FString&)
{
	FAcRuntimeSkeletalMeshData Data;
	FAcRuntimeSkeletalBone Bone;
	Bone.Name = TEXT("Root");
	Bone.ParentIndex = INDEX_NONE;
	Data.Bones.Add(Bone);
	for (const FVector3f& Position : {FVector3f(0, -30, 240), FVector3f(0, 30, 240),
		FVector3f(0, 30, 300), FVector3f(0, -30, 300)})
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = Position;
		Vertex.BoneIndex = 0;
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
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	const FVector Origin(0.0, -2000.0, -100000.0);
	ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>(Origin, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("preview figure"), Actor))
	{
		return false;
	}
	Actor->GetSkeletalMeshComponent()->SetSkeletalMesh(Mesh.Get());
	const FVector Face = AcCharacterPreview::FocusPoint(Actor, Origin, EAcCharacterPreviewFraming::Face, 13);
	TestEqual(TEXT("Acid face is framed at retail's height above its setup"), Face, Origin + FVector(0, 0, 275));
	const FVector Body = AcCharacterPreview::FocusPoint(Actor, Origin, EAcCharacterPreviewFraming::Body, 13);
	// Culling must cover a later animation's raised parts; the idle face stays at its own height.
	const FBox RaisedPose(FVector(-100, -100, 0), FVector(100, 100, 600));
	FAcRuntimeSkeletalMesh::IncludeBounds(*Mesh, RaisedPose);
	TestTrue(TEXT("culling bounds still grow for the animation"), Mesh->GetBounds().GetBox().IsInsideOrOn(RaisedPose.Max));
	TestEqual(TEXT("growth cannot lift the face camera away from the idle figure"),
		AcCharacterPreview::FocusPoint(Actor, Origin, EAcCharacterPreviewFraming::Face, 13), Face);
	TestFalse(TEXT("body framing retains its bounds-based behavior"),
		AcCharacterPreview::FocusPoint(Actor, Origin, EAcCharacterPreviewFraming::Body, 13).Equals(Body));
	TestEqual(TEXT("ordinary Olthoi face"),
		AcCharacterPreview::FocusPoint(Actor, Origin, EAcCharacterPreviewFraming::Face, 12), Origin + FVector(0, 0, 185));
	TestEqual(TEXT("human face"),
		AcCharacterPreview::FocusPoint(Actor, Origin, EAcCharacterPreviewFraming::Face, 1), Origin + FVector(0, 0, 165));
	TestEqual(TEXT("Gear Knight face"),
		AcCharacterPreview::FocusPoint(Actor, Origin, EAcCharacterPreviewFraming::Face, 6), Origin + FVector(0, 0, 165));
	TestEqual(TEXT("face has the same anchor before its actor arrives"),
		AcCharacterPreview::FocusPoint(nullptr, Origin, EAcCharacterPreviewFraming::Face, 13), Face);
	return true;
}
#endif
