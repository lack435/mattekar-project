#if WITH_DEV_AUTOMATION_TESTS

#include "AcAuthoredPropComponent.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcCharacterPresentationDomain.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/Skeleton.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/HitResult.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "Util/AcMeshCollision.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDefaultAnimatedPlacementTest,
	"Mattekar.WorldStream.DefaultAnimatedPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Issue #2750: a placed object or room static whose setup carries Setup.DefaultAnimation (the
// windmill rotor) plays it over its static mesh, which keeps collision; authored parts named for a
// rig bone follow that bone.
bool FAcDefaultAnimatedPlacementTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(NewObject<UAcRuntimeSkeletalCacheDomain>());
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	Domain->RuntimeSkeletalCache = Cache.Get();
	Cache->SetBudgetBytes(100);
	const uint32 SetupId = 0x020003E5;
	const uint32 DefaultAnimationKey = 0xFFFF0004; // RuntimeSkeletalCorpusDefaultAnimationKey
	const FVector BladeOffset(0.0, 0.0, 100.0);

	// The runtime rig's layout (AcRuntimeSkeletalAssembly): a synthetic root with one PartNN bone per
	// retail part. Here a hub and a blade 1 m above it.
	FAcRuntimeSkeletalMeshData MeshData;
	FAcRuntimeSkeletalBone Root;
	Root.Name = TEXT("Root");
	MeshData.Bones.Add(Root);
	FAcRuntimeSkeletalBone Hub;
	Hub.Name = TEXT("Part00");
	Hub.ParentIndex = 0;
	MeshData.Bones.Add(Hub);
	FAcRuntimeSkeletalBone Blade;
	Blade.Name = TEXT("Part01");
	Blade.ParentIndex = 0;
	Blade.Pose = FTransform(BladeOffset);
	MeshData.Bones.Add(Blade);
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
	if (!TestNotNull(FString::Printf(TEXT("fixture rig builds: %s"), *Error), Mesh))
	{
		return false;
	}
	FAcRuntimeSkeletalSetupAssets Assets;
	Assets.Mesh = Mesh;
	Assets.Skeleton = Skeleton;
	Assets.ChargeBytes = 90;
	Assets.RefCount = 1;
	Cache->SetupAssets.Add(SetupId, MoveTemp(Assets));
	// Key-major samples: the blade holds its rest offset on both keys.
	const FTransform3f BladeSample{FVector3f{BladeOffset}};
	const FTransform3f Samples[] = {
		FTransform3f::Identity, FTransform3f::Identity, BladeSample,
		FTransform3f::Identity, FTransform3f::Identity, BladeSample};
	TArray<uint8> Stream;
	Stream.Append(reinterpret_cast<const uint8*>(Samples), sizeof(Samples));
	UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
	if (!TestTrue(TEXT("fixture default loop builds"), Sequence->BuildRuntime(Skeleton,
		NewObject<UAcRuntimeAnimCodec>(), MoveTemp(Stream), 3, 2, FFrameRate(1, 1), 1.0, Error)))
	{
		return false;
	}
	FAcRuntimeSkeletalResident Entry;
	Entry.Sequence = Sequence;
	Entry.SetupId = SetupId;
	Entry.ChargeBytes = 5;
	Entry.LastUse = ++Cache->UseSerial;
	const uint64 Key = Cache->MakeKey(SetupId, DefaultAnimationKey);
	Cache->Resident.Add(Key, MoveTemp(Entry));
	Cache->ResidentBytes = 95;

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

	// The streamer's order: static root configured, overlay created and presented, then both register.
	const FTransform Placement(FRotator(0.0, 90.0, 90.0), FVector(1000.0, 2000.0, 300.0));
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), Placement);
	UStaticMeshComponent* Static = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Static);
	Actor->SetActorTransform(Placement);
	Static->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Static->SetCustomPrimitiveDataFloat(1, 3.5f); // an interior cell's ambient glow
	UAcDefaultAnimatedSceneryComponent* Animated = UAcDefaultAnimatedSceneryComponent::CreateBound(
		*Domain, *Actor, SetupId, FVector3f::ZeroVector);
	if (!TestNotNull(TEXT("a default-animated setup binds its loop"), Animated))
	{
		return false;
	}
	TestFalse(TEXT("the overlay binds before registration"), Animated->IsRegistered());
	TestEqual(TEXT("the rig is presentation only"), Animated->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	TestTrue(TEXT("the rig keeps the retail source identity"),
		Animated->ComponentHasTag(TEXT("AcSource_0x020003E5")));
	Animated->PresentOver(*Static);
	Static->RegisterComponent();
	Animated->RegisterComponent();

	TestFalse(TEXT("the static mesh stops drawing"), Static->IsVisible());
	TestEqual(TEXT("the static mesh keeps its collision"), Static->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	FHitResult Hit;
	Hit.Component = Static;
	TestTrue(TEXT("the hidden static mesh still occludes the camera"), AcUtil::IsOpaqueCameraBlocker(Hit));
	ExpectCameraBodies(*this, *Actor);
	TestTrue(TEXT("the rig rides the placement"), Animated->GetAttachParent() == Static &&
		Animated->GetComponentTransform().Equals(Static->GetComponentTransform()));
	const TArray<float>& Data = Animated->GetCustomPrimitiveData().Data;
	TestTrue(TEXT("the rig carries the static's primitive data"),
		Data.IsValidIndex(1) && FMath::IsNearlyEqual(Data[1], 3.5f));
	const UAnimSingleNodeInstance* Instance = Animated->GetSingleNodeInstance();
	TestTrue(TEXT("registration plays the default loop"),
		Instance && Instance->GetAnimationAsset() == Sequence && Instance->IsLooping() && Instance->IsPlaying());
	TestEqual(TEXT("the bound overlay owns one pin"), Cache->Resident.FindChecked(Key).PinCount, uint32(1));

	TestEqual(TEXT("an authored part named for a rig bone follows it"),
		UAcAuthoredPropComponent::PartSocket(*Animated, TEXT("Part01")), FName(TEXT("Part01")));
	TestEqual(TEXT("other part names ride the origin"),
		UAcAuthoredPropComponent::PartSocket(*Animated, TEXT("oak")), FName(NAME_None));
	TestEqual(TEXT("a static source has no part bones"),
		UAcAuthoredPropComponent::PartSocket(*Static, TEXT("Part01")), FName(NAME_None));
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
	Part->SetupAttachment(Animated, UAcAuthoredPropComponent::PartSocket(*Animated, TEXT("Part01")));
	Part->RegisterComponent();
	Animated->TickAnimation(0.5f, false);
	Animated->RefreshBoneTransforms();
	Part->UpdateComponentToWorld();
	TestTrue(TEXT("the attached part sits on the posed blade"), Part->GetComponentLocation().Equals(
		Placement.TransformPosition(BladeOffset), 0.01));

	TestNull(TEXT("a setup without a default loop keeps its static mesh"),
		UAcDefaultAnimatedSceneryComponent::CreateBound(*Domain, *Actor, 0x02000002, FVector3f::ZeroVector));

	Animated->DestroyComponent();
	Domain->ReconcileRuntimeSkeletalBindings();
	TestEqual(TEXT("stream-out releases the rig's pin"), Cache->Resident.FindChecked(Key).PinCount, uint32(0));
	return true;
}

#endif
