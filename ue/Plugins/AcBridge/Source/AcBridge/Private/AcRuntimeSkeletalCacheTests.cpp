#if WITH_DEV_AUTOMATION_TESTS

#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCharacterPresentationParticipants.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSkeletalAdmissionTest,
	"Mattekar.RuntimeContent.SkeletalCache.ReservationAwareAdmission",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeSkeletalAdmissionTest::RunTest(const FString& Parameters)
{
	// Seed measured charges directly: the admission/eviction code needs neither archive I/O nor
	// render resources. All decisions, evictions, reference releases, and retry rules run in the cache.
	const auto AddMotion = [](UAcRuntimeSkeletalCacheDomain& Cache, uint32 SetupId,
		uint32 MotionId, uint64 SharedBytes, uint64 SequenceBytes, uint32 PinCount = 0)
	{
		FAcRuntimeSkeletalSetupAssets* Assets = Cache.SetupAssets.Find(SetupId);
		if (!Assets)
		{
			FAcRuntimeSkeletalSetupAssets NewAssets;
			NewAssets.ChargeBytes = SharedBytes;
			Assets = &Cache.SetupAssets.Add(SetupId, MoveTemp(NewAssets));
			Cache.ResidentBytes += SharedBytes;
		}
		++Assets->RefCount;
		FAcRuntimeSkeletalResident Entry;
		Entry.SetupId = SetupId;
		Entry.ChargeBytes = SequenceBytes;
		Entry.LastUse = ++Cache.UseSerial;
		Entry.PinCount = PinCount;
		Cache.Resident.Add(Cache.MakeKey(SetupId, MotionId), MoveTemp(Entry));
		Cache.ResidentBytes += SequenceBytes;
	};

	{
		TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(
			NewObject<UAcRuntimeSkeletalCacheDomain>());
		Cache->SetBudgetBytes(100);
		AddMotion(*Cache.Get(), 1, 1, 90, 5);
		const uint64 Revision = Cache->GetResidentRevision();
		TestTrue(TEXT("Shared rig plus incoming sequence exceeds budget"),
			Cache->ExceedsAdmissionBudget(15, 1));
		TestFalse(TEXT("Impossible replacement fails preflight"), Cache->CanMakeRoom(15, 1));
		TestFalse(TEXT("Impossible replacement fails admission"), Cache->MakeRoom(15, 1));
		TestEqual(TEXT("Rejected replacement keeps old charge"), Cache->ResidentBytes, uint64(95));
		TestTrue(TEXT("Rejected replacement keeps old motion"),
			Cache->Resident.Contains(Cache->MakeKey(1, 1)));
		TestEqual(TEXT("Rejected replacement keeps rig reference"),
			Cache->SetupAssets.FindChecked(1).RefCount, uint32(1));
		TestEqual(TEXT("Rejected replacement performs no eviction"), Cache->Evictions, uint64(0));
		TestEqual(TEXT("Rejected replacement preserves revision"), Cache->GetResidentRevision(), Revision);

		const uint64 IncomingKey = Cache->MakeKey(1, 2);
		Cache->RecordFailure(IncomingKey, TEXT("replacement exceeds budget"),
			Cache->ExceedsAdmissionBudget(15, 1), false);
		EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
		FString Error;
		TestTrue(TEXT("Budget rejection is visible"), Cache->GetRequestFailure(1, 2, Failure, Error));
		TestEqual(TEXT("Impossible replacement is retryable budget pressure"),
			Failure, EAcRuntimeContentRequestFailure::BudgetPressure);
		TestTrue(TEXT("Increase budget to minimum fit"), Cache->SetBudgetBytes(105));
		TestFalse(TEXT("Budget increase expires rejection"), Cache->GetRequestFailure(1, 2, Failure, Error));
		TestTrue(TEXT("Replacement fits after budget increase"), Cache->MakeRoom(15, 1));
		TestEqual(TEXT("Successful replacement retains shared rig charge"), Cache->ResidentBytes, uint64(90));
		TestEqual(TEXT("Reservation survives last old motion eviction"),
			Cache->SetupAssets.FindChecked(1).RefCount, uint32(1));
	}

	{
		TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(
			NewObject<UAcRuntimeSkeletalCacheDomain>());
		Cache->SetBudgetBytes(100);
		AddMotion(*Cache.Get(), 1, 1, 90, 5);
		TestFalse(TEXT("Exact fit is within budget"), Cache->ExceedsAdmissionBudget(10, 1));
		TestTrue(TEXT("Exact fit passes preflight"), Cache->CanMakeRoom(10, 1));
		TestTrue(TEXT("Exact fit makes room"), Cache->MakeRoom(10, 1));
		TestEqual(TEXT("Exact fit frees only old sequence"), Cache->ResidentBytes, uint64(90));
		TestEqual(TEXT("Exact fit evicts one motion"), Cache->Evictions, uint64(1));
		TestEqual(TEXT("Exact fit retains one incoming reference"),
			Cache->SetupAssets.FindChecked(1).RefCount, uint32(1));
	}

	{
		TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(
			NewObject<UAcRuntimeSkeletalCacheDomain>());
		Cache->SetBudgetBytes(100);
		AddMotion(*Cache.Get(), 1, 1, 60, 5);
		AddMotion(*Cache.Get(), 2, 1, 20, 5, 1);
		TestFalse(TEXT("Incoming rig and sequence can fit without pins"),
			Cache->ExceedsAdmissionBudget(20, 1));
		TestFalse(TEXT("Pinned other rig prevents preflight"), Cache->CanMakeRoom(20, 1));
		TestFalse(TEXT("Pinned other rig prevents admission"), Cache->MakeRoom(20, 1));
		TestEqual(TEXT("Pin rejection preserves both old motions"), Cache->Resident.Num(), 2);
		TestEqual(TEXT("Pin rejection preserves charges"), Cache->ResidentBytes, uint64(90));
		Cache->RecordFailure(Cache->MakeKey(1, 2), TEXT("pinned rig prevents admission"), false, true);
		FString Error;
		TestTrue(TEXT("Pin rejection is current"), Cache->GetRequestError(1, 2, Error));
		TestTrue(TEXT("Release other rig's pinned motion"), Cache->ReleaseBoundSkeletalMesh(2, 1));
		TestFalse(TEXT("Pin release expires rejection"), Cache->GetRequestError(1, 2, Error));
		TestTrue(TEXT("Replacement succeeds after pin release"), Cache->MakeRoom(20, 1));
		TestEqual(TEXT("Only reserved rig remains charged"), Cache->ResidentBytes, uint64(60));
		TestFalse(TEXT("Other rig is reclaimed with last motion"), Cache->SetupAssets.Contains(2));
		TestEqual(TEXT("Reserved rig survives both evictions"),
			Cache->SetupAssets.FindChecked(1).RefCount, uint32(1));
	}

	{
		TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(
			NewObject<UAcRuntimeSkeletalCacheDomain>());
		Cache->SetBudgetBytes(100);
		AddMotion(*Cache.Get(), 1, 1, 90, 5);
		TestTrue(TEXT("A new rig may reclaim the entire old rig"), Cache->MakeRoom(100));
		TestEqual(TEXT("Unreserved rig and motion charges are reclaimed"), Cache->ResidentBytes, uint64(0));
		TestTrue(TEXT("Unreserved shared assets are removed"), Cache->SetupAssets.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSkeletalActivePinsTest,
	"Mattekar.RuntimeContent.SkeletalCache.ActiveBindings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeSkeletalActivePinsTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(NewObject<UAcRuntimeSkeletalCacheDomain>());
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	Domain->RuntimeSkeletalCache = Cache.Get();
	Cache->SetBudgetBytes(100);
	const uint32 SetupId = 0x02000001;
	const uint32 FirstMotion = 0x03000001;
	const uint32 SecondMotion = FirstMotion + 1;
	const uint64 FirstKey = Cache->MakeKey(SetupId, FirstMotion);
	const uint64 SecondKey = Cache->MakeKey(SetupId, SecondMotion);
	FAcRuntimeSkeletalMeshData MeshData;
	FAcRuntimeSkeletalBone Bone;
	Bone.Name = TEXT("Root");
	MeshData.Bones.Add(Bone);
	for (const FVector3f& Position : {FVector3f(0, 0, 0), FVector3f(10, 0, 0), FVector3f(0, 10, 0)})
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = Position;
		MeshData.Vertices.Add(Vertex);
	}
	MeshData.Indices = {0, 1, 2};
	USkeleton* Skeleton = nullptr;
	FString Error;
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, Error);
	if (!TestNotNull(FString::Printf(TEXT("fixture mesh builds: %s"), *Error), Mesh))
	{
		return false;
	}
	FAcRuntimeSkeletalSetupAssets Assets;
	Assets.Mesh = Mesh;
	Assets.Skeleton = Skeleton;
	Assets.ChargeBytes = 90;
	Assets.RefCount = 2;
	Cache->SetupAssets.Add(SetupId, MoveTemp(Assets));
	for (const uint32 Motion : {FirstMotion, SecondMotion})
	{
		const FTransform3f Samples[] = {FTransform3f::Identity, FTransform3f::Identity};
		TArray<uint8> Stream;
		Stream.Append(reinterpret_cast<const uint8*>(Samples), sizeof(Samples));
		UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
		if (!TestTrue(TEXT("fixture sequence builds"), Sequence->BuildRuntime(Skeleton,
			NewObject<UAcRuntimeAnimCodec>(), MoveTemp(Stream), 1, 2, FFrameRate(1, 1), 1.0, Error)))
		{
			return false;
		}
		FAcRuntimeSkeletalResident Entry;
		Entry.Sequence = Sequence;
		Entry.SetupId = SetupId;
		Entry.ChargeBytes = 5;
		Entry.LastUse = ++Cache->UseSerial;
		Cache->Resident.Add(Cache->MakeKey(SetupId, Motion), MoveTemp(Entry));
	}
	Cache->ResidentBytes = 100;

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("isolated preview world"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		Domain->DetachAllRuntimeSkeletalBindings();
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	ASkeletalMeshActor* FirstActor = World->SpawnActor<ASkeletalMeshActor>();
	ASkeletalMeshActor* SecondActor = World->SpawnActor<ASkeletalMeshActor>();
	USkeletalMeshComponent* First = FirstActor->GetSkeletalMeshComponent();
	USkeletalMeshComponent* Second = SecondActor->GetSkeletalMeshComponent();
	if (!TestTrue(TEXT("first registered component binds"), Domain->BindRuntimeSkeletalAnimation(
			*First, SetupId, FirstMotion, true)) ||
		!TestTrue(TEXT("second registered component binds"), Domain->BindRuntimeSkeletalAnimation(
			*Second, SetupId, FirstMotion, false)))
	{
		return false;
	}
	TestEqual(TEXT("each bound component owns a pin"), Cache->Resident.FindChecked(FirstKey).PinCount, uint32(2));
	TestFalse(TEXT("active sequences remain charged during admission"), Cache->MakeRoom(10, SetupId));
	TestFalse(TEXT("budget cannot discard a live bound rig"), Cache->SetBudgetBytes(94));
	Domain->ReconcileRuntimeSkeletalBindings();
	TestEqual(TEXT("held bindings retain pins"), Cache->Resident.FindChecked(FirstKey).PinCount, uint32(2));
	TestTrue(TEXT("same-key refresh succeeds"), Domain->BindRuntimeSkeletalAnimation(*First, SetupId, FirstMotion, true));
	TestEqual(TEXT("same-key refresh does not leak a pin"), Cache->Resident.FindChecked(FirstKey).PinCount, uint32(2));

	// Exercise the real source-cursor apply with an already bound resident, independent of archive
	// resolution. CYCLIC Ready/locomotion nodes must consume fractional source phase, not start a UE clock.
	FAcActorMirrorState CursorState;
	CursorState.SetAppliedRuntimeRig(SetupId, FirstMotion, true);
	CursorState.AppliedRuntimePlanEpoch = Domain->RuntimePlanEpoch;
	const uint32 CyclicFlags = AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC;
	TestTrue(TEXT("cyclic Ready applies the resident source cursor"), Domain->ApplyAuthoritativeRuntimeRig(
		SetupId, 0x003D0003, FirstMotion, 17.25f, 30.0f, 1, CyclicFlags, *FirstActor, CursorState));
	UAnimSingleNodeInstance* CursorInstance = First->GetSingleNodeInstance();
	if (!TestNotNull(TEXT("source cursor retains a single-node instance"), CursorInstance))
	{
		return false;
	}
	TestEqual(TEXT("Ready preserves fractional source frame"), CursorInstance->GetCurrentTime(),
		17.25f / 30.0f, 0.00001f);
	TestEqual(TEXT("cyclic source playback has no independent clock"), CursorInstance->GetPlayRate(), 0.0f);
	TestTrue(TEXT("cyclic locomotion updates the resident source cursor"), Domain->ApplyAuthoritativeRuntimeRig(
		SetupId, 0x003D0005, FirstMotion, 17.75f, 30.0f, 1, CyclicFlags, *FirstActor, CursorState));
	TestEqual(TEXT("a fractional change within the same integer frame updates the pose time"),
		CursorInstance->GetCurrentTime(), 17.75f / 30.0f, 0.00001f);
	First->TickAnimation(0.25f, false);
	First->RefreshBoneTransforms();
	TestEqual(TEXT("component tick cannot advance past the source cursor"),
		CursorInstance->GetCurrentTime(), 17.75f / 30.0f, 0.00001f);
	const auto PositionedCount = Domain->ProfileAuthoritativePositioned;
	const auto HeldCount = Domain->ProfileAuthoritativeHeld;
	TestTrue(TEXT("unchanged source cursor stays applied"), Domain->ApplyAuthoritativeRuntimeRig(
		SetupId, 0x003D0005, FirstMotion, 17.75f, 30.0f, 1, CyclicFlags, *FirstActor, CursorState));
	TestEqual(TEXT("unchanged source cursor avoids repositioning"),
		Domain->ProfileAuthoritativePositioned, PositionedCount);
	TestEqual(TEXT("unchanged source cursor uses the held pose path"),
		Domain->ProfileAuthoritativeHeld, HeldCount + 1);
	AcObject CursorObject{};
	CursorObject.setup_id = SetupId;
	CursorObject.anim_state = 0x003D0003;
	CursorState.DisplayAnimationCursor = {};
	Domain->ApplyCommittedCharacterRigSteady(CursorObject, *FirstActor, CursorState, {});
	TestEqual(TEXT("invalid source data holds the last fractional pose"),
		CursorInstance->GetCurrentTime(), 17.75f / 30.0f, 0.00001f);
	TestEqual(TEXT("invalid source data keeps the sequence clock stopped"), CursorInstance->GetPlayRate(), 0.0f);
	TestTrue(TEXT("invalid source data retains the bound sequence"),
		CursorInstance->GetAnimationAsset() == Cache->Resident.FindChecked(FirstKey).Sequence);
	TestEqual(TEXT("source cursor updates and holds preserve both consumer pins"),
		Cache->Resident.FindChecked(FirstKey).PinCount, uint32(2));
	TestTrue(TEXT("a rig this domain poses skips its own tick's pose evaluation"), First->bNoSkeletonUpdate);

	const USkeletalMesh* PreviousMesh = First->GetSkeletalMeshAsset();
	const FSingleAnimationPlayData PreviousAnimation = First->AnimationData;
	FAcSkeletalRenditionParticipant Participant(*Domain);
	FMattekarRenditionPrepareContext Transition;
	Transition.TransactionToken = 41;
	Transition.ProposedGeneration = Domain->PresentationGeneration + 1;
	TSharedPtr<const FMattekarRenditionPreparedHandle> Prepared;
	Participant.Prepare(Transition,
		[&Prepared](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle) { Prepared = Handle; },
		[this](FName) { AddError(TEXT("runtime transition unexpectedly failed")); });
	if (!TestTrue(TEXT("runtime transition prepares immediately"), Prepared.IsValid())) { return false; }
	const uint64 PreviousPlanEpoch = Domain->RuntimePlanEpoch;
	FMattekarRenditionPrepareContext WrongTransition = Transition;
	++WrongTransition.TransactionToken;
	TestFalse(TEXT("runtime transition rejects another transaction's handle"),
		Participant.RebaseContinuity(WrongTransition, *Prepared));
	Participant.Commit(WrongTransition, *Prepared);
	TestEqual(TEXT("wrong transaction does not change routing"), Domain->RuntimePlanEpoch, PreviousPlanEpoch);
	// Runtime assets are not replaced by the transition, so ordinary population changes can rebase.
	Domain->ActiveObjects.Add(42);
	FAcAnimatedObjectPresentationFrameV1 TransitionObject;
	TransitionObject.Object.object_id = 42;
	TransitionObject.Object.setup_id = SetupId;
	Domain->PresentationStates.Add(42, CursorState);
	Domain->RebuildEffectBinding(TransitionObject, 1, *FirstActor);
	TestEqual(TEXT("effect binding starts at the previous generation"),
		Domain->EffectBindings.FindChecked(42).PresentationGeneration, Domain->PresentationGeneration);
	TestTrue(TEXT("runtime transition rebases after the object set changes"),
		Participant.RebaseContinuity(Transition, *Prepared));
	Participant.Commit(Transition, *Prepared);
	TestEqual(TEXT("runtime participant publishes the committed generation"),
		Domain->PresentationGeneration, Transition.ProposedGeneration);
	TestEqual(TEXT("runtime participant invalidates route plans"), Domain->RuntimePlanEpoch, PreviousPlanEpoch + 1);
	Domain->RebuildEffectBinding(TransitionObject, 1, *FirstActor);
	TestEqual(TEXT("effect binding refreshes to the committed generation"),
		Domain->EffectBindings.FindChecked(42).PresentationGeneration, Transition.ProposedGeneration);
	TestTrue(TEXT("runtime transition preserves the mesh"), First->GetSkeletalMeshAsset() == PreviousMesh);
	TestTrue(TEXT("runtime transition preserves the animation instance"), First->GetSingleNodeInstance() == CursorInstance);
	TestEqual(TEXT("runtime transition preserves held playback time"), CursorInstance->GetCurrentTime(), 17.75f / 30.0f, 0.00001f);
	TestEqual(TEXT("runtime transition retains both cache pins"), Cache->Resident.FindChecked(FirstKey).PinCount, uint32(2));
	bool bAbortAcknowledged = false;
	Participant.Abort(Transition, Prepared, [&bAbortAcknowledged]() { bAbortAcknowledged = true; });
	TestTrue(TEXT("runtime abort acknowledges without retained work"), bAbortAcknowledged);
	Domain->ActiveObjects.Remove(42);
	Domain->PresentationStates.Remove(42);
	Domain->EffectBindings.Remove(42);
	// Registered SetEnableAnimation defers to the global core ticker. Toggle while unregistered
	// instead so this isolated fixture exercises a disabled registered component without ticking
	// unrelated editor work. Re-registration may discard its live instance; saved playback must survive.
	First->UnregisterComponent();
	First->SetEnableAnimation(false);
	First->RegisterComponent();
	TestFalse(TEXT("fixture animation is disabled before replacement"), First->bEnableAnimation);
	TestFalse(TEXT("disabled component refuses a replacement binding"), Domain->BindRuntimeSkeletalAnimation(
		*First, SetupId, SecondMotion, false));
	TestTrue(TEXT("rejected replacement retains the old mesh"), First->GetSkeletalMeshAsset() == PreviousMesh);
	TestTrue(TEXT("rejected replacement retains the saved sequence"),
		First->AnimationData.AnimToPlay == PreviousAnimation.AnimToPlay);
	TestEqual(TEXT("rejected replacement retains saved looping"),
		First->AnimationData.bSavedLooping, PreviousAnimation.bSavedLooping);
	TestEqual(TEXT("rejected replacement retains saved playing"),
		First->AnimationData.bSavedPlaying, PreviousAnimation.bSavedPlaying);
	TestEqual(TEXT("rejected replacement retains saved time"),
		First->AnimationData.SavedPosition, PreviousAnimation.SavedPosition);
	TestEqual(TEXT("rejected replacement retains both old consumer pins"),
		Cache->Resident.FindChecked(FirstKey).PinCount, uint32(2));
	TestEqual(TEXT("rejected replacement leaks no new pin"),
		Cache->Resident.FindChecked(SecondKey).PinCount, uint32(0));
	First->UnregisterComponent();
	First->SetEnableAnimation(true);
	First->RegisterComponent();
	UAnimSingleNodeInstance* ResumedInstance = First->GetSingleNodeInstance();
	if (!TestNotNull(TEXT("reenabling restores a live animation instance"), ResumedInstance))
	{
		return false;
	}
	TestTrue(TEXT("reenabling resumes the previous sequence"),
		ResumedInstance->GetAnimationAsset() == PreviousAnimation.AnimToPlay);
	TestEqual(TEXT("reenabling resumes previous looping"), ResumedInstance->IsLooping(), PreviousAnimation.bSavedLooping);
	TestEqual(TEXT("reenabling resumes previous playing"), ResumedInstance->IsPlaying(), PreviousAnimation.bSavedPlaying);
	TestEqual(TEXT("reenabling resumes previous time"), ResumedInstance->GetCurrentTime(), PreviousAnimation.SavedPosition);
	TestEqual(TEXT("reenabling retains exactly the original pins"),
		Cache->Resident.FindChecked(FirstKey).PinCount, uint32(2));

	TestTrue(TEXT("switch to another resident clip"), Domain->BindRuntimeSkeletalAnimation(
		*First, SetupId, SecondMotion, false));
	TestEqual(TEXT("swap releases only its old pin"), Cache->Resident.FindChecked(FirstKey).PinCount, uint32(1));
	TestEqual(TEXT("swap owns the new pin"), Cache->Resident.FindChecked(SecondKey).PinCount, uint32(1));
	TestTrue(TEXT("component actually plays replacement sequence"),
		First->GetSingleNodeInstance()->GetAnimationAsset() == Cache->Resident.FindChecked(SecondKey).Sequence);
	TestTrue(TEXT("saved animation also replaces the old sequence"),
		First->AnimationData.AnimToPlay == Cache->Resident.FindChecked(SecondKey).Sequence);
	Domain->DetachRuntimeSkeletalBinding(*Second);
	TestNull(TEXT("detaching clears the mesh"), Second->GetSkeletalMeshAsset());
	TestNull(TEXT("detaching clears the animation instance"), Second->GetSingleNodeInstance());
	TestNull(TEXT("detaching clears saved animation"), Second->AnimationData.AnimToPlay.Get());
	TestEqual(TEXT("last old consumer releases its pin"), Cache->Resident.FindChecked(FirstKey).PinCount, uint32(0));

	// External replacement can leave saved AnimationData behind even after mesh/instance replacement.
	First->ClearAnimScriptInstance();
	First->SetSkeletalMesh(nullptr);
	Domain->ReconcileMirroredSkeletalBindings();
	TestNull(TEXT("reconciliation drops stale saved runtime animation"), First->AnimationData.AnimToPlay.Get());
	TestEqual(TEXT("external replacement releases pin"), Cache->Resident.FindChecked(SecondKey).PinCount, uint32(0));

	TestTrue(TEXT("rebind before bridge loss"), Domain->BindRuntimeSkeletalAnimation(*First, SetupId, FirstMotion, true));
	Domain->OnBridgeLost();
	TestNull(TEXT("bridge loss detaches component mesh"), First->GetSkeletalMeshAsset());
	TestNull(TEXT("bridge loss clears saved sequence"), First->AnimationData.AnimToPlay.Get());
	TestTrue(TEXT("bridge loss clears binding records"), Domain->RuntimeSkeletalBindings.IsEmpty());
	TestEqual(TEXT("bridge loss releases pin"), Cache->Resident.FindChecked(FirstKey).PinCount, uint32(0));

	// A mirrored host that disappeared must detach, while world-owned scenery is independent of that map.
	TestTrue(TEXT("mirror binds before retirement"), Domain->BindRuntimeSkeletalAnimation(
		*First, SetupId, FirstMotion, true, true, 42));
	TestTrue(TEXT("scenery binds independently"), Domain->BindRuntimeSkeletalAnimation(
		*Second, SetupId, SecondMotion, true, false));
	TStrongObjectPtr<UAcObjectMirror> Mirror(NewObject<UAcObjectMirror>());
	Domain->Mirror = Mirror.Get();
	Domain->ReconcileMirroredSkeletalBindings();
	TestNull(TEXT("retired mirror no longer retains mesh"), First->GetSkeletalMeshAsset());
	TestEqual(TEXT("retired mirror releases pin"), Cache->Resident.FindChecked(FirstKey).PinCount, uint32(0));
	TestTrue(TEXT("scenery survives mirror reconciliation"), Second->GetSkeletalMeshAsset() == Mesh);
	TestEqual(TEXT("scenery remains charged"), Cache->Resident.FindChecked(SecondKey).PinCount, uint32(1));
	// The same component and clip bound again in the other role belongs to the mirrored actors' pass from then on.
	TestTrue(TEXT("scenery binds again as a mirror"), Domain->BindRuntimeSkeletalAnimation(
		*Second, SetupId, SecondMotion, true, true, 43));
	Domain->ReconcileMirroredSkeletalBindings();
	TestNull(TEXT("and retires with its mirror"), Second->GetSkeletalMeshAsset());
	TestTrue(TEXT("scenery binds once more"), Domain->BindRuntimeSkeletalAnimation(*Second, SetupId, SecondMotion, true, false));
	Domain->ResetRuntimeSkeletalRoutes();
	TestNull(TEXT("route reset detaches scenery mesh"), Second->GetSkeletalMeshAsset());
	TestNull(TEXT("route reset clears scenery animation"), Second->AnimationData.AnimToPlay.Get());

	// AdvanceScenery creates this component with NewObject, binds saved animation, and only then
	// registers it. Exercise that actual unregistered branch, not a spawned actor's native component.
	UAcDefaultAnimatedSceneryComponent* Unregistered =
		NewObject<UAcDefaultAnimatedSceneryComponent>(FirstActor);
	Unregistered->SetupAttachment(FirstActor->GetRootComponent());
	TestFalse(TEXT("new scenery component starts unregistered"), Unregistered->IsRegistered());
	TestNull(TEXT("unregistered scenery has no animation instance"), Unregistered->GetSingleNodeInstance());
	if (!TestTrue(TEXT("bind before scenery registration"), Domain->BindRuntimeSkeletalAnimation(
			*Unregistered, SetupId, SecondMotion, true, false)))
	{
		return false;
	}
	TestTrue(TEXT("unregistered binding stores its mesh"), Unregistered->GetSkeletalMeshAsset() == Mesh);
	TestTrue(TEXT("unregistered binding stores its sequence"),
		Unregistered->AnimationData.AnimToPlay == Cache->Resident.FindChecked(SecondKey).Sequence);
	TestTrue(TEXT("unregistered binding saves looping"), Unregistered->AnimationData.bSavedLooping);
	TestTrue(TEXT("unregistered binding saves playing"), Unregistered->AnimationData.bSavedPlaying);
	TestEqual(TEXT("unregistered binding saves initial time"), Unregistered->AnimationData.SavedPosition, 0.0f);
	TestEqual(TEXT("unregistered component owns one pin"), Cache->Resident.FindChecked(SecondKey).PinCount, uint32(1));
	Domain->ReconcileRuntimeSkeletalBindings();
	TestEqual(TEXT("reconciliation preserves pending registration pin"),
		Cache->Resident.FindChecked(SecondKey).PinCount, uint32(1));
	Unregistered->RegisterComponent();
	TestTrue(TEXT("scenery component registers"), Unregistered->IsRegistered());
	UAnimSingleNodeInstance* SceneryInstance = Unregistered->GetSingleNodeInstance();
	if (!TestNotNull(TEXT("registration creates the single-node instance"), SceneryInstance))
	{
		return false;
	}
	TestTrue(TEXT("registration installs the saved sequence"),
		SceneryInstance->GetAnimationAsset() == Cache->Resident.FindChecked(SecondKey).Sequence);
	TestTrue(TEXT("registration restores looping"), SceneryInstance->IsLooping());
	TestTrue(TEXT("registration restores playing"), SceneryInstance->IsPlaying());
	TestEqual(TEXT("registration starts at the saved time"), SceneryInstance->GetCurrentTime(), 0.0f);
	Unregistered->TickAnimation(1.25f, false);
	Unregistered->RefreshBoneTransforms();
	TestEqual(TEXT("registered scenery advances and loops"),
		SceneryInstance->GetCurrentTime(), 0.25f, 0.0001f);
	TestEqual(TEXT("registration does not acquire an extra pin"),
		Cache->Resident.FindChecked(SecondKey).PinCount, uint32(1));
	Unregistered->DestroyComponent();
	TestTrue(TEXT("the per-frame pass still releases destroyed scenery"),
		Domain->ReconcileRuntimeSkeletalBindings(/*bIncludeLocalBindings=*/false));
	TestEqual(TEXT("destroyed scenery releases its pin"), Cache->Resident.FindChecked(SecondKey).PinCount, uint32(0));
	TestFalse(TEXT("nothing is left to release"),
		Domain->ReconcileRuntimeSkeletalBindings(/*bIncludeLocalBindings=*/false));

	// The streamer retires a block's actor at once but destroys it across later ticks: the rig is
	// unregistered yet still alive, so its weak key stays valid. Retirement releases it directly.
	UAcDefaultAnimatedSceneryComponent* Retiring =
		NewObject<UAcDefaultAnimatedSceneryComponent>(FirstActor);
	Retiring->SetupAttachment(FirstActor->GetRootComponent());
	TestTrue(TEXT("bind a scenery rig on the retiring actor"), Domain->BindRuntimeSkeletalAnimation(
		*Retiring, SetupId, SecondMotion, true, false));
	Retiring->RegisterComponent();
	USceneComponent* RetiringChild = NewObject<USceneComponent>(FirstActor);
	RetiringChild->SetupAttachment(Retiring, TEXT("Root"));
	RetiringChild->SetRelativeLocation(FVector(10, 20, 30));
	RetiringChild->RegisterComponent();
	const FTransform RetiringChildPose = RetiringChild->GetComponentTransform();
	TestTrue(TEXT("loaded scenery child uses its real bone frame"), RetiringChildPose.GetLocation().Equals(
		Retiring->GetSocketTransform(TEXT("Root")).TransformPosition(FVector(10, 20, 30))));
	TestTrue(TEXT("ordinary clip replacement keeps the rig bound"), Domain->BindRuntimeSkeletalAnimation(
		*Retiring, SetupId, FirstMotion, true, false));
	TestTrue(TEXT("ordinary clip replacement preserves live socket attachments"),
		RetiringChild->GetAttachParent() == Retiring && RetiringChild->GetAttachSocketName() == TEXT("Root"));
	FirstActor->UnregisterAllComponents();
	Domain->ReleaseRetiredActorBindings(*FirstActor);
	RetiringChild->UpdateComponentToWorld();
	TestNull(TEXT("retirement detaches socket children before releasing the rig"), RetiringChild->GetAttachParent());
	TestTrue(TEXT("retirement preserves the child's last real pose"),
		RetiringChild->GetComponentTransform().Equals(RetiringChildPose));
	TestEqual(TEXT("retirement releases the rig's pin before destruction"),
		Cache->Resident.FindChecked(SecondKey).PinCount, uint32(0));
	TestEqual(TEXT("retirement also releases the replacement clip's pin"),
		Cache->Resident.FindChecked(FirstKey).PinCount, uint32(0));
	TestFalse(TEXT("retirement leaves no binding for the rig"),
		Domain->RuntimeSkeletalBindings.Contains(TWeakObjectPtr<USkeletalMeshComponent>(Retiring)));
	Retiring->DestroyComponent();
	RetiringChild->DestroyComponent();
	TestTrue(TEXT("destroyed scenery leaves no binding"), Domain->RuntimeSkeletalBindings.IsEmpty());

	// bDeferConstruction postpones FinishSpawning, but native scene components already register in
	// PostSpawnInitialize. Match SpawnSkeletal's bind -> FinishSpawning -> InitAnim sequence as well.
	FActorSpawnParameters DeferredParameters;
	DeferredParameters.bDeferConstruction = true;
	ASkeletalMeshActor* DeferredActor = World->SpawnActor<ASkeletalMeshActor>(
		ASkeletalMeshActor::StaticClass(), FTransform::Identity, DeferredParameters);
	if (!TestNotNull(TEXT("deferred skeletal actor spawns"), DeferredActor))
	{
		return false;
	}
	USkeletalMeshComponent* DeferredComponent = DeferredActor->GetSkeletalMeshComponent();
	TestTrue(TEXT("deferred actor's native component is already registered"), DeferredComponent->IsRegistered());
	if (!TestTrue(TEXT("bind before FinishSpawning"), Domain->BindRuntimeSkeletalAnimation(
			*DeferredComponent, SetupId, FirstMotion, true, true, 91)))
	{
		return false;
	}
	TestEqual(TEXT("deferred actor owns one pin before FinishSpawning"),
		Cache->Resident.FindChecked(FirstKey).PinCount, uint32(1));
	DeferredActor->FinishSpawning(FTransform::Identity);
	DeferredComponent->InitAnim(true);
	UAnimSingleNodeInstance* DeferredInstance = DeferredComponent->GetSingleNodeInstance();
	if (!TestNotNull(TEXT("deferred actor has an instance after FinishSpawning"), DeferredInstance))
	{
		return false;
	}
	TestTrue(TEXT("deferred actor keeps the bound sequence after reinitialization"),
		DeferredInstance->GetAnimationAsset() == Cache->Resident.FindChecked(FirstKey).Sequence);
	TestTrue(TEXT("deferred actor keeps looping after reinitialization"), DeferredInstance->IsLooping());
	TestEqual(TEXT("FinishSpawning does not acquire an extra pin"),
		Cache->Resident.FindChecked(FirstKey).PinCount, uint32(1));
	DeferredActor->Destroy();
	Domain->ReconcileRuntimeSkeletalBindings();
	TestEqual(TEXT("destroyed deferred actor releases its pin"),
		Cache->Resident.FindChecked(FirstKey).PinCount, uint32(0));
	TestTrue(TEXT("destroyed deferred actor leaves no binding"), Domain->RuntimeSkeletalBindings.IsEmpty());
	TestTrue(TEXT("released objects can be reclaimed"), Cache->MakeRoom(100));
	TestEqual(TEXT("reclaim accounts for both sequences and shared rig"), Cache->ResidentBytes, uint64(0));
	return true;
}

#endif
