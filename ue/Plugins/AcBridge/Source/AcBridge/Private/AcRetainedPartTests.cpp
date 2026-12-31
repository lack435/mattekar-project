#include "AcRetainedPartSampler.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRetainedPartAnimInstance.h"
#include "AcRetainedPartPresentation.h"
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcPartFollowerComponent.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "MattekarRenditionSubsystem.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "SkeletalRenderPublic.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetainedPartHistoryTest,
	"Mattekar.RuntimeContent.RetainedParts.History",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetainedPartHistoryTest::RunTest(const FString&)
{
	FAcRetainedPartSampler History;
	FAcAnimationCursorSampler::FObservation Node;
	Node.SourceEpoch = {1, 1, 0};
	Node.ObjectEpoch = 1;
	Node.AnimationId = 0x03000001;
	Node.Generation = 1;
	Node.Flags = AC_PLAYBACK_VALID;
	Node.HighFrame = 10;
	Node.SignedFps = 30;
	AcObject Object{};
	Object.object_id = 1;
	Object.setup_id = 0x02000001;
	TUniquePtr<AcAnimationPartFrame> Frame = MakeUnique<AcAnimationPartFrame>();
	FMemory::Memzero(Frame.Get(), sizeof(*Frame));
	Frame->object_count = 1;
	Frame->pose_count = 1;
	AcAnimationPartRange& Range = Frame->ranges[0];
	Range = {1, Object.setup_id, Node.AnimationId, 1, 2, 1, 0, AC_ANIMATION_PART_COMPLETE};
	Frame->poses[0] = {0x01010001, {1, 0, 0, 0}, {1, 2, 3}};
	auto Observe = [&](double Time)
	{
		Node.ObservedTime = Time;
		Frame->frame_index = ++Node.SourceFrameIndex;
		return History.Observe(Node, Object, Frame.Get(), 0);
	};
	TestTrue(TEXT("initial suffix"), Observe(1.0));
	Frame->poses[0].origin.x = 3;
	TestTrue(TEXT("second suffix"), Observe(1.05));
	TestTrue(TEXT("interpolates on display time"),
		FMath::IsNearlyEqual(History.Sample(1.025, 1.05).Poses[0].origin.x, 2.f));
	TestEqual(TEXT("owned first capture survives buffer reuse"), History.Sample(1.0, 1.05).Poses[0].origin.x, 1.f);
	TestFalse(TEXT("duplicate frame rejected"), History.Observe(Node, Object, Frame.Get(), 0));
	Range.flags = AC_ANIMATION_PART_FAULT;
	Observe(1.1);
	TestFalse(TEXT("fault becomes unavailable at its display boundary"), History.Sample(1.1, 1.1).bComplete);
	TestEqual(TEXT("does not interpolate into fault"), History.Sample(1.075, 1.1).Poses[0].origin.x, 3.f);
	Range.flags = AC_ANIMATION_PART_COMPLETE;
	Range.first_part = Range.live_parts;
	Frame->pose_count = 0;
	Observe(1.15);
	TestTrue(TEXT("explicit empty complete clears suffix"), History.Sample(1.15, 1.15).bComplete &&
		History.Sample(1.15, 1.15).Poses.IsEmpty());
	Range.first_part = 1;
	Frame->pose_count = 1;
	Frame->poses[0].origin.x = 4;
	Observe(1.2);
	Observe(1.25);
	Observe(1.3);
	Observe(1.35);
	Frame->poses[0].origin.x = 6;
	Observe(1.4);
	TestEqual(TEXT("long fresh hold does not creep"), History.Sample(1.3, 1.4).Poses[0].origin.x, 4.f);
	TestTrue(TEXT("restart interpolates from last report"),
		FMath::IsNearlyEqual(History.Sample(1.375, 1.4).Poses[0].origin.x, 5.f));
	TestEqual(TEXT("never extrapolates part velocity"), History.Sample(10.0, 10.0).Poses[0].origin.x, 6.f);
	Frame->poses[0].cell_id = 0x02020001;
	Frame->poses[0].origin.x = 9;
	Observe(1.45);
	TestEqual(TEXT("cell boundary fences interpolation"), History.Sample(1.425, 1.45).Poses[0].origin.x, 6.f);
	++Node.Generation;
	Range.playback_seq = Node.Generation;
	Frame->poses[0].origin.x = 12;
	Observe(1.5);
	TestEqual(TEXT("node boundary follows delayed clock"), History.Sample(1.475, 1.5).Poses[0].origin.x, 9.f);
	++Node.ObjectEpoch;
	Observe(1.55);
	TestEqual(TEXT("new object cannot sample prior lifetime"), History.Sample(1.0, 1.55).Node.ObjectEpoch, uint64(2));
	Range.pose_offset = AC_ANIMATION_MAX_POSES;
	Observe(1.6);
	TestFalse(TEXT("bad range never reads outside pose prefix"), History.Sample(1.6, 1.6).bComplete);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetainedPartComponentTest,
	"Mattekar.RuntimeContent.RetainedParts.Components",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetainedPartComponentTest::RunTest(const FString&)
{
	FAcRuntimeSkeletalMeshData Data;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcRuntimeSkeletalBone Bone;
		Bone.Name = FName(*FString::Printf(TEXT("Bone%d"), Index));
		Bone.ParentIndex = Index == 0 ? INDEX_NONE : 0;
		Data.Bones.Add(Bone);
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = FVector3f(Index == 1 ? 10 : 0, Index == 2 ? 10 : 0, 0);
		Vertex.BoneIndex = Index == 0 ? 1 : 2;
		Data.Vertices.Add(Vertex);
	}
	Data.Indices = {0, 1, 2};
	USkeleton* Skeleton = nullptr;
	FString Error;
	TStrongObjectPtr<USkeletalMesh> Mesh(FAcRuntimeSkeletalMesh::Build(Data, Skeleton, Error));
	if (!TestNotNull(*Error, Mesh.Get())) { return false; }
	TArray<uint8> Stream;
	for (int32 Key = 0; Key < 2; ++Key)
	{
		const FTransform3f Poses[] = {FTransform3f::Identity,
			FTransform3f(FQuat4f::Identity, FVector3f(Key * 20, 0, 0)),
			FTransform3f(FQuat4f::Identity, FVector3f(0, 20, 0), FVector3f(2))};
		Stream.Append(reinterpret_cast<const uint8*>(Poses), sizeof(Poses));
	}
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(UAcRuntimeAnimSequence::CreateRuntime());
	if (!TestTrue(TEXT("shared clip builds"), Sequence->BuildRuntime(Skeleton, NewObject<UAcRuntimeAnimCodec>(),
		MoveTemp(Stream), 3, 2, FFrameRate(1, 1), 1, Error))) { return false; }
	Sequence->SetRawPartCount(1);
	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(NewObject<UAcRuntimeSkeletalCacheDomain>());
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	Domain->RuntimeSkeletalCache = Cache.Get();
	FAcRuntimeSkeletalSetupAssets Assets;
	Assets.Mesh = Mesh.Get();
	Assets.Skeleton = Skeleton;
	Assets.RefCount = 1;
	Cache->SetupAssets.Add(0x02000001, MoveTemp(Assets));
	FAcRuntimeSkeletalResident Resident;
	Resident.Sequence = Sequence.Get();
	Resident.SetupId = 0x02000001;
	Cache->Resident.Add(Cache->MakeKey(0x02000001, 0x03000001), MoveTemp(Resident));
	FAcRuntimeSkeletalResident IdleResident;
	IdleResident.Sequence = Sequence.Get();
	IdleResident.SetupId = 0x02000001;
	Cache->Resident.Add(Cache->MakeKey(0x02000001, Domain->RuntimeSkeletalMotionKey), MoveTemp(IdleResident));
	Cache->SetupAssets[0x02000001].RefCount = 2;
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { Domain->DetachAllRuntimeSkeletalBindings(); GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	USkeletalMeshComponent* Components[2];
	FAcActorMirrorState States[2];
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Components[Index] = World->SpawnActor<ASkeletalMeshActor>()->GetSkeletalMeshComponent();
		auto& Component = *Components[Index];
		TestTrue(TEXT("production runtime binding installs instance"),
			Domain->BindRuntimeSkeletalAnimation(Component, 0x02000001, 0x03000001, false));
		TestEqual(TEXT("mirrored spawn cannot run before its first source sample"), Component.GetPlayRate(), 0.0f);
		Component.SetPosition(0.5, false);
		Component.SetPlayRate(0);
		auto& Sample = States[Index].DisplayRetainedParts;
		Sample.Node.SourceEpoch = {1, 1, 0};
		Sample.Node.ObjectEpoch = 1;
		Sample.Node.AnimationId = 0x03000001;
		Sample.Node.Flags = AC_PLAYBACK_VALID;
		Sample.SetupId = 0x02000001;
		Sample.bComplete = true;
		Sample.FirstPart = 1;
		Sample.LiveParts = 2;
		Sample.Poses.Add({0x00000001, {1, 0, 0, 0}, {float(Index + 1), 2, 3}});
		States[Index].DisplayAnimationCursor.Mode = FAcAnimationCursorSampler::EMode::Observed;
		States[Index].DisplayAnimationCursor.Node = Sample.Node;
		States[Index].SetAppliedRuntimeRig(0x02000001, 0x03000001, true);
		TestTrue(TEXT("install per-instance suffix"), AcApplyRetainedPartPresentation(Component, States[Index]));
		TestFalse(TEXT("identical retained pose and owner need no preparation"),
			AcApplyRetainedPartPresentation(Component, States[Index]));
		Component.TickAnimation(0, false);
		Component.RefreshBoneTransforms();
		TestTrue(TEXT("authored prefix still evaluates"),
			Component.GetBoneTransform(1).GetTranslation().Equals(FVector(10, 0, 0), 0.001));
		TestTrue(TEXT("retained suffix overrides clip"),
			Component.GetBoneTransform(2).GetTranslation().Equals(FVector((Index + 1) * 100, -200, 300), 0.001));
		TestTrue(TEXT("retained pose preserves authored bone scale"),
			Component.GetBoneTransform(2).GetScale3D().Equals(FVector(2), 0.001));
	}
	Components[0]->SetWorldTransform(FTransform(FRotator(0, 60, 0), FVector(1000, 500, 100), FVector(3)));
	TestTrue(TEXT("owner movement updates compensation"), AcApplyRetainedPartPresentation(*Components[0], States[0]));
	Components[0]->TickAnimation(0, false);
	Components[0]->RefreshBoneTransforms();
	TestTrue(TEXT("retained world position survives owner rotation translation scale"),
		Components[0]->GetBoneTransform(2).GetTranslation().Equals(FVector(100, -200, 300), 0.001));
	States[0].RestingSupportLiftCm = -8.0;
	Components[0]->SetWorldLocation(FVector(1000, 500, 92));
	AcApplyRetainedPartPresentation(*Components[0], States[0]);
	Components[0]->TickAnimation(0, false);
	Components[0]->RefreshBoneTransforms();
	TestTrue(TEXT("a retained world-space part follows the tabletop lift"),
		Components[0]->GetBoneTransform(2).GetTranslation().Equals(FVector(100, -200, 292), 0.001));
	States[0].RestingSupportLiftCm = 0.0;
	TestTrue(TEXT("other component remains isolated"),
		Components[1]->GetBoneTransform(2).GetTranslation().Equals(FVector(200, -200, 300), 0.001));
	States[0].DisplayRetainedParts.bComplete = false;
	Components[0]->SetWorldLocation(FVector(2000, 500, 100));
	AcApplyRetainedPartPresentation(*Components[0], States[0]);
	Components[0]->TickAnimation(0, false);
	Components[0]->RefreshBoneTransforms();
	TestTrue(TEXT("fault preserves prior cell pose while owner moves"),
		Components[0]->GetBoneTransform(2).GetTranslation().Equals(FVector(100, -200, 300), 0.001));
	States[0].DisplayRetainedParts.bComplete = true;
	States[0].DisplayRetainedParts.FirstPart = 2;
	States[0].DisplayRetainedParts.Poses.Reset();
	TestTrue(TEXT("full clip explicitly clears overlay"), AcApplyRetainedPartPresentation(*Components[0], States[0]));
	Components[0]->TickAnimation(0, false);
	Components[0]->RefreshBoneTransforms();
	TestTrue(TEXT("cleared part returns to clip pose"), Components[0]->GetComponentTransform().InverseTransformPosition(
		Components[0]->GetBoneTransform(2).GetTranslation()).Equals(FVector(0, 20, 0), 0.001));
	FAcActorMirrorState& State = States[1];
	State.SetAppliedRuntimeRig(0x02000001, 0x03000001, true);
	State.AppliedRuntimePlanEpoch = Domain->RuntimePlanEpoch;
	State.DisplayRetainedParts.bComplete = false;
	auto ApplyRaw = [&](float Frame)
	{
		return Domain->ApplyAuthoritativeRuntimeRig(0x02000001, 0x003D0003, 0x03000001, Frame,
			30, 1, AC_PLAYBACK_VALID, *CastChecked<ASkeletalMeshActor>(Components[1]->GetOwner()), State);
	};
	TestFalse(TEXT("partial raw cannot first bind without a complete suffix"), ApplyRaw(15));
	State.DisplayRetainedParts.bComplete = true;
	TestTrue(TEXT("partial raw binds with matching suffix"), ApplyRaw(15));
	uint32 ReportedAnimation = 0, ReportedGeneration = 0;
	Domain->PresentationStates.Add(1, State);
	TestTrue(TEXT("diagnostics report a posed raw clip"),
		Domain->GetAppliedPlayback(1, ReportedAnimation, ReportedGeneration));
	TestEqual(TEXT("diagnostic raw DID"), ReportedAnimation, uint32(0x03000001));
	TestEqual(TEXT("diagnostic observed generation"), ReportedGeneration, uint32(1));
	TestTrue(TEXT("production raw apply positions authored prefix"),
		FMath::IsNearlyEqual(Components[1]->GetPosition(), 0.5f));
	++State.DisplayRetainedParts.Node.Generation;
	TestFalse(TEXT("mismatched suffix defers to the shared hold path"), ApplyRaw(20));
	ASkeletalMeshActor& Actor = *CastChecked<ASkeletalMeshActor>(Components[1]->GetOwner());
	TestTrue(TEXT("shared fallback holds an existing raw pose"), Domain->HoldRuntimeRig(0x02000001, Actor, State));
	TestTrue(TEXT("mismatched suffix cannot advance into bind-pose tracks"),
		FMath::IsNearlyEqual(Components[1]->GetPosition(), 0.5f));
	--State.DisplayRetainedParts.Node.Generation;
	Components[1]->PlayAnimation(Sequence.Get(), false);
	TestNull(TEXT("stock playback replaces the custom instance"),
		Cast<UAcRetainedPartAnimInstance>(Components[1]->GetAnimInstance()));
	TestTrue(TEXT("same raw asset rebind repairs the instance class"), ApplyRaw(15));
	TestNotNull(TEXT("retained-part instance restored"),
		Cast<UAcRetainedPartAnimInstance>(Components[1]->GetAnimInstance()));
	TestTrue(TEXT("repaired instance receives retained suffix again"),
		Components[1]->GetBoneTransform(2).GetTranslation().Equals(FVector(200, -200, 300), 0.001));
	State.DisplayRetainedParts.bComplete = false;
	State.DisplayAnimationCursor = {};
	TestFalse(TEXT("invalid raw node cannot select a new clip"), Domain->ApplyAuthoritativeRuntimeRig(
		0x02000001, 0x003D0005, 0, 0, 0, 0, 0, Actor, State));
	TestTrue(TEXT("missing source holds the previous pair"), Domain->HoldRuntimeRig(0x02000001, Actor, State));
	Domain->PresentationStates.Add(1, State);
	TestTrue(TEXT("held raw pose remains reportable"),
		Domain->GetAppliedPlayback(1, ReportedAnimation, ReportedGeneration));
	TestEqual(TEXT("held pose retains its applied generation"), ReportedGeneration, uint32(1));
	Components[1]->TickAnimation(0.2f, false);
	TestEqual(TEXT("missing source does not start a locomotion clock"), Components[1]->GetPosition(), 0.5f);
	Components[1]->PlayAnimation(Sequence.Get(), true);
	Components[1]->SetPosition(0.5f, false);
	TestTrue(TEXT("hold repairs a stock instance without resetting phase"), Domain->HoldRuntimeRig(0x02000001, Actor, State));
	TestNotNull(TEXT("hold restores retained-part instance"), Cast<UAcRetainedPartAnimInstance>(Components[1]->GetAnimInstance()));
	TestEqual(TEXT("repair preserves held time"), Components[1]->GetPosition(), 0.5f);
	TestFalse(TEXT("resume still requires a complete suffix"), ApplyRaw(21));
	State.DisplayRetainedParts.bComplete = true;
	State.DisplayAnimationCursor.Mode = FAcAnimationCursorSampler::EMode::Observed;
	State.DisplayAnimationCursor.Node = State.DisplayRetainedParts.Node;
	TestTrue(TEXT("matching source resumes after a missing interval"), ApplyRaw(21));
	TestTrue(TEXT("resume uses source time"), FMath::IsNearlyEqual(Components[1]->GetPosition(), 0.7f));

	// #9337: a motion that finishes undrawn still ends, in the renderer, in the pose it rests in.
	auto SendToRenderer = [&]()
	{
		World->SendAllEndOfFrameUpdates();
		// A sent pose waits in the scene until the scene next updates.
		UpdateAllPrimitiveSceneInfosForScenes({World->Scene});
		FlushRenderingCommands();
	};
	auto RendererHasPartAt = [&](float X)
	{
		const TArray<FTransform>* Sent = Components[1]->MeshObject ? Components[1]->MeshObject->GetComponentSpaceTransforms() : nullptr;
		return Sent && Sent->IsValidIndex(1) && FMath::IsNearlyEqual((*Sent)[1].GetTranslation().X, X, 0.01);
	};
	const bool bRenders = FApp::CanEverRender();
	// The engine never drops a pose in the editor, so pose and send as the game does.
#if WITH_EDITOR // A game build has GIsEditor as a constant false.
	TOptional<TGuardValue<bool>> AsGame(InPlace, GIsEditor, false);
#endif
	Components[1]->bRecentlyRendered = true;
	ApplyRaw(24);
	SendToRenderer();
	TestFalse(TEXT("a drawn rig's pose is not dropped"), State.bPoseSendDropped);
	Components[1]->bRecentlyRendered = false;
	ApplyRaw(12);
	SendToRenderer();
	TestTrue(TEXT("a pose made undrawn is owed to the renderer"), State.bPoseSendDropped);
	if (bRenders)
	{
		TestTrue(TEXT("the engine dropped the undrawn pose"), RendererHasPartAt(16.0f));
	}
	ApplyRaw(6);
	TestTrue(TEXT("an undrawn rig that still moves sends nothing"), State.bPoseSendDropped);
	ApplyRaw(6);
	SendToRenderer();
	TestFalse(TEXT("the resting pose is sent once"), State.bPoseSendDropped);
	if (bRenders)
	{
		TestTrue(TEXT("the renderer has the resting pose"), RendererHasPartAt(4.0f));
	}
	else
	{
		AddInfo(TEXT("no renderer: the sent pose itself was not checked"));
	}
#if WITH_EDITOR
	AsGame.Reset();
#endif
	ApplyRaw(21);

	FAcActorMirrorState FreshState;
	TestTrue(TEXT("first sight uses a fixed initial pose"), Domain->HoldRuntimeRig(0x02000001, Actor, FreshState));
	Domain->PresentationStates.Add(1, FreshState);
	TestFalse(TEXT("initial carrier is not reported as a raw clip"),
		Domain->GetAppliedPlayback(1, ReportedAnimation, ReportedGeneration));
	Components[1]->TickAnimation(0.2f, false);
	TestEqual(TEXT("first sight does not invent a clock"), Components[1]->GetPosition(), 0.0f);
	FreshState.DisplayRetainedParts = State.DisplayRetainedParts;
	FreshState.DisplayRetainedParts.bHeld = true;
	FreshState.DisplayRetainedParts.FirstPart = 0;
	FreshState.DisplayRetainedParts.Poses.Insert({0x00000001, {1, 0, 0, 0}, {4, 5, 6}}, 0);
	TestTrue(TEXT("held capture can pose a first-sight actor with no valid node"), Domain->HoldRuntimeRig(0x02000001, Actor, FreshState));
	TestTrue(TEXT("held capture overrides initial pose"), Components[1]->GetBoneTransform(1).GetTranslation().Equals(FVector(400, -500, 600), 0.001));
	FreshState.AppliedRuntimeComposeSig = 17;
	Domain->ApplyCommittedCharacterRig(0, 0, 0, 0, 0, 0, 0, Actor, FreshState);
	TestFalse(TEXT("leaving runtime rig clears composition once"), FreshState.AppliedRuntimeComposeSig.IsSet());
	TestFalse(TEXT("leaving runtime rig clears active state"), FreshState.bRuntimeSkeletalRig);
	Domain->PresentationStates.Add(1, FreshState);
	TestFalse(TEXT("detached rig has no applied playback"),
		Domain->GetAppliedPlayback(1, ReportedAnimation, ReportedGeneration));
	// A marker in reset-owned state proves repeated misses do not rerun composition teardown.
	FreshState.AppliedSurfaceWeatherBlock = 42;
	Domain->ApplyCommittedCharacterRig(0, 0, 0, 0, 0, 0, 0, Actor, FreshState);
	TestTrue(TEXT("repeated unavailable rig does not reset customization"), FreshState.AppliedSurfaceWeatherBlock.IsSet());
	TestTrue(TEXT("local scenery still binds its independent clock"),
		Domain->BindRuntimeSkeletalAnimation(*Components[0], 0x02000001, Domain->RuntimeSkeletalMotionKey, true, false));
	TestEqual(TEXT("local default animation keeps its rate"), Components[0]->GetPlayRate(), 1.0f);
	// The character-list preview must compose a runtime rig without a cooked bundle.
	AActor* Preview = Components[0]->GetOwner();
	TestFalse(TEXT("preview waits for composition residency"),
		Domain->ApplyPreviewComposition(Preview, 0x02000001, {}, {}, {}, {}));
	Cache->SetupAssets[0x02000001].Compose = MakeShared<FAcRuntimeSkeletalCompose>();
	UAcPartFollowerComponent* StaleFollower = NewObject<UAcPartFollowerComponent>(Preview);
	StaleFollower->SlotIndex = 0;
	StaleFollower->RegisterComponent();
	const float MidClip = Components[0]->GetSingleNodeInstance()->GetLength() * 0.5f;
	Components[0]->SetPosition(MidClip, false);
	TestTrue(TEXT("preview composes resident runtime data without cooked authorization"),
		Domain->ApplyPreviewComposition(Preview, 0x02000001, {}, {}, {}, {}));
	// The creator dresses the figure where it stands (#9476): a changed option must not restart its idle.
	TestTrue(TEXT("the clip has a middle to keep"), MidClip > 0.0f);
	TestEqual(TEXT("a new dress leaves the clip where it was"), Components[0]->GetPosition(), MidClip);
	TestFalse(TEXT("empty preview equipment removes the previous runtime follower"), StaleFollower->IsRegistered());
	// A previewed character wears the body it has in the world, a Restored outfit on its own rig's skeleton.
	{
		TStrongObjectPtr<UGameInstance> GameInstance(NewObject<UGameInstance>(GetTransientPackage()));
		TStrongObjectPtr<USkeletalMesh> Outfit(FAcRuntimeSkeletalMesh::BuildWithSkeleton(Data, {}, *Skeleton, Error));
		if (!TestNotNull(*Error, Outfit.Get())) { return false; }
		USceneComponent* HeldItem = NewObject<USceneComponent>(Preview);
		HeldItem->SetupAttachment(Components[0], TEXT("Bone1"));
		HeldItem->SetRelativeLocation(FVector(1, 2, 3));
		HeldItem->RegisterComponent();
		Components[0]->SetPlayRate(0.7f);
		Domain->SwapRuntimeBody(*Components[0], *Outfit);
		TestTrue(TEXT("the figure draws its outfit"), Components[0]->GetSkeletalMeshAsset() == Outfit.Get());
		TestEqual(TEXT("which goes on from the clip's place"), Components[0]->GetPosition(), MidClip);
		TestEqual(TEXT("at its rate"), Components[0]->GetPlayRate(), 0.7f);
		TestTrue(TEXT("still holding what it held"), HeldItem->GetAttachSocketName() == TEXT("Bone1") &&
			HeldItem->GetComponentLocation().Equals(
				Components[0]->GetSocketTransform(TEXT("Bone1")).TransformPosition(FVector(1, 2, 3)), 0.01));

		constexpr uint8 Remastered = static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered);
		TGuardValue<TObjectPtr<UMattekarRenditionSubsystem>> Renditions(
			Domain->RenditionSubsystem, NewObject<UMattekarRenditionSubsystem>(GameInstance.Get()));
		TGuardValue<bool> Committed(Domain->bCreatureRenditionCommitted, true);
		TGuardValue<uint8> Request(Domain->CommittedCharactersRequest, Remastered);
		UAcCharacterPresentationDomain::FRestoredResolution& Resolution = Domain->RestoredResolutions.Add(0x02000001);
		Resolution.PlanEpoch = Domain->RuntimePlanEpoch;
		Resolution.Request = Remastered;
		Resolution.bRestored = true;
		const auto Dress = [&](bool bCharacter)
		{
			return Domain->ApplyPreviewComposition(Preview, 0x02000001, {}, {}, {}, {}, {}, 0u, bCharacter);
		};
		TGuardValue<TObjectPtr<UAcRuntimeContentCacheDomain>> Content(
			Domain->RuntimeContentCache, NewObject<UAcRuntimeContentCacheDomain>());
		TestFalse(TEXT("a character waits for its outfit"), Dress(true));
		TestTrue(TEXT("in the body it had"), Components[0]->GetSkeletalMeshAsset() == Outfit.Get());
		const uint32 Restored = Domain->GetPreviewBodyRevision();
		Domain->CommittedCharactersRequest = static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
		TestNotEqual(TEXT("another choice for the world's bodies asks the figure to dress again"),
			Domain->GetPreviewBodyRevision(), Restored);
		TestTrue(TEXT("which the retail choice does at once"), Dress(true));
		TestTrue(TEXT("in the retail body"), Components[0]->GetSkeletalMeshAsset() == Mesh.Get());
		TestEqual(TEXT("from the clip's place again"), Components[0]->GetPosition(), MidClip);
		HeldItem->DestroyComponent();
	}
	TArray<AcPartSwap> OversizedSwaps;
	OversizedSwaps.SetNum(AC_BRIDGE_MAX_PART_SWAPS + 1);
	TestFalse(TEXT("preview rejects composition exceeding the frame capacity"),
		Domain->ApplyPreviewComposition(Preview, 0x02000001, OversizedSwaps, {}, {}, {}));
	TestTrue(TEXT("world actor binds alongside preview"), Domain->BindRuntimeSkeletalAnimation(
		*Components[1], 0x02000001, Domain->RuntimeSkeletalMotionKey, true));
	Domain->DetachAllRuntimeSkeletalBindings(Preview);
	TestTrue(TEXT("world cleanup preserves preview mesh and binding"),
		Components[0]->GetSkeletalMeshAsset() == Mesh.Get() && Domain->RuntimeSkeletalBindings.Num() == 1);
	TestNull(TEXT("world cleanup still releases the world actor"), Components[1]->GetSkeletalMeshAsset());
	Domain->DetachAllRuntimeSkeletalBindings(Preview);
	TestTrue(TEXT("repeated out-of-world cleanup keeps preview resident"), Components[0]->GetSkeletalMeshAsset() == Mesh.Get());
	Domain->DetachAllRuntimeSkeletalBindings();
	TestNull(TEXT("disconnect or shutdown releases the preview too"), Components[0]->GetSkeletalMeshAsset());
	return true;
}
#endif
