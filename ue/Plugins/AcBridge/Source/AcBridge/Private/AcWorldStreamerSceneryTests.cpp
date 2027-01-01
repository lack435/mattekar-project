#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcDungeonAmbientChannels.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "MattekarRenditionSubsystem.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "UObject/Package.h"
#include "Util/AcConsoleVariableOverride.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSceneryLumenPolicyTest,
	"Mattekar.Streaming.WorldStreamer.SceneryLumenPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneryLumenPolicyTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("world"), World) || !TestNotNull(TEXT("mesh"), Cube))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	Cube->WaitForPendingInitOrStreaming();

	for (const int32 GpuInstancing : { 1, 0 })
	{
		const FString Label = GpuInstancing != 0 ? TEXT("GPU ISM") : TEXT("HISM");
		FAcConsoleVariableOverride Mode;
		if (!TestTrue(*FString::Printf(TEXT("%s applies ac.Foliage.GpuInstancing"), *Label),
			Mode.Apply(TEXT("ac.Foliage.GpuInstancing"), FString::FromInt(GpuInstancing))))
		{
			return false;
		}
		ON_SCOPE_EXIT { Mode.Restore(); };
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->SetMobility(EComponentMobility::Static);
		Root->RegisterComponent();

		UInstancedStaticMeshComponent* Component =
			AcWorldStreamerPrivate::CreateSceneryInstancedComponent(
				*Actor, *Root, *Cube, 0x020003EE, 4, 0x020003EEull);
		if (!TestNotNull(*FString::Printf(TEXT("%s creates component"), *Label), Component))
		{
			Actor->Destroy();
			return false;
		}
		const bool bIsHierarchical = Component->IsA<UHierarchicalInstancedStaticMeshComponent>();
		TestEqual(*FString::Printf(TEXT("%s component type matches mode"), *Label),
			bIsHierarchical, GpuInstancing == 0);
		Component->bCastShadowAsTwoSided = true;
		Component->AddInstance(FTransform::Identity, false);
		if (UHierarchicalInstancedStaticMeshComponent* Hierarchical =
			Cast<UHierarchicalInstancedStaticMeshComponent>(Component))
		{
			Hierarchical->BuildTreeIfOutdated(/*Async=*/false, /*ForceUpdate=*/true);
		}
		Component->RegisterComponent();

		TestFalse(*FString::Printf(TEXT("%s leaves distance field"), *Label),
			Component->bAffectDistanceFieldLighting);
		TestFalse(*FString::Printf(TEXT("%s leaves Lumen scene"), *Label),
			Component->bAffectDynamicIndirectLighting);
		TestTrue(*FString::Printf(TEXT("%s keeps direct shadows"), *Label),
			Component->CastShadow && Component->bCastShadowAsTwoSided);
		// UActorComponent::ExecuteRegisterEvents skips render-state creation under -nullrhi.
		if (FApp::CanEverRender())
		{
			World->SendAllEndOfFrameUpdates();
			FlushRenderingCommands();
			const FPrimitiveSceneProxy* Proxy = Component->GetSceneProxy();
			if (TestNotNull(*FString::Printf(TEXT("%s creates a scene proxy"), *Label), Proxy))
			{
				TestFalse(*FString::Printf(TEXT("%s proxy is excluded from Lumen"), *Label),
					Proxy->IsVisibleInLumenScene());
				TestFalse(*FString::Printf(TEXT("%s proxy leaves distance field"), *Label),
					Proxy->AffectsDistanceFieldLighting());
				TestFalse(*FString::Printf(TEXT("%s proxy leaves dynamic indirect lighting"), *Label),
					Proxy->AffectsDynamicIndirectLighting());
			}
		}
		Actor->Destroy();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSceneryAmbientReceiverTest,
	"Mattekar.Streaming.WorldStreamer.SceneryAmbientReceiver",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneryAmbientReceiverTest::RunTest(const FString&)
{
	// The boulder the night-ambient bug was reported on (setup 0x020005C9's Remastered model).
	UStaticMesh* Boulder = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9/SM_Boulder.SM_Boulder"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("authored boulder"), Boulder) || !TestNotNull(TEXT("non-authored mesh"), Cube))
	{
		return false;
	}
	AActor* Actor = NewObject<AActor>(GetTransientPackage());
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	const auto ReceiverOf = [&](UStaticMesh& Mesh)
	{
		const UInstancedStaticMeshComponent* Component =
			AcWorldStreamerPrivate::CreateSceneryInstancedComponent(*Actor, *Root, Mesh, 0x020005C9, 1, 0x020005C9ull);
		return AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Component->LightingChannels));
	};
	TestTrue(TEXT("authored scenery takes the prop ambient"),
		ReceiverOf(*Boulder) == AcDungeonAmbientChannels::EReceiver::Prop);
	TestTrue(TEXT("a retail-derived mesh keeps the native ambient"),
		ReceiverOf(*Cube) == AcDungeonAmbientChannels::EReceiver::Native);
	using AcWorldStreamerPrivate::EStaticPlace;
	// A landblock or cell static placed whole (the Holtburg menhirs were left on the native share).
	const auto StaticReceiverOf = [&](UStaticMesh& Mesh, uint32 ModelId = 0, EStaticPlace Place = EStaticPlace::Outdoors)
	{
		UStaticMeshComponent* Placed = NewObject<UStaticMeshComponent>(Actor);
		Placed->SetStaticMesh(&Mesh);
		AcWorldStreamerPrivate::SelectStaticAmbient(Mesh, ModelId, *Placed, *Placed, Place);
		return AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Placed->LightingChannels));
	};
	TestTrue(TEXT("an authored static takes the prop ambient"),
		StaticReceiverOf(*Boulder) == AcDungeonAmbientChannels::EReceiver::Prop);
	TestTrue(TEXT("a retail-derived static keeps the native ambient"),
		StaticReceiverOf(*Cube) == AcDungeonAmbientChannels::EReceiver::Native);
	FAcConsoleVariableOverride WallArt;
	ON_SCOPE_EXIT { WallArt.Restore(); };
	if (TestTrue(TEXT("applies ac.WallArtAmbient"), WallArt.Apply(TEXT("ac.WallArtAmbient"), TEXT("0"))))
	{
		TestTrue(TEXT("a mural takes the prop ambient while the wall art list is off"),
			StaticReceiverOf(*Boulder, 0x020011FD) == AcDungeonAmbientChannels::EReceiver::Prop);
		WallArt.Set(TEXT("1"));
		TestTrue(TEXT("a listed mural is lit as the wall it is painted on"),
			StaticReceiverOf(*Boulder, 0x020011FD) == AcDungeonAmbientChannels::EReceiver::Architecture);
		TestTrue(TEXT("the Lugian painting takes the native ambient"),
			StaticReceiverOf(*Boulder, 0x02000A22) == AcDungeonAmbientChannels::EReceiver::Native);
		TestTrue(TEXT("a mural's Classic art keeps the native ambient"),
			StaticReceiverOf(*Cube, 0x020011FD) == AcDungeonAmbientChannels::EReceiver::Native);
		TestTrue(TEXT("an unlisted authored static keeps the prop ambient"),
			StaticReceiverOf(*Boulder, 0x020005C9) == AcDungeonAmbientChannels::EReceiver::Prop);
	}
	// A crest banner in the open takes its own share, from the native set; the same cloth in a room is a prop.
	FAcConsoleVariableOverride BannerShare;
	FAcConsoleVariableOverride LumenIndirect;
	ON_SCOPE_EXIT { LumenIndirect.Restore(); BannerShare.Restore(); };
	if (TestTrue(TEXT("applies ac.OutdoorBannerAmbientScale"), BannerShare.Apply(TEXT("ac.OutdoorBannerAmbientScale"), TEXT("0.6"))) &&
		TestTrue(TEXT("applies r.Lumen.DiffuseIndirect.Allow"), LumenIndirect.Apply(TEXT("r.Lumen.DiffuseIndirect.Allow"), TEXT("1"))))
	{
		constexpr uint32 Bull = 0x02001259;
		TestTrue(TEXT("a crest banner in the open starts from the native ambient"),
			StaticReceiverOf(*Boulder, Bull) == AcDungeonAmbientChannels::EReceiver::Native);
		TestTrue(TEXT("a crest banner in a room takes the prop ambient"),
			StaticReceiverOf(*Boulder, Bull, EStaticPlace::Room) == AcDungeonAmbientChannels::EReceiver::Prop);
		TestTrue(TEXT("a crest banner in a dungeon takes the prop ambient"),
			StaticReceiverOf(*Boulder, Bull, EStaticPlace::DungeonCell) == AcDungeonAmbientChannels::EReceiver::Prop);
		// Its cloth moves in the plants' wind, and they are lit as props.
		if (UStaticMesh* Flag = LoadObject<UStaticMesh>(nullptr, TEXT(
			"/Game/Mattekar/Rendition/WorldArt/RailFurnishings/wind-sanamar/StaticMeshes/wind-sanamar.wind-sanamar"));
			TestNotNull(TEXT("the Sanamar banner"), Flag))
		{
			UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
			Streamer->Assets = NewObject<UAcAssetLibrary>(Streamer);
			UStaticMeshComponent* Placed = NewObject<UStaticMeshComponent>(Actor);
			Placed->SetStaticMesh(Flag);
			AcWorldStreamerPrivate::SelectStaticAmbient(*Flag, 0x02001298, *Placed, *Placed, EStaticPlace::Outdoors);
			Streamer->ApplySurfaceWeatherMaterials(Placed, 0x32D9);
			TestTrue(TEXT("a banner that moves in the wind keeps the native ambient"),
				AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Placed->LightingChannels)) ==
				AcDungeonAmbientChannels::EReceiver::Native);
		}
		LumenIndirect.Set(TEXT("0"));
		TestTrue(TEXT("a crest banner is a prop where Lumen shares out no ambient"),
			StaticReceiverOf(*Boulder, Bull) == AcDungeonAmbientChannels::EReceiver::Prop);
		LumenIndirect.Set(TEXT("1"));
		BannerShare.Set(TEXT("-1"));
		TestTrue(TEXT("a crest banner is a prop while its share is off"),
			StaticReceiverOf(*Boulder, Bull) == AcDungeonAmbientChannels::EReceiver::Prop);
	}
	// A landblock placement standing in a dungeon cell keeps the dungeon's policy, as a cell's own statics do.
	UStaticMeshComponent* Underground = NewObject<UStaticMeshComponent>(Actor);
	AcWorldStreamerPrivate::SelectStaticAmbient(*Cube, 0, *Underground, *Underground, EStaticPlace::DungeonCell);
	TestTrue(TEXT("a static in a dungeon cell is marked as one"), AcDungeonAmbientChannels::IsInDungeonCell(*Underground));
	// Regional scenery and biome ground cover (#8872): authored art takes the prop share, retail art keeps native.
	const auto DressingReceiverOf = [&](UStaticMesh& Mesh)
	{
		UInstancedStaticMeshComponent* Dressing = NewObject<UInstancedStaticMeshComponent>(Actor);
		Dressing->SetStaticMesh(&Mesh);
		AcDungeonAmbientChannels::SelectPropIfAuthored(*Dressing, Mesh);
		return AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Dressing->LightingChannels));
	};
	TestTrue(TEXT("authored set dressing takes the prop ambient"),
		DressingReceiverOf(*Boulder) == AcDungeonAmbientChannels::EReceiver::Prop);
	TestTrue(TEXT("retail-derived set dressing keeps the native ambient"),
		DressingReceiverOf(*Cube) == AcDungeonAmbientChannels::EReceiver::Native);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSceneryStableVariationTest,
	"Mattekar.Streaming.WorldStreamer.SceneryStableVariation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #8586: PerInstanceRandom (an Autumn wetland crown's whole turn) must follow the batch, not the component's
