#include "AcObjectMirrorEffectsInternal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcParticleTestWorld.h"
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSetupEmitterMountTest, "Mattekar.Particles.SetupEmitterFollowsPart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #10017: a setup's own emitter hung at its part's resting place, so an Empyrean's eye glow stayed behind the posed head.
bool FAcSetupEmitterMountTest::RunTest(const FString&)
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
	// The head at rest 100 cm up, then leaned 20 cm aside and turned a quarter to the left.
	const FQuat4f QuarterTurn(FVector3f::UpVector, UE_PI / 2.0f);
	TArray<uint8> Stream;
	for (int32 Key = 0; Key < 2; ++Key)
	{
		const FTransform3f Poses[] = {FTransform3f::Identity,
			FTransform3f(Key == 0 ? FQuat4f::Identity : QuarterTurn, FVector3f(Key == 0 ? 0.0f : 20.0f, 0.0f, 100.0f))};
		Stream.Append(reinterpret_cast<const uint8*>(Poses), sizeof(Poses));
	}
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(UAcRuntimeAnimSequence::CreateRuntime());
	if (!TestTrue(TEXT("pose builds"), Sequence->BuildRuntime(Skeleton,
		NewObject<UAcRuntimeAnimCodec>(), MoveTemp(Stream), 2, 2, FFrameRate(1, 1), 1, Error)))
	{
		return false;
	}

	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("particle world"), World))
	{
		return false;
	}
	ASkeletalMeshActor* Body = World->SpawnActor<ASkeletalMeshActor>();
	USkeletalMeshComponent* Rig = Body->GetSkeletalMeshComponent();
	Rig->SetMobility(EComponentMobility::Movable);
	Rig->SetSkeletalMesh(Mesh.Get());
	Rig->PlayAnimation(Sequence.Get(), false);
	Rig->SetPlayRate(0);

	// An eye 10 cm in front of the head (AC -Y is UE +Y), recorded from the part and from the root at rest.
	FAcEmitterSpec Eye = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Eye.PartIndex = 0;
	Eye.bHasPartOffset = true;
	Eye.AcPartOffset = FVector(0, -0.1, 0);
	Eye.AcOffset = FVector(0, -0.1, 1);
	Eye.bParentLocal = true;
	const auto Attach = [&Fixture](AActor& Owner, const FAcEmitterSpec& Spec)
	{
		const AcEffectsDomainPrivate::FAcSetupEmitterMount Mount =
			AcEffectsDomainPrivate::ResolveSetupEmitterMount(Owner, Spec);
		UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(&Owner);
		Emitter->SetupAttachment(Mount.Parent, Mount.Bone);
		Emitter->SetHookTurnsWithPart(true);
		Emitter->RegisterComponent();
		FAcParticleVisual Visual;
		Visual.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		Emitter->InitEmitter(Spec, Visual, Mount.PartRelative);
		return Emitter;
	};
	const auto Pose = [Rig](float Time)
	{
		Rig->SetPosition(Time, false);
		Rig->TickAnimation(0, false);
		Rig->RefreshBoneTransforms();
		Rig->UpdateChildTransforms();
	};
	const auto Drawn = [this](UAcParticleComponent& Emitter)
	{
		AcParticleComponentTestPrivate::AdvanceParticle(Emitter, 0.01f);
		FTransform At = FTransform::Identity;
		TestTrue(TEXT("the glow is drawn"), Emitter.GetParticleTransform(0, At));
		return At.GetLocation();
	};
	Pose(0);
	UAcParticleComponent* Glow = Attach(*Body, Eye);
	TestEqual(TEXT("on the eye at rest"), Drawn(*Glow), FVector(0, 10, 100), 0.01f);
	Pose(1);
	TestEqual(TEXT("a living glow stays on the eye as the head leans and turns"), Drawn(*Glow), FVector(10, 0, 100), 0.01f);
	// The preview stages picture a turned figure before its emitters tick.
	Pose(0);
	Glow->RedrawInPlace();
	FTransform Redrawn = FTransform::Identity;
	TestTrue(TEXT("still drawn"), Glow->GetParticleTransform(0, Redrawn));
	TestEqual(TEXT("a redraw brings the glow back with the head"), Redrawn.GetLocation(), FVector(0, 10, 100), 0.01f);
	Pose(1);
	Glow->SetHookTurnsWithPart(false);
	TestEqual(TEXT("retail's keeps the heading it was born with"), Drawn(*Glow), FVector(20, 10, 100), 0.01f);

	// A flame's rise keeps the world's axes: only the hook turns.
	Pose(0);
	FAcEmitterSpec Flame = Eye;
	Flame.ParticleType = static_cast<int32>(EAcParticleType::LocalVelocity);
	Flame.A = FVector(1, 0, 0);
	UAcParticleComponent* Rising = Attach(*Body, Flame);
	Pose(1);
	TestEqual(TEXT("the hook turns, the velocity does not"), Drawn(*Rising), FVector(11, 0, 100), 0.01f);
	Glow = Attach(*Body, Eye);
	TestEqual(TEXT("born on the eye of the turned head"), Drawn(*Glow), FVector(10, 0, 100), 0.01f);
	Body->SetActorTransform(FTransform(FQuat::Identity, FVector(500, 0, 0), FVector(2)));
	TestEqual(TEXT("a larger body moves the head, not the retail offset from it"), Drawn(*Glow),
		FVector(530, 0, 200), 0.01f);

	// A part the rig has no bone for keeps the resting place.
	FAcEmitterSpec Missing = Eye;
	Missing.PartIndex = 5;
	const AcEffectsDomainPrivate::FAcSetupEmitterMount Fallback =
		AcEffectsDomainPrivate::ResolveSetupEmitterMount(*Body, Missing);
	TestTrue(TEXT("no bone hangs from the root"), Fallback.Parent == Body->GetRootComponent() && Fallback.Bone.IsNone());
	TestTrue(TEXT("no bone takes the resting frame"),
		Fallback.PartRelative.GetLocation().Equals(FVector(0, 0, 100), 0.01));
	return true;
}
#endif
