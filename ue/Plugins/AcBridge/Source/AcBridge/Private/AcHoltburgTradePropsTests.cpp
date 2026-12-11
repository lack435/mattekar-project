#include "AcHoltburgTradeProps.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcAuthoredPropComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcWorldSet.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgTradePropsTest,
	"Mattekar.Holtburg.TradeProps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgTradePropsTest::RunTest(const FString& Parameters)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
	// Validate the payload the player actually loads, including reduced geometry.
	TArray<AcHoltburgTradeProps::FProp> AllProps;
	AllProps.Append(AcHoltburgTradeProps::Props, UE_ARRAY_COUNT(AcHoltburgTradeProps::Props));
	AllProps.Add({0x02001249, TEXT("fletching_forge")});
	for (const AcHoltburgTradeProps::FProp& Prop : AllProps)
	{
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *AcHoltburgTradeProps::AssetPath(Prop.Name));
		if (!TestNotNull(Prop.Name, Mesh)) { continue; }
		if (!TestNotNull(TEXT("Saved mesh render data"), Mesh->GetRenderData())) { continue; }
		const auto& Lods = Mesh->GetRenderData()->LODResources;
		TestEqual(TEXT("Three distance LODs"), Lods.Num(), 3);
		uint32 PreviousTriangles = MAX_uint32;
		for (const FStaticMeshLODResources& Lod : Lods)
		{
			TestEqual(TEXT("One opaque material section"), Lod.Sections.Num(), 1);
			TestTrue(TEXT("Physical grain survives the finish UV bands"),
				Lod.VertexBuffers.StaticMeshVertexBuffer.GetUseFullPrecisionUVs());
			const uint32 Count = Lod.GetNumTriangles();
			TestTrue(TEXT("Nonempty bounded prop geometry"), Count > 0 && Count <= 6000);
			// UE's simplifier keeps a 64-triangle floor. Tiny props already cost less.
			TestTrue(TEXT("Triangle count decreases to the simplifier floor"),
				Count <= PreviousTriangles && (Count < PreviousTriangles || Count <= 64));
			PreviousTriangles = Count;
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	auto* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	Source->RegisterComponent();
	const auto* OriginalBody = Source->GetBodySetup();
	const UStaticMesh* OriginalMesh = Source->GetStaticMesh();
	AcHoltburgTradeProps::Attach(*Source, 0x02000398, 0xA9B4);
	TestNull(TEXT("Trade props leave the guardian to its global presentation owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Scholar guardian retains its source mesh"), Source->GetStaticMesh() == OriginalMesh);
	UAcAuthoredPropComponent::Attach(*Source, 0x02000A4A);
	AcHoltburgTradeProps::Attach(*Source, 0x02000A4A, 0xA9B4);
	UAcAuthoredPropComponent* SharedStair = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	TestNotNull(TEXT("Shared stair has its global owner in Holtburg"), SharedStair);
	TestNull(TEXT("Superseded local ladder cannot add a second owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	if (SharedStair)
	{
		SharedStair->DestroyComponent();
	}
	AcHoltburgTradeProps::Attach(*Source, 0x020001C0, 0xA8B4);
	TestNull(TEXT("Other towns keep their existing prop"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	{
		// The hay is global: a dungeon's straw pile (the Drudge Hideout, 0x019E) takes the barn's remaster.
		AActor* DungeonActor = World->SpawnActor<AActor>();
		auto* Straw = NewObject<UStaticMeshComponent>(DungeonActor);
		DungeonActor->SetRootComponent(Straw);
		Straw->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		Straw->ComponentTags.Add(AcDungeonAmbientChannels::DungeonCellTag);
		Straw->RegisterComponent();
		AcHoltburgTradeProps::Attach(*Straw, 0x0100069A, 0x019E);
		TestNotNull(TEXT("A dungeon's straw pile takes the remastered hay"),
			DungeonActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		TInlineComponentArray<UStaticMeshComponent*> StrawMeshes(DungeonActor);
		const UStaticMeshComponent* const* Hay = StrawMeshes.FindByPredicate(
			[Straw](const UStaticMeshComponent* Mesh) { return Mesh != Straw; });
		if (TestNotNull(TEXT("The remastered hay is drawn by its own mesh"), Hay))
		{
			TestEqual(TEXT("Underground the drawn hay takes the prop ambient, not the cell shell's"),
				GetLightingChannelMaskForStruct((*Hay)->LightingChannels), AcDungeonAmbientChannels::PropExact);
		}
		// Attach only resolves loaded art: any cell placing the straw must ask for its set.
		TestTrue(TEXT("A dungeon's straw pile loads the trade props"),
			AcTownDecorationAssets::RequiredSets(0x01E9, 0x0100069A).Contains(AcTownDecorationAssets::ESet::TradeProps));
	}
	{
		// A shared room carries Holtburg's interior to every copy, its furnishings included (#3104).
		AActor* RoomActor = World->SpawnActor<AActor>();
		auto* Rail = NewObject<UStaticMeshComponent>(RoomActor);
		RoomActor->SetRootComponent(Rail);
		Rail->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		Rail->RegisterComponent();
		AcHoltburgTradeProps::Attach(*Rail, 0x0200022D, 0xB0C6, true);
		TestNotNull(TEXT("A shared room's prop is replaced outside Holtburg"),
			RoomActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	}
	AcHoltburgTradeProps::Attach(*Source, 0x020001C0, 0xA9B4);
	AcHoltburgTradeProps::Attach(*Source, 0x020001C0, 0xA9B4);
	TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
	TestEqual(TEXT("Repeated attachment creates one visual"), Components.Num(), 2);
	TestTrue(TEXT("Original collision body preserved"), Source->GetBodySetup() == OriginalBody);
	TestTrue(TEXT("Original source mesh preserved"), Source->GetStaticMesh() == OriginalMesh);
	TestEqual(TEXT("Original collision mode preserved"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestEqual(TEXT("Original camera response preserved"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	for (UStaticMeshComponent* Visual : Components)
	{
		if (Visual == Source) { continue; }
		TestEqual(TEXT("Authored visual has no collision"), Visual->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestFalse(TEXT("No new overlap events"), Visual->GetGenerateOverlapEvents());
		TestFalse(TEXT("No new navigation obstacle"), Visual->CanEverAffectNavigation());
		TestTrue(TEXT("Source placement is the visual's parent"), Visual->GetAttachParent() == Source);
		TestTrue(TEXT("No placement offset"), Visual->GetRelativeTransform().Equals(FTransform::Identity));
	}
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		Owner->Present(true);
		ExpectCameraBodies(*this, *Actor);
	}
	else
	{
		AddError(TEXT("Holtburg prop has no presentation owner"));
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDiscardedTradePropsTest,
	"Mattekar.Holtburg.DiscardedTradeProps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDiscardedTradePropsTest::RunTest(const FString& Parameters)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* NativeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	// Exercise both presentation owners: the longbow used to bypass the town list globally.
	const uint32 Discarded[] = {
		0x02000125, 0x02000126, 0x02000127, 0x02000128, 0x02000129,
		0x0200012F, 0x02000132, 0x02000148, 0x02000162, 0x02000164,
		0x020000D9, 0x02000268,
		0x01000486,
		0x020002FA, 0x02000308,
		0x020000D3, 0x010007C8,
		0x0100093B,
	};
	// These former town replacements now belong to the global authored-prop renderer.
	const uint32 RemadeGlobally[] = {
		0x020000A7, 0x020000A8, 0x0200016E, 0x020001DB, 0x020002FD, 0x02000154, 0x02000105,
		0x02000B61, 0x020019E3,
	};
	for (const uint32 Identity : RemadeGlobally)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(NativeMesh);
		Source->RegisterComponent();
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		TestNotNull(TEXT("Remade good has the global authored owner"), Actor->FindComponentByClass<UAcAuthoredPropComponent>());
		AcHoltburgTradeProps::Attach(*Source, Identity, 0xA9B4);
		TestNull(TEXT("Remade good has no Holtburg town owner"),Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	}
	for (const uint32 Identity : Discarded)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(NativeMesh);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const UBodySetup* NativeBody = Source->GetBodySetup();
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		TestNull(TEXT("Discarded identity has no global authored owner"), Actor->FindComponentByClass<UAcAuthoredPropComponent>());
		AcHoltburgTradeProps::Attach(*Source, Identity, 0xA9B4);
		TestNull(TEXT("Discarded identity retains retail in Holtburg"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		AcHoltburgTradeProps::Attach(*Source, Identity, 0xB0C6, true);
		TestNull(TEXT("Discarded identity retains retail in shared room copies"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		TestTrue(TEXT("Retail geometry remains bound and visible"), Source->GetStaticMesh() == NativeMesh && Source->IsVisible());
		TestTrue(TEXT("Retail collision body is unchanged"), Source->GetBodySetup() == NativeBody);
		TestEqual(TEXT("Retail collision mode is unchanged"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TInlineComponentArray<UStaticMeshComponent*> Visuals(Actor);
		TestEqual(TEXT("No authored display geometry is added"), Visuals.Num(), 1);
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

#endif
