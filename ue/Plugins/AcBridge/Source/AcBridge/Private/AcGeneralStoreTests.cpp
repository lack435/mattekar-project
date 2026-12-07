#include "AcGeneralStore.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcPrefabLightSlots.h"
#include "AcTownDecorationAssets.h"
#include "Misc/ScopeExit.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcHoltburgInteriors.h"
#include "AcWorldStreamer.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGeneralStoreTest,
    "Mattekar.Rendering.GeneralStorePrefab",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGeneralStoreTest::RunTest(const FString&)
{
    TArray<FSoftObjectPath> Dependencies = AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::GeneralStore);
    Dependencies.Append(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Stairs));
    const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(
        Dependencies, FStreamableDelegate());
    if (!TestTrue(TEXT("Decoration request starts"), Prepared.IsValid())) { return false; }
    Prepared->WaitUntilComplete(10.0f);
    if (!TestTrue(TEXT("Decoration is prepared before attachment"), Prepared->HasLoadCompleted())) { return false; }
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
    auto Spawn = [&](const TArray<FName>& Slots)
    {
        AActor* Actor = World->SpawnActor<AActor>();
        UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Source);
        UStaticMesh* Mesh = NewObject<UStaticMesh>(Source);
        for (FName Slot : Slots)
        {
            Mesh->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), Slot));
        }
        Source->SetStaticMesh(Mesh);
        Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Source->RegisterComponent();
        return Source;
    };
    const TArray<FName> ShellSlots = {TEXT("surface_0x080001A5"), TEXT("surface_0x08000371"),
        TEXT("surface_0x08000660"), TEXT("surface_0x08000B21")};
    UStaticMeshComponent* Shell = Spawn(ShellSlots);
    Shell->SetWorldTransform(FTransform(FRotator(0, 37, 0), FVector(14000, -2000, 400), FVector(1.2)));
    TestFalse(TEXT("A different model sharing the stone is excluded"),
        AcGeneralStore::AttachExterior(*Shell, AcGeneralStore::ExteriorId + 1));
    TestTrue(TEXT("Exact prefab attaches without a town coordinate"),
        AcGeneralStore::AttachExterior(*Shell, AcGeneralStore::ExteriorId));
    AcGeneralStore::AttachExterior(*Shell, AcGeneralStore::ExteriorId);
    TInlineComponentArray<UStaticMeshComponent*> Parts(Shell->GetOwner());
    TestEqual(TEXT("Seven exterior parts, no duplicates"), Parts.Num(), 8);
	TSet<UStaticMesh*> Seen;
	int32 CornerBatches = 0;
    for (UStaticMeshComponent* Part : Parts)
    {
        if (Part == Shell) { continue; }
        TestTrue(TEXT("Addition follows the rotated/scaled placement"), Part->GetComponentTransform().Equals(Shell->GetComponentTransform()));
        TestTrue(TEXT("Addition is visual only"), Part->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
		UStaticMesh* Mesh = Part->GetStaticMesh();
		TestFalse(TEXT("Each saved part attaches once"), Seen.Contains(Mesh));
		Seen.Add(Mesh);
		if (Mesh && Mesh->GetName().StartsWith(TEXT("SM_Store")))
		{
			++CornerBatches;
			TestEqual(TEXT("Corner stones retain three saved LODs"), Mesh->GetNumLODs(), 3);
		}
    }
	TestEqual(TEXT("Both stone batches and mortar attach"), CornerBatches, 3);
    TestTrue(TEXT("Source collision is preserved"), Shell->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
    if (UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>())
    {
        Owner->Present(true);
        ExpectCameraBodies(*this, *Shell->GetOwner());
        Owner->DestroyComponent();
        for (UStaticMeshComponent* Part : Parts)
        {
            if (Part != Shell) { TestFalse(TEXT("Source lifetime owns additions"), Part->IsRegistered()); }
        }
    }

    const TArray<FName> StairSlots = {TEXT("surface_0x080002D2"), TEXT("surface_0x08000753"),
        TEXT("surface_0x0800032A"), TEXT("surface_0x080007D8")};
    UStaticMeshComponent* Unrelated = Spawn(StairSlots);
    AcGeneralStore::AttachStairs(*Unrelated, 0x02000279);
    TestNull(TEXT("Shared wood surfaces alone do not select the stair treatment"),
        Unrelated->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
    for (uint32 StairId : {0x020001B4u, 0x02000278u})
    {
        UStaticMeshComponent* Stair = Spawn(StairSlots);
        UStaticMesh* OriginalMesh = Stair->GetStaticMesh();
        Stair->SetWorldTransform(Shell->GetComponentTransform());
        const FTransform OriginalTransform = Stair->GetComponentTransform();
        Stair->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
        AcGeneralStore::AttachStairs(*Stair, StairId);
        AcGeneralStore::AttachStairs(*Stair, StairId);
        AcHoltburgInteriors::AttachStructure(*Stair, StairId);
        auto* Owner = Stair->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
        if (TestNotNull(TEXT("Stairs outside the store get native presentation ownership"), Owner))
        {
            TestEqual(TEXT("Repeated attachment owns each surface once"), Owner->Materials.Num(), StairSlots.Num());
            UMaterialInterface* Expected = AcTownDecorationAssets::Resolve<UMaterialInterface>(StairId == 0x020001B4
                ? TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_Stairs")
                : TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/M_StraightStairs"));
            TestNotNull(TEXT("Stair material loaded through the independent async set"), Expected);
            for (UMaterialInterface* Material : Owner->Materials)
            { TestEqual(TEXT("Room joinery cannot overwrite the stair finish"), Material, Expected); }
        }
        TestTrue(TEXT("Original stair geometry retained"), Stair->GetStaticMesh() == OriginalMesh);
        TestTrue(TEXT("Original stair transform retained"), Stair->GetComponentTransform().Equals(OriginalTransform));
        TestEqual(TEXT("Original stair collision retained"), Stair->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
        TestEqual(TEXT("Original stair camera collision retained"), Stair->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
    }

    const FName RugSlot(TEXT("surface_0x080005AB"));
    UStaticMeshComponent* Room = Spawn({RugSlot});
    AcGeneralStore::AttachRoom(*Room, 0x034E0000, {{RugSlot,0}}, {0x080005AB});
    TestNull(TEXT("Other room family sharing the rug is excluded"),
        Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
    AcGeneralStore::AttachRoom(*Room, 0x033D0000, {{RugSlot,0}}, {0x080005AB});
    AcGeneralStore::AttachRoom(*Room, 0x033D0000, {{RugSlot,0}}, {0x080005AB});
    TInlineComponentArray<UStaticMeshComponent*> RoomParts(Room->GetOwner());
    TestEqual(TEXT("One room owns one ceiling, no duplicate"), RoomParts.Num(), 2);
    if (UAcHoltburgPresentationComponent* RoomOwner = Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>())
    {
        RoomOwner->Present(true);
        ExpectCameraBodies(*this, *Room->GetOwner());
    }
    else
    {
        AddError(TEXT("Matching room has no presentation owner"));
    }

	const FName FloorSlot(TEXT("surface_0x080001A5"));
	UMaterialInterface* BasementFloor = AcTownDecorationAssets::Resolve<UMaterialInterface>(
		TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_BasementFloor"));
	UMaterialInterface* SharedFloor = AcTownDecorationAssets::Resolve<UMaterialInterface>(
		TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_StoneFloor"));
	for (const uint32 Shape : {0x033D0008u, 0x033D0000u})
	{
		UStaticMeshComponent* Floor = Spawn({FloorSlot});
		UMaterialInterface* OriginalFloor = Floor->GetMaterial(0);
		Floor->bCastShadowAsTwoSided = true;
		AcGeneralStore::AttachRoom(*Floor, Shape, {{FloorSlot, 0}}, {0x080001A5});
		UAcHoltburgPresentationComponent* FloorOwner =
			Floor->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("Floor has native presentation ownership"), FloorOwner))
		{
			FloorOwner->Present(true);
			UMaterialInterface* Expected = Shape == 0x033D0008 ? BasementFloor : SharedFloor;
			if (TestNotNull(TEXT("Floor finish is prepared asynchronously"), Expected))
			{
				TestEqual(TEXT("Only the cellar uses the one-sided floor finish"), Floor->GetMaterial(0), Expected);
				TestEqual(TEXT("Shared floor keeps its two-sided presentation"), Expected->IsTwoSided(), Shape != 0x033D0008);
			}
			if (Shape == 0x033D0008)
			{
				TestEqual(TEXT("Cellar owns one ceiling cap"), FloorOwner->Additions.Num(), 1);
				for (UStaticMeshComponent* Addition : FloorOwner->Additions)
				{
					TestEqual(TEXT("Ceiling cap uses the same one-sided finish"), Addition->GetMaterial(0), BasementFloor);
				}
			}
			TestTrue(TEXT("Cellar shadow casting stays two-sided"), Floor->bCastShadowAsTwoSided);
			FloorOwner->Restore();
			TestEqual(TEXT("Classic restores the original floor finish"), Floor->GetMaterial(0), OriginalFloor);
		}
	}

    const FName OpeningSlot(TEXT("surface_0x08000371"));
    UStaticMeshComponent* Opening = Spawn({OpeningSlot});
    Opening->SetWorldTransform(Shell->GetComponentTransform());
    AcGeneralStore::AttachRoom(*Opening, 0x033D0010, {{OpeningSlot,0}}, {0x08000371});
    UAcHoltburgPresentationComponent* OpeningOwner =
        Opening->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
    UMaterialInterface* OpeningMaterial = AcTownDecorationAssets::Resolve<UMaterialInterface>(
        TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_Opening.M_Opening"));
    TestNotNull(TEXT("Opening material is included in prefab async dependencies"), OpeningMaterial);
    if (TestNotNull(TEXT("Opening has native presentation ownership"), OpeningOwner))
    {
        if (TestEqual(TEXT("Opening owns one surface"), OpeningOwner->Materials.Num(), 1))
        {
            TestEqual(TEXT("Any rotated prefab opening binds the shared oak"), OpeningOwner->Materials[0].Get(), OpeningMaterial);
        }
        TestTrue(TEXT("Opening retains source collision"), Opening->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
    }

	UStaticMeshComponent* Doorway = Spawn({OpeningSlot});
	UStaticMesh* DoorwayMesh = Doorway->GetStaticMesh();
	UMaterialInterface* OriginalDoorwayMaterial = Doorway->GetMaterial(0);
	AcGeneralStore::AttachRoom(*Doorway, 0x033D0006, {{OpeningSlot, 0}}, {0x08000371});
	UAcHoltburgPresentationComponent* DoorwayOwner =
		Doorway->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	UMaterialInterface* StoneWall = AcTownDecorationAssets::Resolve<UMaterialInterface>(
		TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_StoneWall"));
	TestNotNull(TEXT("Reveal-safe stone is prepared asynchronously"), StoneWall);
	if (TestNotNull(TEXT("Doorway owns the reveal-safe material"), DoorwayOwner))
	{
		if (TestEqual(TEXT("Doorway owns one stone surface"), DoorwayOwner->Materials.Num(), 1))
		{
			TestEqual(TEXT("Doorway selects store stone"), DoorwayOwner->Materials[0].Get(), StoneWall);
		}
		DoorwayOwner->Present(true);
		DoorwayOwner->Restore();
		TestEqual(TEXT("Classic restores the doorway material"), Doorway->GetMaterial(0), OriginalDoorwayMaterial);
	}
	TestTrue(TEXT("Doorway geometry remains native"), Doorway->GetStaticMesh() == DoorwayMesh);
	TestEqual(TEXT("Doorway collision remains native"), Doorway->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);

    // A room the light slots own keeps the south-wing torch as a required slot (#3091) ...
    if (FAcPrefabLightTable::Shipped().FindRoom(0x033D0004))
    {
        UStaticMeshComponent* OwnedRoom = Spawn({RugSlot});
        AcGeneralStore::AttachRoom(*OwnedRoom, 0x033D0004, {{RugSlot,0}}, {0x080005AB});
        TInlineComponentArray<UPointLightComponent*> OwnedLights(OwnedRoom->GetOwner());
        TestEqual(TEXT("A room the light slots own gets no store torch"), OwnedLights.Num(), 0);
    }
    // ... so the store's own torch is checked with no slot table.
    const FAcPrefabLightTable SavedTable = FAcPrefabLightTable::Shipped();
    FAcPrefabLightTable::ReplaceShipped(FAcPrefabLightTable());
    ON_SCOPE_EXIT { FAcPrefabLightTable::ReplaceShipped(SavedTable); };
    UStaticMeshComponent* TorchRoom = Spawn({RugSlot});
    TorchRoom->SetWorldTransform(Shell->GetComponentTransform());
    TorchRoom->SetMobility(EComponentMobility::Static);
    // Static moves are rejected in a game world, unlike EditorPreview.
    World->WorldType = EWorldType::Game;
    AcGeneralStore::AttachRoom(*TorchRoom, 0x033D0004, {{RugSlot,0}}, {0x080005AB});
    AcGeneralStore::AttachRoom(*TorchRoom, 0x033D0004, {{RugSlot,0}}, {0x080005AB});
    TInlineComponentArray<UStaticMeshComponent*> TorchParts(TorchRoom->GetOwner());
    TInlineComponentArray<UPointLightComponent*> Lights(TorchRoom->GetOwner());
    // The kit's fire draws in place of the torch's flame part; its pieces are counted apart.
    TArray<UStaticMeshComponent*> FirePieces;
    for (UStaticMeshComponent* Part : TorchParts)
    {
        if (Part->ComponentHasTag(TEXT("MattekarFireKit"))) { FirePieces.Add(Part); }
    }
    TorchParts.RemoveAll([](const UStaticMeshComponent* Part) { return Part->ComponentHasTag(TEXT("MattekarFireKit")); });
    TestEqual(TEXT("South wing owns its ceiling and four torch pieces once"), TorchParts.Num(), 6);
    TestTrue(TEXT("The torch burns the kit's fire"), FirePieces.Num() > 0);
    TestEqual(TEXT("South wing owns one torch light"), Lights.Num(), 1);
    if (Lights.Num() == 1)
    {
        TestTrue(TEXT("Torch flame follows the rotated/scaled room"), Lights[0]->GetComponentLocation().Equals(
            TorchRoom->GetComponentTransform().TransformPosition(FVector(-922, -732.1, 213)), 0.01));
        TestFalse(TEXT("Torch waits for presentation visibility"), Lights[0]->IsVisible());
    }
    for (UStaticMeshComponent* Part : TorchParts)
    {
        if (Part == TorchRoom) { continue; }
        TestTrue(TEXT("Torch and ceiling remain visual only"), Part->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
        if (Part->GetStaticMesh()->GetName().StartsWith(TEXT("SM_torch_")))
        {
            TestTrue(TEXT("Static torch meshes receive their mount before registration"),
                Part->GetComponentLocation().Equals(TorchRoom->GetComponentTransform().TransformPosition(
                    FVector(-922, -760.1, 155)), 0.01));
        }
    }
    UAcHoltburgPresentationComponent* TorchOwner =
        TorchRoom->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
    if (TestNotNull(TEXT("Torch has a streaming presentation owner"), TorchOwner))
    {
        TorchOwner->Present(true);
        ExpectCameraBodies(*this, *TorchRoom->GetOwner());
        TorchOwner->DestroyComponent();
        for (UPointLightComponent* LightPart : Lights)
        {
            TestFalse(TEXT("Torch light retires with presentation"), LightPart->IsRegistered());
        }
        for (UStaticMeshComponent* Part : TorchParts)
        {
            if (Part != TorchRoom) { TestFalse(TEXT("Torch pieces retire with presentation"), Part->IsRegistered()); }
        }
        for (UStaticMeshComponent* Piece : FirePieces)
        {
            TestFalse(TEXT("The torch's fire retires with presentation"), Piece->IsRegistered());
        }
    }
    World->WorldType = EWorldType::EditorPreview;

    FAcScenePlacement Building;
    Building.ModelId = AcGeneralStore::ExteriorId;
    Building.AcPos = FVector(110, 60, 40);
    Building.AcRot = FQuat(FVector::UpVector, 0.73);
    FAcScenePlacement Light;
    Light.AcPos = Building.AcPos + Building.AcRot.RotateVector(FVector(.8, 6, 1.4));
    TestTrue(TEXT("Rotated fixture above cellar is admitted"), AcGeneralStore::IsLightAboveBasement(Light, Building));
    Building.ModelId++;
    TestFalse(TEXT("Other building is excluded"), AcGeneralStore::IsLightAboveBasement(Light, Building));
    Building.ModelId--;
    Light.AcPos = Building.AcPos + Building.AcRot.RotateVector(FVector(.8, 6, -1));
    TestFalse(TEXT("Basement lamp is excluded"), AcGeneralStore::IsLightAboveBasement(Light, Building));
    Light.AcPos = Building.AcPos + Building.AcRot.RotateVector(FVector(15, 6, 1.4));
    TestFalse(TEXT("Neighbouring outdoor lamp is excluded"), AcGeneralStore::IsLightAboveBasement(Light, Building));
    AActor* Lamp = Room->GetOwner();
    TestEqual(TEXT("Unrelated source softness unchanged"), AcGeneralStore::LightSourceRadius(Lamp, 750), 750.0f);
    Lamp->Tags.Add(AcGeneralStore::BasementLightTag);
    TestEqual(TEXT("Contextual emitter is bounded"), AcGeneralStore::LightSourceRadius(Lamp, 750), 25.0f);
    TestEqual(TEXT("Smaller configured emitter is retained"), AcGeneralStore::LightSourceRadius(Lamp, 10), 10.0f);
    World->DestroyWorld(false);
    return true;
}
#endif
