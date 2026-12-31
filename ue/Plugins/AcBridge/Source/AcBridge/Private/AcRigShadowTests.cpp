#include "AcRigShadowDomain.h"

#include "AcRuntimeRigidAnimation.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRigShadowTest, "AcBridge.RigShadow.RedrawsWhatChanged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A rig of two parts and one triangle.
static USkeletalMesh* BuildShadowRig(FString& OutError)
{
	FAcRuntimeSkeletalMeshData Data{};
	for (const TCHAR* Name : {TEXT("Root"), TEXT("Part00"), TEXT("Part01")})
	{
		FAcRuntimeSkeletalBone Bone{};
		Bone.Name = Name;
		Bone.ParentIndex = Data.Bones.IsEmpty() ? INDEX_NONE : 0;
		Data.Bones.Add(Bone);
	}
	for (const FVector3f& Position : {FVector3f(0, 0, 0), FVector3f(10, 0, 0), FVector3f(0, 10, 0)})
	{
		FAcRuntimeSkinnedVertex Vertex{};
		Vertex.Position = Position;
		Data.Vertices.Add(Vertex);
	}
	Data.Indices = {0, 1, 2};
	USkeleton* Skeleton = nullptr;
	return FAcRuntimeSkeletalMesh::Build(Data, Skeleton, OutError);
}

// #9677: a rig that holds still keeps its shadow pages, and anything its shadow shows redraws them in the same frame.
bool FAcRigShadowTest::RunTest(const FString& Parameters)
{
	FString Error;
	USkeletalMesh* Mesh = BuildShadowRig(Error);
	if (!TestNotNull(*FString::Printf(TEXT("Rig builds %s"), *Error), Mesh))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Rig = NewObject<USkeletalMeshComponent>(Actor);
	Actor->SetRootComponent(Rig);
	UAcRigShadowDomain* Domain = NewObject<UAcRigShadowDomain>(GetTransientPackage());
	Domain->Keep(*Rig);
	TestTrue(TEXT("The engine no longer redraws it every frame"),
		Rig->ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Rigid);
	Rig->SetSkeletalMeshAsset(Mesh);
	Rig->RegisterComponent();

	// The engine counts one pose a frame.
	TGuardValue<uint64> Frame(GFrameCounter, GFrameCounter);
	UAcRigShadowDomain::FKept& Kept = Domain->Rigs[0];
	const auto Settles = [&Kept, Rig]()
	{
		int32 Frames = 0;
		while (Frames < 100 && UAcRigShadowDomain::NoteChange(Kept, *Rig))
		{
			++GFrameCounter;
			++Frames;
		}
		return Frames;
	};
	TestTrue(TEXT("First seen, it draws its shadow"), UAcRigShadowDomain::NoteChange(Kept, *Rig));
	const int32 Redraws = Settles();
	TestTrue(TEXT("Then it rests"), Redraws < 10);
	TestFalse(TEXT("Still, it keeps its pages"), UAcRigShadowDomain::NoteChange(Kept, *Rig));

	for (int32 Step = 0; Step < 5; ++Step)
	{
		++GFrameCounter;
		Rig->RefreshBoneTransforms();
		TestTrue(TEXT("Every new pose redraws in its own frame"), UAcRigShadowDomain::NoteChange(Kept, *Rig));
	}
	TestTrue(TEXT("The last pose is drawn a little longer"), Settles() > 0);

	UMaterialInstanceDynamic* Solid = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), Rig);
	Rig->SetMaterial(0, Solid);
	TestTrue(TEXT("A new material redraws"), UAcRigShadowDomain::NoteChange(Kept, *Rig));
	Settles();
	UMaterialInterface* Dissolving = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurfaceDissolve.M_RuntimeContentSurfaceDissolve"));
	if (TestNotNull(TEXT("The dissolve master loads"), Dissolving))
	{
		UMaterialInstanceDynamic* Fading = UMaterialInstanceDynamic::Create(Dissolving, Rig);
		Rig->SetMaterial(0, Fading);
		// Its dither moves every frame, even while the dissolve is held.
		TestEqual(TEXT("A dissolving rig redraws every frame"), Settles(), 100);
		Rig->SetMaterial(0, Solid);
		TestTrue(TEXT("Whole again, it redraws"), UAcRigShadowDomain::NoteChange(Kept, *Rig));
		TestTrue(TEXT("Then it rests again"), Settles() < 10);
	}
	World->DestroyWorld(false);
	return true;
}

#endif
