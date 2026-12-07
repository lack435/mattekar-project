#include "AcCharacterPresentationDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterAttachmentTest,
	"AcBridge.CharacterPresentation.Attachments",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterAttachmentTest::RunTest(const FString&)
{
	FAcRuntimeSkeletalMeshData Data;
	Data.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
	Data.Bones.Add({TEXT("Part00"), 0, FTransform::Identity});
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = FVector3f(Index == 1 ? 10 : 0, Index == 2 ? 10 : 0, 0);
		Vertex.BoneIndex = 1;
		Data.Vertices.Add(Vertex);
	}
	Data.Indices = {0, 1, 2};
	USkeleton* Skeleton = nullptr;
	FString Error;
	TStrongObjectPtr<USkeletalMesh> Mesh(FAcRuntimeSkeletalMesh::Build(Data, Skeleton, Error));
	if (!TestNotNull(*Error, Mesh.Get()))
	{
		return false;
	}
	const FQuat QuarterTurn(FVector::UpVector, UE_PI / 2.0);
	const FQuat GripRotation(FVector::ForwardVector, UE_PI / 2.0);
	TArray<uint8> Stream;
	for (int32 Key = 0; Key < 2; ++Key)
	{
		const FTransform3f Poses[] = {FTransform3f::Identity,
			FTransform3f(Key == 0 ? FQuat4f::Identity : FQuat4f(QuarterTurn),
				FVector3f(Key == 0 ? 10 : 20, Key == 0 ? 0 : 10, 100))};
		Stream.Append(reinterpret_cast<const uint8*>(Poses), sizeof(Poses));
	}
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(UAcRuntimeAnimSequence::CreateRuntime());
	if (!TestTrue(TEXT("attachment animation builds"), Sequence->BuildRuntime(Skeleton,
		NewObject<UAcRuntimeAnimCodec>(), MoveTemp(Stream), 2, 2, FFrameRate(1, 1), 1, Error)))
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
	ASkeletalMeshActor* Parent = World->SpawnActor<ASkeletalMeshActor>();
	AStaticMeshActor* Child = World->SpawnActor<AStaticMeshActor>();
	USkeletalMeshComponent* Component = Parent->GetSkeletalMeshComponent();
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetSkeletalMesh(Mesh.Get());
	Component->PlayAnimation(Sequence.Get(), false);
	Component->SetPlayRate(0);
	Parent->SetActorTransform(FTransform(QuarterTurn, FVector(1000, 2000, 3000), FVector(2)));
	Child->GetRootComponent()->SetMobility(EComponentMobility::Movable);
	const FVector ChildScale(0.7, 0.8, 0.9);
	const FTransform ClientTransform(FQuat::Identity, FVector(-100, -200, 50), ChildScale);
	Child->SetActorTransform(ClientTransform);
	TStrongObjectPtr<UAcObjectMirror> Mirror(NewObject<UAcObjectMirror>());
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	Domain->Mirror = Mirror.Get();
	Mirror->Actors.Add(1, Parent);
	Mirror->Actors.Add(2, Child);
	Domain->PresentationStates.FindOrAdd(1).bRuntimeSkeletalRig = true;
	FAcCoherentPresentationFrameV1 Presentation;
	Presentation.Attachments.Add({2, 1, 0, 0,
		FTransform(GripRotation, FVector(10, 0, 0))});
	const auto Pose = [&](float Time)
	{
		Component->SetPosition(Time, false);
		Component->TickAnimation(0, false);
		Component->RefreshBoneTransforms();
		Domain->SeatAttachments(Presentation);
	};
	Pose(0);
	TestTrue(TEXT("scaled parent hand carries unscaled attachment offset"),
		Child->GetActorLocation().Equals(FVector(1000, 2030, 3200), 0.001));
	TestTrue(TEXT("attachment rotation is composed in parent part axes"),
		Child->GetActorQuat().Equals(QuarterTurn * GripRotation, 0.001));
	TestTrue(TEXT("item keeps its own scale"), Child->GetActorScale3D().Equals(ChildScale));
	Pose(0.5f);
	const double Diagonal = 10 / FMath::Sqrt(2.0);
	TestTrue(TEXT("item follows this frame's fractional hand pose"),
		Child->GetActorLocation().Equals(FVector(990 - Diagonal, 2030 + Diagonal, 3200), 0.001));
	Parent->SetActorTransform(FTransform(QuarterTurn * QuarterTurn,
		FVector(1100, 2000, 3000), FVector(2)));
	Pose(1);
	TestTrue(TEXT("moving and turning owner does not leave item at prior hand"),
		Child->GetActorLocation().Equals(FVector(1060, 1970, 3200), 0.001));

	const FTransform PilotTransform(FQuat::Identity, FVector(7, 8, 9), ChildScale);
	Mirror->SetPresentationTransformOverride(2, PilotTransform);
	Child->SetActorTransform(PilotTransform);
	Pose(0);
	TestTrue(TEXT("authored pilot retains attachment ownership"),
		Child->GetActorTransform().Equals(PilotTransform));
	Mirror->ClearPresentationTransformOverride(2);
	Pose(0);
	TestFalse(TEXT("released pilot returns to displayed retail part"),
		Child->GetActorTransform().Equals(PilotTransform));

	Presentation.Attachments[0].ParentPart = MAX_uint32;
	Domain->SeatAttachments(Presentation);
	TestTrue(TEXT("retail invalid-part fallback uses parent object frame without parent scale"),
		Child->GetActorLocation().Equals(FVector(1090, 2000, 3000), 0.001));
	Presentation.Attachments[0].ParentPart = 0;
	Child->SetActorTransform(ClientTransform);
	Mirror->Actors.Remove(1);
	Domain->SeatAttachments(Presentation);
	TestTrue(TEXT("missing parent leaves client placement alone"), Child->GetActorTransform().Equals(ClientTransform));
	Mirror->Actors.Add(1, Parent);
	Mirror->Actors.Remove(2);
	Domain->SeatAttachments(Presentation);
	TestTrue(TEXT("missing child does not update a retired actor"), Child->GetActorTransform().Equals(ClientTransform));
	Mirror->Actors.Add(2, Child);
	Component->SetSkeletalMesh(nullptr);
	Domain->SeatAttachments(Presentation);
	TestTrue(TEXT("pending rig keeps client placement"), Child->GetActorTransform().Equals(ClientTransform));
	Component->SetSkeletalMesh(Mesh.Get());
	Presentation.Attachments.Reset();
	Domain->SeatAttachments(Presentation);
	TestTrue(TEXT("detach immediately resumes client placement"), Child->GetActorTransform().Equals(ClientTransform));
	TestFalse(TEXT("normal seating never retains a presentation override"), Mirror->HasPresentationTransformOverride(2));
	return true;
}
#endif
