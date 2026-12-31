#include "AcCorpseBoneMeasure.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeSkeletalMesh.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

// A rig of Count loose bones at the origin.
static FAcRuntimeSkeletalMeshData MakeCorpseRig(int32 Count)
{
	FAcRuntimeSkeletalMeshData Data;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FAcRuntimeSkeletalBone Bone;
		Bone.Name = FName(*FString::Printf(TEXT("Limb%d"), Index));
		Bone.ParentIndex = Index == 0 ? INDEX_NONE : 0;
		Data.Bones.Add(Bone);
		const uint32 First = Data.Vertices.Num();
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			FAcRuntimeSkinnedVertex Vertex;
			Vertex.Position = FVector3f(Corner == 1 ? 10.0f : 0.0f, Corner == 2 ? 10.0f : 0.0f, 0.0f);
			Vertex.BoneIndex = Index;
			Data.Vertices.Add(Vertex);
			Data.Indices.Add(First + Corner);
		}
	}
	return Data;
}

// #10483: a corpse lying still is measured once, and whatever moves its bones is measured in the same call, as if
// nothing had been kept.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCorpseBoneMeasureTest,
	"Mattekar.WorldArt.CorpseBoneMeasure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCorpseBoneMeasureTest::RunTest(const FString& Parameters)
{
	USkeleton* Skeleton = nullptr;
	USkeleton* LargerSkeleton = nullptr;
	FString Error;
	TStrongObjectPtr<USkeletalMesh> Mesh(FAcRuntimeSkeletalMesh::Build(MakeCorpseRig(2), Skeleton, Error));
	TStrongObjectPtr<USkeletalMesh> LargerMesh(
		FAcRuntimeSkeletalMesh::Build(MakeCorpseRig(3), LargerSkeleton, Error));
	if (!TestTrue(*Error, Mesh.IsValid() && LargerMesh.IsValid()))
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
	AActor* Corpse = World->SpawnActor<AActor>();
	UPoseableMeshComponent* Body = NewObject<UPoseableMeshComponent>(Corpse);
	Body->SetSkinnedAssetAndUpdate(Mesh.Get());
	Body->RegisterComponent();
	UPoseableMeshComponent* Clothes = NewObject<UPoseableMeshComponent>(Corpse);
	Clothes->SetSkinnedAssetAndUpdate(Mesh.Get());
	Clothes->RegisterComponent();
	Clothes->SetLeaderPoseComponent(Body);

	FAcCorpseBoneMeasure Kept;
	FTransform Ground = FTransform::Identity;
	// Measures both rigs with the keeper and with one that has kept nothing: the boxes must agree, and the bones are
	// read again exactly when bChanged says something moved.
	const auto Check = [&](const TCHAR* What, bool bChanged)
	{
		const int32 ReadsBefore = Kept.GetReadCount();
		for (const USkinnedMeshComponent* Rig : {Body, Clothes})
		{
			FAcCorpseBoneMeasure Fresh;
			const FAcCorpseBoneBoxV1 Expected = Fresh.Measure(*Rig, Ground);
			const FAcCorpseBoneBoxV1 Actual = Kept.Measure(*Rig, Ground);
			TestFalse(FString::Printf(TEXT("%s: the corpse has a box"), What), Expected.IsEmpty());
			TestTrue(FString::Printf(TEXT("%s: the box is the one read now"), What),
				Actual.GetMin() == Expected.GetMin() && Actual.GetMax() == Expected.GetMax());
		}
		TestEqual(FString::Printf(TEXT("%s: bones read"), What), Kept.GetReadCount() - ReadsBefore, bChanged ? 2 : 0);
	};
	const auto Pose = [&](double X)
	{
		Body->SetBoneTransformByName(TEXT("Limb1"), FTransform(FVector(X, 0.0, 0.0)), EBoneSpaces::ComponentSpace);
		Body->RefreshBoneTransforms();
	};

	Pose(60.0);
	Check(TEXT("First seen"), true);
	Check(TEXT("Lying still"), false);
	const double Before = Kept.Measure(*Body, Ground).GetMax().X;
	Pose(90.0);
	Check(TEXT("Still falling"), true);
	TestTrue(TEXT("The box follows the limb"), Kept.Measure(*Body, Ground).GetMax().X > Before + 20.0);
	Pose(95.0); // the same frame again
	Check(TEXT("Posed twice in one frame"), true);
	Ground = FTransform(FRotator(0.0, 40.0, 0.0));
	Check(TEXT("The corpse turned"), true);
	Body->SetWorldLocation(FVector(15.0, 0.0, 0.0));
	Clothes->SetWorldLocation(FVector(15.0, 0.0, 0.0));
	Check(TEXT("The rigs moved on the corpse"), true);
	Body->SetSkinnedAssetAndUpdate(LargerMesh.Get());
	Check(TEXT("The body changed"), true);
	Check(TEXT("Lying still again"), false);
	return true;
}
#endif
