#include "AcAncientSanctuary.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcHoltburgInteriors.h"
#include "AcHoltburgTradeProps.h"
#include "AcHoltburgSurrounds.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldSet.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSharedTownArtTest,
	"Mattekar.Rendering.SharedTownArt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSharedTownArtTest::RunTest(const FString& Parameters)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
	TArray<FSoftObjectPath> Paths = AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Sanctuary);
	Paths.Append(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Necklace));
	Paths.Append(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Mage));
	Paths.Append(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::SharedBuildings));
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	if (!TestTrue(TEXT("Shared assets request starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(10.0f);
	if (!TestTrue(TEXT("Shared assets prepared"), Prepared->HasLoadCompleted())) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const auto Spawn = [&]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Original);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Source->RegisterComponent();
		Source->SetWorldTransform(FTransform(FRotator(0, 43, 0), FVector(3000, -17000, 700), FVector(1.2)));
		return Source;
	};
	UStaticMeshComponent* Shell = Spawn();
	TestFalse(TEXT("Different architecture is not selected by similar stone"), AcAncientSanctuary::AttachExterior(*Shell, 0x010011C0));
	TestTrue(TEXT("Shared sanctuary attaches away from Holtburg"), AcAncientSanctuary::AttachExterior(*Shell, AcAncientSanctuary::ExteriorId));
	AcAncientSanctuary::AttachExterior(*Shell, AcAncientSanctuary::ExteriorId);
	TInlineComponentArray<UStaticMeshComponent*> Components(Shell->GetOwner());
	TestEqual(TEXT("One complete shell without duplicates"), Components.Num(), 7);
	for (UStaticMeshComponent* Part : Components)
	{
		if (Part == Shell) { continue; }
		TestTrue(TEXT("Rotated placement retained"), Part->GetComponentTransform().Equals(Shell->GetComponentTransform()));
		TestEqual(TEXT("Source alone owns collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	}
	TestTrue(TEXT("Original mesh retained"), Shell->GetStaticMesh() == Original);
	TestEqual(TEXT("Original collision retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestEqual(TEXT("Original camera response retained"), Shell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Native lifetime owner"), Owner))
	{
		Owner->Present(true);
		ExpectCameraBodies(*this, *Shell->GetOwner());
		Owner->DestroyComponent();
		for (UStaticMeshComponent* Part : Components)
		{
			if (Part != Shell) { TestFalse(TEXT("Teardown retires every addition"), Part->IsRegistered()); }
		}
	}
	UStaticMeshComponent* Necklace = Spawn();
	UStaticMeshComponent* MageRoom = Spawn();
	UStaticMesh* MageMesh = NewObject<UStaticMesh>();
	const TArray<uint32> MageSurfaces = {0x0800032A, 0x08000371, 0x080001A5, 0x080005AB, 0x080007E3};
	TMap<FName, int32> MageSlots;
	for (int32 Slot = 0; Slot < MageSurfaces.Num(); ++Slot)
	{
		const FName SlotName(*FString::Printf(TEXT("slot_%d"), Slot));
		MageMesh->GetStaticMaterials().Emplace(Original->GetMaterial(0), SlotName);
		MageSlots.Add(SlotName, Slot);
	}
	MageRoom->SetStaticMesh(MageMesh);
	AcHoltburgInteriors::AttachCell(*MageRoom, 0x02FA0000, MageSlots, MageSurfaces);
	Owner = MageRoom->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Mage role finishes have a native owner"), Owner))
	{
		TestEqual(TEXT("Every shared mage role resolves from its admission set"), Owner->Materials.Num(), MageSurfaces.Num());
	}
	// Barn copies wall their stone room in either surface; every copy takes the same finish (#3104).
	for (const uint32 Wall : {0x080011FCu, 0x080006E6u})
	{
		UStaticMeshComponent* BarnRoom = Spawn();
		UStaticMesh* BarnMesh = NewObject<UStaticMesh>();
		const TArray<uint32> BarnSurfaces = {0x0800032A, 0x08000372, Wall};
		TMap<FName, int32> BarnSlots;
		for (int32 Slot = 0; Slot < BarnSurfaces.Num(); ++Slot)
		{
			const FName SlotName(*FString::Printf(TEXT("slot_%d"), Slot));
			BarnMesh->GetStaticMaterials().Emplace(Original->GetMaterial(0), SlotName);
			BarnSlots.Add(SlotName, Slot);
		}
		BarnRoom->SetStaticMesh(BarnMesh);
		AcHoltburgInteriors::AttachCell(*BarnRoom, 0x02F80000, BarnSlots, BarnSurfaces);
		Owner = BarnRoom->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("Barn room finishes have a native owner"), Owner))
		{
			TestEqual(TEXT("Every barn room surface resolves"), Owner->Materials.Num(), BarnSurfaces.Num());
			const int32 WallIndex = Owner->Slots.Find(2);
			TestTrue(TEXT("Barn stone wall takes the shared stone finish"), Owner->AuthoredMaterials.IsValidIndex(WallIndex) &&
				Owner->AuthoredMaterials[WallIndex]->GetName() == TEXT("M_Surface_1"));
		}
	}
	UStaticMeshComponent* Broken = Spawn();
	AcAncientSanctuary::AttachExterior(*Broken, 0x020003C9);
	TInlineComponentArray<UStaticMeshComponent*> BrokenParts(Broken->GetOwner());
	TestEqual(TEXT("Broken pier remains one independently placed fragment"), BrokenParts.Num(), 2);
	for (UStaticMeshComponent* Part : BrokenParts)
	{
		if (Part != Broken)
		{
			TestTrue(TEXT("Short ruin retains its height"), Part->GetStaticMesh()->GetBounds().BoxExtent.Z < 100.0);
		}
	}
	AcHoltburgTradeProps::Attach(*Necklace, 0x020000F8, 0x1234);
	TestNotNull(TEXT("Necklace routes globally"), Necklace->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	for (UStaticMeshComponent* Drawn : {Broken, Necklace})
	{
		if (UAcHoltburgPresentationComponent* DrawnOwner = Drawn->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			DrawnOwner->Present(true);
			ExpectCameraBodies(*this, *Drawn->GetOwner());
		}
	}
	UStaticMeshComponent* OtherProp = Spawn();
	AcHoltburgTradeProps::Attach(*OtherProp, 0x02000120, 0x1234);
	TestNull(TEXT("Unpromoted town props stay scoped"), OtherProp->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	UStaticMeshComponent* Room = Spawn();
	AcAncientSanctuary::AttachRoom(*Room, 0x03D60001);
	AcAncientSanctuary::AttachRoom(*Room, 0x03D60001);
	Owner = Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Room has one native material owner"), Owner))
	{
		TestEqual(TEXT("One room copy and seven decorations without duplicates"), Owner->Additions.Num(), 8);
		TestTrue(TEXT("Room copy blocks sunlight through masonry"), Owner->Additions[0]->CastShadow && Owner->Additions[0]->bCastShadowAsTwoSided);
		TestTrue(TEXT("Plaques share one saved mesh"), Owner->Additions[4]->GetStaticMesh() == Owner->Additions[7]->GetStaticMesh());
		Owner->Present(true);
		TestFalse(TEXT("Native skin hidden in Remastered"), Room->IsVisible());
		TestEqual(TEXT("Room collision retained"), Room->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		ExpectCameraBodies(*this, *Room->GetOwner());
		Owner->Restore();
		TestTrue(TEXT("Classic restores original shadow"), Room->CastShadow);
		TestTrue(TEXT("Classic restores original room visibility"), Room->IsVisible());
		TestEqual(TEXT("Classic restores original room material"), Room->GetMaterial(0), Original->GetMaterial(0));
		TestTrue(TEXT("Room floor and traversal geometry unchanged"), Room->GetStaticMesh() == Original);
	}
	UStaticMeshComponent* Doorway = Spawn();
	AcAncientSanctuary::AttachRoom(*Doorway, 0x03D60000);
	Owner = Doorway->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Doorway has a native lifetime owner"), Owner))
	{
		Owner->Present(true);
		TestFalse(TEXT("Duplicate entrance skin suppressed"), Doorway->IsVisible());
		TestEqual(TEXT("Doorway collision retained"), Doorway->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores doorway"), Doorway->IsVisible());
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
