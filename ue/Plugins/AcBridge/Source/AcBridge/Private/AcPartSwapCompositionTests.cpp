#include "AcCharacterPresentationDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcObjectMirror.h"
#include "AcPaperDollPortrait.h"
#include "AcPartFollowerComponent.h"
#include "AcCharacterTextureRemaps.h"
#include "AcCreatureVariantTint.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcTeleportGate.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEmptyPartSwapCompositionTest,
	"Mattekar.RuntimeContent.PartSwaps.EmptyByDesign",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Issue #3262: retail removes a part by swapping it to a GfxObj that draws nothing (the null-part
// placeholder 0x010001EC). The base part must hide with no follower standing in, instead of the
// Setup's default part drawing where retail draws nothing.
bool FAcEmptyPartSwapCompositionTest::RunTest(const FString&)
{
	constexpr uint32 SetupId = 0x02000001;
	constexpr uint32 EmptyGfx = 0x01001646;   // a NoDrawableTriangles record in the synthetic fixture
	FAcRuntimeSkeletalMeshData Data;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcRuntimeSkeletalBone Bone;
		Bone.Name = Index == 0 ? FName(TEXT("Root")) : FName(*FString::Printf(TEXT("Part%02d"), Index - 1));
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
	if (!TestNotNull(*Error, Mesh.Get()))
	{
		return false;
	}

	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(NewObject<UAcRuntimeSkeletalCacheDomain>());
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Content(NewObject<UAcRuntimeContentCacheDomain>());
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	Content->InitializeStandalone();
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"),
		TEXT("fixtures"), TEXT("synthetic.accontent")));
	if (!TestTrue(TEXT("content cache configures the fixture archive"),
			Content->ConfigureArchive(Fixture, 64ull * 1024ull * 1024ull, Error)))
	{
		return false;
	}
	Domain->RuntimeSkeletalCache = Cache.Get();
	Domain->RuntimeContentCache = Content.Get();
	FAcRuntimeSkeletalSetupAssets Assets;
	Assets.Mesh = Mesh.Get();
	Assets.Skeleton = Skeleton;
	Assets.RefCount = 1;
	TSharedPtr<FAcRuntimeSkeletalCompose> Compose = MakeShared<FAcRuntimeSkeletalCompose>();
	Compose->PartScales = {FVector3f(1.0f), FVector3f(1.0f)};
	Assets.Compose = Compose;
	Cache->SetupAssets.Add(SetupId, MoveTemp(Assets));
	FAcRuntimeSkeletalResident Resident;
	Resident.SetupId = SetupId;
	Cache->Resident.Add(Cache->MakeKey(SetupId, Domain->RuntimeSkeletalMotionKey), MoveTemp(Resident));

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>();
	USkeletalMeshComponent* Component = Actor->GetSkeletalMeshComponent();
	Component->SetSkeletalMesh(Mesh.Get());
	Component->RefreshBoneTransforms();
	// What this frame draws, before the rig's next bone refresh: bone 2 is Part01.
	const auto DrawsPart01 = [Component]() { return Component->GetBoneVisibilityStates()[2] == BVS_Visible; };
	TestTrue(TEXT("the base part draws at first"), DrawsPart01());

	// A follower left on the part by an earlier, real swap must not outlive the empty one.
	UAcPartFollowerComponent* StaleFollower = NewObject<UAcPartFollowerComponent>(Actor);
	StaleFollower->SlotIndex = 1;
	StaleFollower->RegisterComponent();
	AcPartSwap Swap{};
	Swap.object_id = 1;
	Swap.part_index = 1;
	Swap.gfx_did = EmptyGfx;
	TestTrue(TEXT("an empty-by-design swap completes without waiting on a mesh"),
		Domain->ApplyPreviewComposition(Actor, SetupId, {Swap}, {}, {}, {}));
	TestTrue(TEXT("the removed part's base geometry is hidden"), Component->IsBoneHiddenByName(TEXT("Part01")));
	TestFalse(TEXT("and no longer draws this frame"), DrawsPart01());
	TestFalse(TEXT("an unswapped part stays visible"), Component->IsBoneHiddenByName(TEXT("Part00")));
	TestFalse(TEXT("no follower stands in for the removed part"), StaleFollower->IsRegistered());

	TestTrue(TEXT("composing without the swap succeeds"),
		Domain->ApplyPreviewComposition(Actor, SetupId, {}, {}, {}, {}));
	TestFalse(TEXT("dropping the swap shows the base part again"), Component->IsBoneHiddenByName(TEXT("Part01")));
	TestTrue(TEXT("and it draws this frame"), DrawsPart01());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPartTextureRemapCompositionTest,
	"Mattekar.RuntimeContent.PartSwaps.PartTextureRemaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPartTextureRemapCompositionTest::RunTest(const FString&)
{
	constexpr uint32 SetupId = 0x02000001;
	constexpr uint32 Source = 0x05000001;
	constexpr uint32 FirstTarget = 0x05000002;
	constexpr uint32 SecondTarget = 0x05000003;
	constexpr uint32 MotionKey = 0x03000001;
	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> SkeletalCache(NewObject<UAcRuntimeSkeletalCacheDomain>());
	ON_SCOPE_EXIT { SkeletalCache->Deinitialize(); };
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Content(NewObject<UAcRuntimeContentCacheDomain>());
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	Domain->RuntimeSkeletalCache = SkeletalCache.Get();
	Domain->RuntimeContentCache = Content.Get();
	Domain->RuntimeSkeletalMotionKey = MotionKey;
	UTexture2D* FirstTexture = UTexture2D::CreateTransient(1, 1);
	UTexture2D* SecondTexture = UTexture2D::CreateTransient(1, 1);
	Content->Resident.FindOrAdd(Content->MakeKey(FirstTarget, 0)).Textures.Add(FirstTexture);
	Content->Resident.FindOrAdd(Content->MakeKey(SecondTarget, 0)).Textures.Add(SecondTexture);

	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT("../tests/runtime_content/fixtures/synthetic-skeletal.accontent")));
	FString Error;
	if (!TestTrue(TEXT("configure the synthetic archive"), SkeletalCache->ConfigureArchive(Fixture, 64ull << 20, Error)) ||
		!TestTrue(TEXT("request the assembled rig"), SkeletalCache->RequestBoundSkeletalMesh(SetupId, MotionKey)))
	{
		return false;
	}
	SkeletalCache->StartQueuedWork();
	for (const TFuture<void>& Task : SkeletalCache->WorkerTasks)
	{
		Task.Wait();
	}
	SkeletalCache->DrainCompletions();
	USkeletalMesh* Mesh = SkeletalCache->FindBoundSkeletalMesh(SetupId, MotionKey);
	const FAcRuntimeSkeletalCompose* Compose = SkeletalCache->FindCompose(SetupId, MotionKey);
	if (!TestNotNull(TEXT("the runtime cache built the synthetic mesh"), Mesh) ||
		!TestTrue(TEXT("the assembler split a shared textured surface"), Compose && Compose->Slots.Num() == 2))
	{
		return false;
	}
	TestTrue(TEXT("legacy palette shifts still reach both sections"),
		Compose->SlotsForPalettes(false).FindRef(0).Num() == 2);
	TestTrue(TEXT("native palette shifts see only the owning part"),
		Compose->SlotsForPalettes(true).FindRef(0).Num() == 1);

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>();
	USkeletalMeshComponent* Component = Actor->GetSkeletalMeshComponent();
	Component->SetSkeletalMesh(Mesh);
	UMaterialInterface* DefaultSecond = Component->GetMaterial(1);
	TestNotNull(TEXT("the textured surface has a default MID"), Cast<UMaterialInstanceDynamic>(DefaultSecond));
	TestEqual(TEXT("independent slots share their default MID"), Component->GetMaterial(0), DefaultSecond);
	const auto BoundTexture = [Component](int32 Slot) -> UTexture*
	{
		const UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Component->GetMaterial(Slot));
		UTexture* Texture = nullptr;
		return Material && Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseColor")), Texture)
			? Texture : nullptr;
	};
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	Frame->header.override_count = 1;
	Frame->overrides[0].object_id = 1;
	Frame->overrides[0].old_tex = Source;
	Frame->overrides[0].new_tex = FirstTarget;
	const TArray<int32> LegacyIndices = {0};
	TArray<AcCore::FTextureMapChange> Remaps = {{0, Source, FirstTarget}, {1, Source, SecondTarget}};
	FAcActorMirrorState State;
	State.AppliedRuntimeKey = MotionKey;
	Domain->MaintainRuntimeRigComposition(State, Actor, SetupId,
		nullptr, &LegacyIndices, nullptr, Frame.Get(), {}, false, Remaps, false);
	TestEqual(TEXT("part zero binds its own target"), BoundTexture(0), static_cast<UTexture*>(FirstTexture));
	TestEqual(TEXT("part one binds its own target for the same source"),
		BoundTexture(1), static_cast<UTexture*>(SecondTexture));

	AcPaperDollPortrait::FComposition Portrait;
	TestTrue(TEXT("the preview collects the same part remaps"),
		AcPaperDollPortrait::CollectObjectComposition(*Frame, 1, Portrait, Remaps));
	const uint32 PreviousPortraitSignature = Portrait.Signature;
	Remaps[0].NewTextureId = SecondTarget;
	Remaps.Pop();
	const TMap<uint32, uint32> WornLegacyTargets = {{Source, FirstTarget}};
	const FAcCharacterTextureRemaps WornRemaps(&WornLegacyTargets, Remaps);
	TestEqual(TEXT("a worn part without a native match ignores the legacy target"), WornRemaps.FindTarget(1, Source), 0u);
	Domain->MaintainRuntimeRigComposition(State, Actor, SetupId,
		nullptr, &LegacyIndices, nullptr, Frame.Get(), {}, false, Remaps, false);
	TestEqual(TEXT("visible part remaps when the ObjDesc changes"), BoundTexture(0), static_cast<UTexture*>(SecondTexture));
	TestEqual(TEXT("removing a part's remap restores its original material"), Component->GetMaterial(1), DefaultSecond);
	TestTrue(TEXT("the updated preview collects the replacement"),
		AcPaperDollPortrait::CollectObjectComposition(*Frame, 1, Portrait, Remaps));
	TestNotEqual(TEXT("a part-only edit invalidates the preview dress"), Portrait.Signature, PreviousPortraitSignature);
	TestTrue(TEXT("the preview applies that dress"), Domain->ApplyPreviewComposition(Actor, SetupId, Portrait.PartSwaps,
		Portrait.TextureOverrides, Portrait.PaletteShifts, Portrait.Palettes, Portrait.PartTextureChanges));
	TestEqual(TEXT("preview uses the native target"), BoundTexture(0), static_cast<UTexture*>(SecondTexture));
	TestEqual(TEXT("preview leaves the other part original"), Component->GetMaterial(1), DefaultSecond);

	TestTrue(TEXT("legacy-only previews still apply their object-wide override"),
		Domain->ApplyPreviewComposition(Actor, SetupId, {}, Portrait.TextureOverrides, {}, {}));
	TestEqual(TEXT("legacy target still reaches both parts"), BoundTexture(1), static_cast<UTexture*>(FirstTexture));

	Frame->header.flags |= AC_FRAME_PALETTES_TRUNCATED;
	Frame->header.palette_count = 1;
	Frame->palettes[0].num_colors = 1;
	Frame->palettes[0].colors[0] = 0xFFD38442;
	Frame->header.pal_shift_count = 1;
	Frame->pal_shifts[0] = {1, 0, 0};
	const TArray<int32> ShiftIndices = {0};
	const TArray<uint32> PaletteHashes = {Frame->palettes[0].colors[0]};
	Domain->MaintainRuntimeRigComposition(State, Actor, SetupId,
		nullptr, &LegacyIndices, &ShiftIndices, Frame.Get(), PaletteHashes, false, Remaps, false);
	TestTrue(TEXT("retail waits for a complete palette measurement"), State.bRuntimeColorPending);
	Domain->MaintainRuntimeRigComposition(State, Actor, SetupId,
		nullptr, &LegacyIndices, &ShiftIndices, Frame.Get(), PaletteHashes, false, Remaps, true);
	const TSharedPtr<const FAcRuntimeSlotPalettes> Paint = State.RuntimeSlotPalettes;
	TestTrue(TEXT("native captures this creature's colour during a frame overflow"),
		Paint && Paint->Palettes.Num() == 1 && Paint->Palettes[0].Num() == 1 &&
		Paint->Palettes[0][0] == Frame->palettes[0].colors[0]);
	Frame->header.pal_shift_count = 0;
	Domain->MaintainRuntimeRigComposition(State, Actor, SetupId,
		nullptr, &LegacyIndices, nullptr, Frame.Get(), PaletteHashes, false, Remaps, true);
	TestTrue(TEXT("a missing palette during native overflow preserves the previous capture"),
		Paint && State.RuntimeSlotPalettes == Paint);
	Frame->header.flags &= ~AC_FRAME_PALETTES_TRUNCATED;
	Domain->MaintainRuntimeRigComposition(State, Actor, SetupId,
		nullptr, &LegacyIndices, nullptr, Frame.Get(), PaletteHashes, false, Remaps, true);
	TestTrue(TEXT("an untruncated native frame can remove the palette"),
		State.RuntimeSlotPalettes && State.RuntimeSlotPalettes->Palettes.IsEmpty());

	// #9240: a loading hold's spent allowance puts a changed character off, and a later tick composes it.
	TStrongObjectPtr<UAcTeleportGate> Gate(NewObject<UAcTeleportGate>());
	Gate->bHolding = true;
	Gate->bPortalActive = true;
	Domain->TeleportGate = Gate.Get();
	const TArray<AcCore::FTextureMapChange> Changed = {{0, Source, FirstTarget}};
	const auto ComposeChanged = [&]()
	{
		return Domain->MaintainRuntimeRigComposition(State, Actor, SetupId,
			nullptr, &LegacyIndices, nullptr, Frame.Get(), PaletteHashes, false, Changed, true);
	};
	UTexture* const Before = BoundTexture(0);
	Domain->HoldComposeSpentSeconds = 10.0;
	TestFalse(TEXT("a spent allowance reports the character waiting"), ComposeChanged());
	TestEqual(TEXT("a waiting character keeps its look"), BoundTexture(0), Before);
	Domain->HoldComposeSpentSeconds = 0.0;
	TestTrue(TEXT("the next tick composes it"), ComposeChanged());
	TestEqual(TEXT("the late composition is the changed one"), BoundTexture(0), static_cast<UTexture*>(FirstTexture));
	TestTrue(TEXT("composing counts against the allowance"), Domain->HoldComposeSpentSeconds > 0.0);
	Domain->HoldComposeSpentSeconds = 10.0;
	TestTrue(TEXT("a settled character never waits"), ComposeChanged());
	const uint32 SettledSignature = State.AppliedRuntimeComposeSig.Get(0);
	Gate->bRevealing = true;
	TestTrue(TEXT("a reveal composes a late change whatever was spent"), Domain->MaintainRuntimeRigComposition(State, Actor,
		SetupId, nullptr, &LegacyIndices, nullptr, Frame.Get(), PaletteHashes, false, {}, true));
	TestTrue(TEXT("the late change is composed at the reveal"), State.AppliedRuntimeComposeSig.IsSet() &&
		State.AppliedRuntimeComposeSig.GetValue() != SettledSignature);
	return true;
}

#endif
