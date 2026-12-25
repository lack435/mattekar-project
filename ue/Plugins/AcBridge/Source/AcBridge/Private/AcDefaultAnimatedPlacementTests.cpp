#if WITH_DEV_AUTOMATION_TESTS

#include "AcAuthoredPropComponent.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcCharacterPresentationDomain.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSeasonDomain.h"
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
#include "Engine/StaticMesh.h"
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
	Static->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, 3.5f); // an interior cell's ambient glow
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
		Data.IsValidIndex(AcPrimitiveDataSlots::InteriorAmbient) && FMath::IsNearlyEqual(Data[AcPrimitiveDataSlots::InteriorAmbient], 3.5f));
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

	// Reuse the bound rig and its attached part as a loaded silk panel. The static
	// parent owns the query even though the animated source is the one being dressed.
	UAcAuthoredPropComponent* Silk = NewObject<UAcAuthoredPropComponent>(Actor);
	Silk->Source = Animated;
	Silk->Identity = 0x02000CCA;
	Silk->bLoadAttempted = true;
	Silk->Parts.Add(Part);
	Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	AcUtil::OptOutOfCameraCollision(*Part);
	Static->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	Silk->Present(0.f, true, false);
	Silk->Present(0.f, true, false);
	TestTrue(TEXT("The silk panel replaces the loop"), Part->IsVisible() && !Animated->IsVisible());
	TestEqual(TEXT("Silk releases its hidden parent"), Static->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
	TestFalse(TEXT("The hidden rig is not a camera proxy"), AcUtil::IsHiddenCameraBody(*Animated));
	Silk->Present(0.f, false, false);
	TestTrue(TEXT("Classic restores the loop"), Animated->IsVisible() && !Part->IsVisible());
	TestEqual(TEXT("Classic restores the parent blocker"), Static->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	TestEqual(TEXT("Classic leaves the rig alone"), Animated->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
	Static->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	Silk->Present(0.f, true, false);
	Silk->Present(0.f, false, false);
	TestEqual(TEXT("Classic preserves an earlier opt-out"), Static->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
	Static->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);

	TestNull(TEXT("a setup without a default loop keeps its static mesh"),
		UAcDefaultAnimatedSceneryComponent::CreateBound(*Domain, *Actor, 0x02000002, FVector3f::ZeroVector));

	// A single-part floating stone follows the live hub, leaving the placement
	// and its camera collision alone. Original art keeps the visible rig.
	UStaticMesh* Stone = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/LichenPillars/SM_LichenLow.SM_LichenLow"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (TestNotNull(TEXT("authored stone"), Stone) && TestNotNull(TEXT("native stand-in"), Cube))
	{
		TestNull(TEXT("other loops keep their rig"), Animated->AttachFloatingStone(*Stone, SetupId));
		TestNull(TEXT("native stones keep their rig"), Animated->AttachFloatingStone(*Cube, 0x020015D9));
		TestTrue(TEXT("fallback still draws"), Animated->IsVisible());
		UStaticMeshComponent* Visual = Animated->AttachFloatingStone(*Stone, 0x020015D9);
		if (TestNotNull(TEXT("the floating stone replaces the rig visual"), Visual))
		{
			Visual->RegisterComponent();
			TestTrue(TEXT("one stone draws"), Visual->IsVisible() && !Animated->IsVisible() && !Static->IsVisible());
			TestTrue(TEXT("the authored stone rides the posed hub"),
				Visual->GetAttachParent() == Animated && Visual->GetAttachSocketName() == FName(TEXT("Part00")));
			TestEqual(TEXT("no second collision"), Visual->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			Visual->DestroyComponent();
		}
	}

	Animated->DestroyComponent();
	Domain->ReconcileRuntimeSkeletalBindings();
	TestEqual(TEXT("stream-out releases the rig's pin"), Cache->Resident.FindChecked(Key).PinCount, uint32(0));
	return true;
}

static USkeletalMesh* BuildAnimatedSceneryFixtureMesh(float MinZCm, FString& OutError)
{
	FAcRuntimeSkeletalMeshData MeshData;
	FAcRuntimeSkeletalBone Root;
	Root.Name = TEXT("Root");
	MeshData.Bones.Add(Root);
	FAcRuntimeSkeletalBone Wing;
	Wing.Name = TEXT("Part00");
	Wing.ParentIndex = 0;
	Wing.Pose = FTransform(FVector(0.0, -560.0, MinZCm));
	MeshData.Bones.Add(Wing);
	for (const FVector3f& Position : {
		FVector3f(0.0f, -560.0f, MinZCm),
		FVector3f(25.0f, -560.0f, MinZCm + 10.0f),
		FVector3f(0.0f, -535.0f, MinZCm + 15.0f)})
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = Position;
		MeshData.Vertices.Add(Vertex);
	}
	MeshData.Indices = {0, 1, 2};
	USkeleton* Skeleton = nullptr;
	return FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, OutError);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAirborneSceneryWinterHideTest,
	"Mattekar.WorldStream.AirborneSceneryWinterHide",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Issue #8466: airborne ambient orbiters hide as the presented Winter weight rises, pay no draw or
// tick/pose cost while hidden, return when Winter fades, and leave Classic / Original View alone.
bool FAcAirborneSceneryWinterHideTest::RunTest(const FString& Parameters)
{
	FString Error;
	TStrongObjectPtr<USkeletalMesh> BirdMesh(BuildAnimatedSceneryFixtureMesh(41.2f, Error));
	TStrongObjectPtr<USkeletalMesh> CrawlerMesh(BuildAnimatedSceneryFixtureMesh(1.5f, Error));
	TStrongObjectPtr<USkeletalMesh> BannerMesh(BuildAnimatedSceneryFixtureMesh(154.0f, Error));
	if (!TestNotNull(TEXT("airborne fixture builds"), BirdMesh.Get()) ||
		!TestNotNull(TEXT("ground crawler fixture builds"), CrawlerMesh.Get()) ||
		!TestNotNull(TEXT("grounded banner fixture builds"), BannerMesh.Get()))
	{
		AddError(Error);
		return false;
	}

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
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};

	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();

	const FVector OrbitOmega(0.0, 0.0, 0.8);
	UAcDefaultAnimatedSceneryComponent* Bird = NewObject<UAcDefaultAnimatedSceneryComponent>(Actor);
	Bird->SetSkeletalMeshAsset(BirdMesh.Get());
	Bird->SetStaticAngularVelocityForTesting(OrbitOmega);

	UAcDefaultAnimatedSceneryComponent* Crawler = NewObject<UAcDefaultAnimatedSceneryComponent>(Actor);
	Crawler->SetSkeletalMeshAsset(CrawlerMesh.Get());
	Crawler->SetStaticAngularVelocityForTesting(FVector(0.0, 0.0, -0.28));

	UAcDefaultAnimatedSceneryComponent* Banner = NewObject<UAcDefaultAnimatedSceneryComponent>(Actor);
	Banner->SetSkeletalMeshAsset(BannerMesh.Get());

	TestTrue(TEXT("elevated SetOmega orbiter is classified airborne"), Bird->IsAirborneOrbiter());
	TestFalse(TEXT("ground-level SetOmega crawler is not airborne"), Crawler->IsAirborneOrbiter());
	TestFalse(TEXT("non-orbiting elevated prop is not airborne"), Banner->IsAirborneOrbiter());

	const float GateA = UAcDefaultAnimatedSceneryComponent::ComputeWinterHideThreshold(1u);
	const float GateB = UAcDefaultAnimatedSceneryComponent::ComputeWinterHideThreshold(2u);
	TestTrue(TEXT("per-instance hide thresholds lie inside (0, 1)"),
		GateA >= 0.05f && GateA <= 0.95f && GateB >= 0.05f && GateB <= 0.95f);
	TestNotEqual(TEXT("distinct placements get distinct ease thresholds"), GateA, GateB);

	Bird->SetupAttachment(Root);
	Bird->ConfigureWinterHide(0.5f, 0.0f);
	Bird->RegisterComponent();
	TestTrue(TEXT("bird starts visible in Default"), Bird->IsVisible());
	TestFalse(TEXT("bird is not winter-hidden in Default"), Bird->IsWinterHidden());
	TestTrue(TEXT("bird starts ticking in Default"), Bird->IsComponentTickEnabled());

	Bird->ApplyWinterWeight(0.25f);
	TestTrue(TEXT("bird stays visible below its threshold"), Bird->IsVisible());
	Bird->ApplyWinterWeight(0.5f);
	TestFalse(TEXT("bird hides once Winter weight reaches its threshold"), Bird->IsVisible());
	TestTrue(TEXT("bird records winter-hidden state"), Bird->IsWinterHidden());
	TestFalse(TEXT("hidden bird disables its tick"), Bird->IsComponentTickEnabled());
	TestFalse(TEXT("hidden bird is never considered recently drawn"), Bird->WasDrawnRecently());

	// Even if a caller requests ticking while hidden, TickComponent refuses and does not spin.
	const FQuat RotationBefore = Bird->GetComponentQuat();
	Bird->SetPoseNeededByLights(true);
	TestFalse(TEXT("light pose request does not wake a winter-hidden bird"), Bird->IsComponentTickEnabled());
	Bird->SetComponentTickEnabled(true);
	Bird->TickComponent(0.1f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("TickComponent immediately re-disables a winter-hidden bird"), Bird->IsComponentTickEnabled());
	TestTrue(TEXT("hidden bird does not spin"), Bird->GetComponentQuat().Equals(RotationBefore));

	Bird->ApplyWinterWeight(0.0f);
	TestTrue(TEXT("bird returns when Winter fades"), Bird->IsVisible());
	TestFalse(TEXT("winter-hidden state clears when Winter fades"), Bird->IsWinterHidden());
	TestTrue(TEXT("returning bird re-enables tick"), Bird->IsComponentTickEnabled());

	// Streaming into a landblock already in Winter must register hidden and non-ticking from frame 0.
	UAcDefaultAnimatedSceneryComponent* LateBird = NewObject<UAcDefaultAnimatedSceneryComponent>(Actor);
	LateBird->SetSkeletalMeshAsset(BirdMesh.Get());
	LateBird->SetStaticAngularVelocityForTesting(OrbitOmega);
	LateBird->SetupAttachment(Root);
	LateBird->ConfigureWinterHide(0.5f, 1.0f);
	LateBird->RegisterComponent();
	TestFalse(TEXT("bird streamed during Winter registers hidden"), LateBird->IsVisible());
	TestTrue(TEXT("bird streamed during Winter registers winter-hidden"), LateBird->IsWinterHidden());
	TestFalse(TEXT("bird streamed during Winter never starts ticking"), LateBird->IsComponentTickEnabled());
	LateBird->ApplyWinterWeight(0.0f);
	TestTrue(TEXT("late bird appears when Winter ends"), LateBird->IsVisible());

	// #8621: a placement with retail collision never opts into the winter hide, at any weight.
	for (const bool bCollides : {false, true})
	{
		UAcDefaultAnimatedSceneryComponent* Placed = NewObject<UAcDefaultAnimatedSceneryComponent>(Actor);
		Placed->SetSkeletalMeshAsset(BirdMesh.Get());
		Placed->SetStaticAngularVelocityForTesting(OrbitOmega);
		Placed->SetupAttachment(Root);
		Placed->ConfigureWinterHideForPlacement(0x1FB8u, 0x02000493u, 7u, FVector::ZeroVector, 1.0f, bCollides);
		Placed->RegisterComponent();
		Placed->ApplyWinterWeight(1.0f);
		TestEqual(bCollides ? TEXT("a colliding orbiter stays drawn in full Winter")
			: TEXT("a collision-free orbiter still hides in full Winter"), Placed->IsVisible(), bCollides);
		TestEqual(TEXT("only a collision-free orbiter opts into the winter hide"),
			Placed->IsWinterHideEnabled(), !bCollides);
	}

	// Season presentation gate: follows presented Winter weight only in Remastered, never Classic or Original View.
	TStrongObjectPtr<UAcSeasonDomain> Season(NewObject<UAcSeasonDomain>());
	FAcSeasonInputs Inputs;
	Inputs.bAvailable = true;
	Inputs.bRemasteredWorldArt = true;
	Inputs.bOriginalView = false;
	Inputs.Setting = EAcSeason::Winter;
	Season->PublishInputsForTesting(Inputs);
	TestEqual(TEXT("Remastered Winter presents full weight"),
		UAcDefaultAnimatedSceneryComponent::ResolveWinterWeight(Season.Get()), 1.0f);

	Inputs.Setting = EAcSeason::Spring;
	Season->PublishInputsForTesting(Inputs);
	TestEqual(TEXT("Remastered Spring presents zero winter weight"),
		UAcDefaultAnimatedSceneryComponent::ResolveWinterWeight(Season.Get()), 0.0f);

	Inputs.Setting = EAcSeason::Autumn;
	Season->PublishInputsForTesting(Inputs);
	TestEqual(TEXT("Remastered Autumn presents zero winter weight"),
		UAcDefaultAnimatedSceneryComponent::ResolveWinterWeight(Season.Get()), 0.0f);

	Inputs.Setting = EAcSeason::Winter;
	Inputs.ForceWinter = -1;
	Inputs.bRemasteredWorldArt = false;
	Season->PublishInputsForTesting(Inputs);
	TestEqual(TEXT("Classic never hides airborne scenery when Winter is scheduled"),
		UAcDefaultAnimatedSceneryComponent::ResolveWinterWeight(Season.Get()), 0.0f);

	Inputs.ForceWinter = 1;
	Inputs.bOriginalView = true;
	Season->PublishInputsForTesting(Inputs);
	TestEqual(TEXT("Original View never hides airborne scenery even if ForceWinter is set"),
		UAcDefaultAnimatedSceneryComponent::ResolveWinterWeight(Season.Get()), 0.0f);

	Inputs.bOriginalView = false;
	Season->PublishInputsForTesting(Inputs);
	TestEqual(TEXT("ForceWinter lookdev override presents Winter weight"),
		UAcDefaultAnimatedSceneryComponent::ResolveWinterWeight(Season.Get()), 1.0f);

	return true;
}

#endif