// spawn-numbered object path. Stream the same batch twice in a different order, beside other components.
bool FAcSceneryStableVariationTest::RunTest(const FString&)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("mesh"), Cube))
	{
		return false;
	}
	const auto Create = [Cube](uint64 Key)
	{
		AActor* Actor = NewObject<AActor>(GetTransientPackage());
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		return AcWorldStreamerPrivate::CreateSceneryInstancedComponent(*Actor, *Root, *Cube, 0x020003EF, 8, Key);
	};
	const uint64 Sawato = (1ull << 63) | (0xC95Cull << 32) | 0x020003EF;
	const UInstancedStaticMeshComponent* First = Create(Sawato);
	Create(Sawato ^ (1ull << 32));
	Create(Sawato | (1ull << 62));
	const UInstancedStaticMeshComponent* Again = Create(Sawato);
	const UInstancedStaticMeshComponent* Neighbour = Create(Sawato ^ (1ull << 40));
	TestNotEqual(TEXT("the two copies have different object paths"), First->GetPathName(), Again->GetPathName());
	TestNotEqual(TEXT("the batch takes a seed of its own"), First->InstancingRandomSeed, 0);
	TestEqual(TEXT("the same batch takes the same seed"), Again->InstancingRandomSeed, First->InstancingRandomSeed);
	TestNotEqual(TEXT("the neighbouring landblock's batch varies on its own"),
		Neighbour->InstancingRandomSeed, First->InstancingRandomSeed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcStandaloneWoodlandWinterTest,
	"Mattekar.Streaming.WorldStreamer.StandaloneWoodlandWinter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStandaloneWoodlandWinterTest::RunTest(const FString&)
{
	FAcScenePlacement Placement{};
	const auto SampleRoot = [](const FVector& Root) { return Root.X < 24.0 ? 0.8f : 0.0f; };
	for (const uint32 ModelId : {0x02000240u, 0x02001C31u})
	{
		Placement.ModelId = ModelId;
		Placement.AcPos = FVector(23.9, 5.0, 0.0);
		TestEqual(TEXT("Snowy root sheds even with a sheltered bounds centre"),
			AcWorldStreamerPrivate::StandaloneWinterCover(Placement, 0.0f, SampleRoot), 0.8f);
		Placement.AcPos.X = 24.1;
		TestEqual(TEXT("Sheltered root stays leafy despite exposed bounds"),
			AcWorldStreamerPrivate::StandaloneWinterCover(Placement, 1.0f, SampleRoot), 0.0f);
	}
	Placement.ModelId = 0x02000246u;
	TestEqual(TEXT("Other standalones keep their placement sample"),
		AcWorldStreamerPrivate::StandaloneWinterCover(Placement, 0.5f, SampleRoot), 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSceneryWinterBroadleafSplitTest,
	"Mattekar.Streaming.WorldStreamer.SceneryWinterBroadleafSplit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneryWinterBroadleafSplitTest::RunTest(const FString&)
{
	const auto MakePlacement = [](uint32 ModelId, uint32 PlacementId, double X)
	{
		FAcScenePlacement Placement;
		Placement.ModelId = ModelId;
		Placement.PlacementId = PlacementId;
		Placement.AcPos = FVector(X, 0.0, 0.0);
		return Placement;
	};
	constexpr uint32 BroadleafModel = 0x02000246;
	constexpr uint32 ConiferModel = 0x02000256;

	// Mixed broadleaf model splits into bare-eligible (>= 0.16) and leafy-only (< 0.16) batches;
	// mixed conifer stays one batch.
	TArray<FAcScenePlacement> Placements = {
		MakePlacement(BroadleafModel, 1, 10.0),
		MakePlacement(BroadleafModel, 2, 20.0),
		MakePlacement(BroadleafModel, 3, 80.0),
		MakePlacement(ConiferModel, 4, 10.0),
		MakePlacement(ConiferModel, 5, 80.0),
	};
	TArray<AcWorldStreamerPrivate::FSceneryBatchGroup> Groups;
	AcWorldStreamerPrivate::BuildSceneryBatchGroups(Placements, {},
		[](uint32 ModelId) { return ModelId == BroadleafModel; },
		[](uint32, const FVector& Pos) { return Pos.X < 50.0 ? 0.8f : 0.05f; },
		[](uint32, const FVector&) { return false; }, Groups);

	if (!TestEqual(TEXT("Broadleaf splits into two groups while conifer stays one"), Groups.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("First broadleaf batch is bare-eligible"), Groups[0].ModelId, BroadleafModel);
	TestFalse(TEXT("First broadleaf batch keeps primary group key"), Groups[0].bLeafySplitBatch);
	TestEqual(TEXT("Bare-eligible batch holds the two snowy placements"), Groups[0].Placements.Num(), 2);
	TestEqual(TEXT("Bare-eligible stable count"), Groups[0].StablePlacementCount, 2u);

	TestEqual(TEXT("Second broadleaf batch is leafy-only"), Groups[1].ModelId, BroadleafModel);
	TestTrue(TEXT("Second broadleaf batch carries split group flag"), Groups[1].bLeafySplitBatch);
	TestEqual(TEXT("Leafy-only batch holds the sheltered placement"), Groups[1].Placements.Num(), 1);
	TestEqual(TEXT("Leafy-only stable count"), Groups[1].StablePlacementCount, 1u);

	TestEqual(TEXT("Conifer stays combined"), Groups[2].ModelId, ConiferModel);
	TestFalse(TEXT("Conifer has no split flag"), Groups[2].bLeafySplitBatch);
	TestEqual(TEXT("Conifer retains both placements"), Groups[2].Placements.Num(), 2);

	// The readiness pass selected the retail rig for only the conifer. A model with
	// authored motion must still follow the ordinary static batching rules.
	TSet<uint32> AnimatedModels;
	AnimatedModels.Add(ConiferModel);
	AcWorldStreamerPrivate::BuildSceneryBatchGroups(Placements, AnimatedModels,
		[](uint32) { return false; },
		[](uint32, const FVector&) { return 0.0f; },
		[](uint32, const FVector&) { return false; }, Groups);
	if (!TestEqual(TEXT("One static and one rig group"), Groups.Num(), 2))
	{
		return false;
	}
	TestFalse(TEXT("Mesh-owned motion stays static"), Groups[0].bDefaultAnimated);
	TestTrue(TEXT("Only the selected group gets a retail rig"), Groups[1].bDefaultAnimated);

	// Homogeneous snowy broadleaf does not split.
	TArray<FAcScenePlacement> Homogeneous = {
		MakePlacement(BroadleafModel, 1, 10.0),
		MakePlacement(BroadleafModel, 2, 20.0),
	};
	AcWorldStreamerPrivate::BuildSceneryBatchGroups(Homogeneous, {},
		[](uint32 ModelId) { return ModelId == BroadleafModel; },
		[](uint32, const FVector&) { return 0.9f; },
		[](uint32, const FVector&) { return false; }, Groups);
	TestEqual(TEXT("Homogeneous broadleaf stays one batch"), Groups.Num(), 1);
	TestFalse(TEXT("Homogeneous broadleaf has no split flag"), Groups[0].bLeafySplitBatch);

	// #8578: oasis broadleaves in a sheltered block take their own batch (the Autumn crown is per component); the
	// rest split as before. A conifer is never asked.
	TArray<FAcScenePlacement> Sheltered = {
		MakePlacement(BroadleafModel, 1, 10.0),
		MakePlacement(BroadleafModel, 2, 120.0),
		MakePlacement(BroadleafModel, 3, 20.0),
		MakePlacement(BroadleafModel, 4, 80.0),
		MakePlacement(ConiferModel, 5, 120.0),
	};
	AcWorldStreamerPrivate::BuildSceneryBatchGroups(Sheltered, {},
		[](uint32 ModelId) { return ModelId == BroadleafModel; },
		[](uint32, const FVector& Pos) { return Pos.X < 50.0 ? 0.8f : 0.05f; },
		[this, Broadleaf = BroadleafModel](uint32 ModelId, const FVector& Pos)
		{
			TestEqual(TEXT("Only the broadleaf is asked about an oasis"), ModelId, Broadleaf);
			return Pos.X > 100.0;
		}, Groups);
	if (!TestEqual(TEXT("Oasis, bare-eligible, leafy-only and conifer batches"), Groups.Num(), 4))
	{
		return false;
	}
	// The streamer names the oasis batch by its first placement, so it must hold only the oasis tree.
	TestEqual(TEXT("The oasis batch holds only the oasis tree"), Groups[0].Placements.Num(), 1);
	TestEqual(TEXT("The oasis batch is the oasis tree's"), Groups[0].Placements[0].PlacementId, 2u);
	TestFalse(TEXT("The oasis batch keeps the primary split flag"), Groups[0].bLeafySplitBatch);
	TestEqual(TEXT("The bare-eligible batch keeps its two snowy trees"), Groups[1].Placements.Num(), 2);
	TestFalse(TEXT("The bare-eligible batch keeps the primary split flag"), Groups[1].bLeafySplitBatch);
	TestTrue(TEXT("The leafy-only batch still carries its split flag"), Groups[2].bLeafySplitBatch);
	TestEqual(TEXT("The leafy-only batch holds the sheltered tree"), Groups[2].Placements[0].PlacementId, 4u);
	TestEqual(TEXT("The conifer keeps its placement"), Groups[3].Placements.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcDirectMeshPlacementVariantTest,
	"Mattekar.WorldStreamer.DirectMeshPlacementVariant",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDirectMeshPlacementVariantTest::RunTest(const FString&)
{
	using Plan = FMattekarRenditionProviderPlan;
	constexpr uint32 ModelId = 0x01001234u;
	constexpr EMattekarRenditionChoiceV1 Choice = EMattekarRenditionChoiceV1::Remastered;
	// AC Portal GfxObj key, first unqualified and then with placement variant 1.
	TArray<FMattekarRenditionProviderRecord> Providers;
	for (int32 Variant = 0; Variant < 2; ++Variant)
	{
		FMattekarRenditionProviderRecord& Provider = Providers.AddDefaulted_GetRef();
		Provider.TargetKey = {1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0x34, 0x12, 0, 1};
		if (Variant == 1)
		{
			Provider.TargetKey[6] = 1;
			Provider.TargetKey.Append({0, 0, 0, 0, 1, 0, 0, 0});
		}
		Provider.Family = EMattekarRenditionFamily::WorldArt;
		Provider.Rendition = Choice;
		Provider.ExpectedClass = TEXT("/Script/Engine.StaticMesh");
		Provider.ObjectPaths.Add(Variant == 0 ? TEXT("/Game/Test/A.A") : TEXT("/Game/Test/B.B"));
		FMattekarRenditionProviderObject& Object = Provider.BundleObjects.AddDefaulted_GetRef();
		Object.TargetKey = Provider.TargetKey;
		Object.PayloadKey = Provider.TargetKey;
		Object.ExpectedClass = Provider.ExpectedClass;
		Object.ObjectPaths = Provider.ObjectPaths;
		Object.bRequired = true;
	}

	TMap<FMattekarRenditionSetupMeshIndexKey, FMattekarRenditionProviderRecord> Index;
	FString Error;
	Plan::BuildAcPortalSetupMeshIndex(Providers, Index, Error);
	TestTrue(TEXT("Unambiguous World Art providers"), Error.IsEmpty());
	const uint32 Count = Plan::CountAcPortalSetupMeshVariants(Index, ModelId, Choice);
	TestEqual(TEXT("Both direct mesh forms are indexed"), Count, 2u);
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Unqualified mesh still resolves"),
		Plan::ResolveAcPortalSetupMesh(Index, 1, ModelId, {}, Choice, Resolution));
	TestEqual(TEXT("Canonical form unchanged"), Resolution.ObjectPath, Providers[0].ObjectPaths[0]);

	TSet<FString> Paths;
	for (const double X : {10.0, 30.0})
	{
		const TOptional<uint32> Variant = AcWorldStreamerPrivate::ChooseSceneryPlacementVariant(
			0x33F4u, ModelId, FVector(X, 20.0, 0.0), Count);
		TestTrue(TEXT("Placement resolves"),
			Plan::ResolveAcPortalSetupMesh(Index, 1, ModelId, Variant, Choice, Resolution));
		Paths.Add(Resolution.ObjectPath);
	}
	TestEqual(TEXT("Separate placements use different meshes"), Paths.Num(), 2);
	uint32 SetupId = 0;
	TOptional<uint32> PlacementVariant;
	TestFalse(TEXT("Setup-only parsing still rejects direct meshes"),
		Plan::ParseAcPortalSetupKey(Providers[1].TargetKey, SetupId, PlacementVariant));

	// A Setup DID labelled as a GfxObj must never enter the World Art index.
	Providers[1].TargetKey[13] = 2;
	Plan::BuildAcPortalSetupMeshIndex(Providers, Index, Error);
	TestEqual(TEXT("Mismatched direct mesh kind is ignored"), Index.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSceneryPlacementVariantBatchingTest,
	"Mattekar.WorldStreamer.SceneryPlacementVariantBatching",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneryPlacementVariantBatchingTest::RunTest(const FString&)
{
	const auto MakePlacement = [](uint32 ModelId, uint32 PlacementId, double X, double Y, double Z = 10.0)
	{
		FAcScenePlacement Placement;
		Placement.ModelId = ModelId;
		Placement.PlacementId = PlacementId;
		Placement.AcPos = FVector(X, Y, Z);
		return Placement;
	};

	constexpr uint32 LandblockWord = 0x33DBu;
	constexpr uint32 MultiModel = 0x0200129Au;
	constexpr uint32 SingleModel = 0x0200129Bu;

	// 1. ChooseSceneryPlacementVariant is unset for VariantCount <= 1, deterministic across calls,
	//    and spreads a 6x6 stand of neighbouring placements evenly across 3 variants.
	TestFalse(TEXT("Single-variant choice is unset"),
		AcWorldStreamerPrivate::ChooseSceneryPlacementVariant(LandblockWord, MultiModel, FVector(12.0, 24.0, 5.0), 1u).IsSet());
	TArray<int32> Counts = {0, 0, 0};
	TArray<FAcScenePlacement> Placements;
	uint32 NextId = 1u;
	for (int32 Ix = 0; Ix < 6; ++Ix)
	{
		for (int32 Iy = 0; Iy < 6; ++Iy)
		{
			const FVector Pos(12.0 + Ix * 24.0, 18.0 + Iy * 24.0, 42.0);
			const TOptional<uint32> First =
				AcWorldStreamerPrivate::ChooseSceneryPlacementVariant(LandblockWord, MultiModel, Pos, 3u);
			const TOptional<uint32> Second =
				AcWorldStreamerPrivate::ChooseSceneryPlacementVariant(LandblockWord, MultiModel, Pos, 3u);
			TestEqual(TEXT("Placement hash is deterministic"), First.Get(0u), Second.Get(0u));
			TestTrue(TEXT("Variant index is in range"), First.Get(0u) < 3u);
			++Counts[static_cast<int32>(First.Get(0u))];
			Placements.Add(MakePlacement(MultiModel, NextId++, Pos.X, Pos.Y, Pos.Z));
		}
	}
	for (int32 Idx = 0; Idx < 3; ++Idx)
	{
		TestTrue(FString::Printf(TEXT("Variant %d receives a balanced share of 36 trees"), Idx),
			Counts[Idx] >= 5 && Counts[Idx] <= 22);
	}
	Placements.Add(MakePlacement(SingleModel, NextId++, 40.0, 40.0, 42.0));
	Placements.Add(MakePlacement(SingleModel, NextId++, 80.0, 80.0, 42.0));

	// 2. Single-variant models produce exactly today's batches (1 group, unset PlacementVariant).
	TArray<AcWorldStreamerPrivate::FSceneryBatchGroup> SingleGroups;
	AcWorldStreamerPrivate::BuildSceneryBatchGroups(LandblockWord, Placements, {},
		[](uint32) { return 1u; },
		[](uint32, TOptional<uint32>) { return false; },
		[](uint32, const FVector&) { return 0.0f; },
		[](uint32, const FVector&) { return false; }, SingleGroups);
	if (!TestEqual(TEXT("All 1-variant models stay 1 batch per model"), SingleGroups.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("First 1-variant group holds all 36 placements"), SingleGroups[0].Placements.Num(), 36);
	TestFalse(TEXT("First 1-variant group has unset variant"), SingleGroups[0].PlacementVariant.IsSet());
	TestEqual(TEXT("Second 1-variant group holds both placements"), SingleGroups[1].Placements.Num(), 2);
	TestFalse(TEXT("Second 1-variant group has unset variant"), SingleGroups[1].PlacementVariant.IsSet());

	// 3. Multi-variant model splits strictly into 3 instanced variant groups while single-variant stays 1.
	TArray<AcWorldStreamerPrivate::FSceneryBatchGroup> MultiGroups;
	AcWorldStreamerPrivate::BuildSceneryBatchGroups(LandblockWord, Placements, {},
		[](uint32 ModelId) { return ModelId == MultiModel ? 3u : 1u; },
		[](uint32, TOptional<uint32>) { return false; },
		[](uint32, const FVector&) { return 0.0f; },
		[](uint32, const FVector&) { return false; }, MultiGroups);
	if (!TestEqual(TEXT("3 variant batches + 1 single-variant batch"), MultiGroups.Num(), 4))
	{
		return false;
	}
	TestFalse(TEXT("Variant 0 uses canonical unset PlacementVariant"), MultiGroups[0].PlacementVariant.IsSet());
	TestEqual(TEXT("Variant 0 count matches hash bucket"), MultiGroups[0].Placements.Num(), Counts[0]);
	TestEqual(TEXT("Variant 1 carries PlacementVariant 1"), MultiGroups[1].PlacementVariant.Get(0u), 1u);
	TestEqual(TEXT("Variant 1 count matches hash bucket"), MultiGroups[1].Placements.Num(), Counts[1]);
	TestEqual(TEXT("Variant 2 carries PlacementVariant 2"), MultiGroups[2].PlacementVariant.Get(0u), 2u);
	TestEqual(TEXT("Variant 2 count matches hash bucket"), MultiGroups[2].Placements.Num(), Counts[2]);
	TestEqual(TEXT("Single-variant model stays untouched"), MultiGroups[3].ModelId, SingleModel);
	TestFalse(TEXT("Single-variant model keeps unset variant"), MultiGroups[3].PlacementVariant.IsSet());
	TestEqual(TEXT("Single-variant model retains both placements"), MultiGroups[3].Placements.Num(), 2);
	return true;
}
#endif
