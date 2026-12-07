#include "AcCottageInterior.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCottagePrefabTest, "Mattekar.Rendering.CottagePrefab",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCottagePrefabTest::RunTest(const FString&)
{
    TArray<FSoftObjectPath> Paths;
    for (auto Set : {AcTownDecorationAssets::ESet::CottageRoom, AcTownDecorationAssets::ESet::CottageTimber,
                    AcTownDecorationAssets::ESet::CottageExterior})
    { Paths.Append(AcTownDecorationAssets::Paths(Set)); }
    TestTrue(TEXT("Global cottage request includes the fitted-shell master"),
        AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::CottageExterior).Contains(
            AcTownDecorationAssets::ObjectPath(AcTownDecorationAssets::BuildingMasterPath)));
    auto Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths, FStreamableDelegate());
    if (!TestTrue(TEXT("Cottage assets requested"), Prepared.IsValid())) { return false; }
    Prepared->WaitUntilComplete(10.f);
    if (!TestTrue(TEXT("Cottage assets ready"), Prepared->HasLoadCompleted())) { return false; }
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
    auto Spawn = [&](const TArray<FName>& Slots)
    {
        auto* Actor = World->SpawnActor<AActor>();
        auto* Source = NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Source);
        auto* Asset = NewObject<UStaticMesh>(Source);
        for (FName Slot : Slots) { Asset->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), Slot)); }
        Source->SetStaticMesh(Asset);
        Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Source->RegisterComponent();
        Source->SetWorldTransform(FTransform(FRotator(0,73,0),FVector(-30000,70000,3400),FVector(1.1)));
        return Source;
    };
    const FName Wall(TEXT("wall"));
    auto* Room = Spawn({Wall});
    AcCottageInterior::AttachRoom(*Room,0x03490000,{{Wall,0}},{0x08000371});
    TestNull(TEXT("Shared stone surface does not select a different prefab"),
        Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
    AcCottageInterior::AttachRoom(*Room,0x03480000,{{Wall,0}},{0x08000371});
    AcCottageInterior::AttachRoom(*Room,0x03480000,{{Wall,0}},{0x08000371});
    TInlineComponentArray<UStaticMeshComponent*> RoomParts(Room->GetOwner());
    TestEqual(TEXT("One local joinery batch without duplicate attachment"),RoomParts.Num(),2);
    for (auto* Part : RoomParts)
    {
        if (Part == Room) { continue; }
        TestTrue(TEXT("Joinery follows rotated/scaled prefab"),Part->GetComponentTransform().Equals(Room->GetComponentTransform()));
        TestTrue(TEXT("Joinery adds no gameplay collision"),Part->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
        // The drawn room stays the Lumen proxy (#4127).
        TestFalse(TEXT("Joinery adds no distance field"),Part->bAffectDistanceFieldLighting);
        TestFalse(TEXT("Joinery adds no Lumen cards"),Part->bAffectDynamicIndirectLighting);
    }
    auto* Beam = Spawn({TEXT("surface_0x0800010B")});
    AcCottageInterior::AttachStructure(*Beam,0x01000BC6);
    AcCottageInterior::AttachStructure(*Beam,0x01000BC6);
    TestEqual(TEXT("Shared beam owns its two iron batches outside any room family"),
        TInlineComponentArray<UStaticMeshComponent*>(Beam->GetOwner()).Num(),3);
    auto* Shell = Spawn({TEXT("stone"),TEXT("wall"),TEXT("roof"),TEXT("gable"),TEXT("fascia")});
    TestFalse(TEXT("Unrelated exterior is excluded"),AcCottageInterior::AttachExterior(*Shell,AcCottageInterior::ExteriorId+1));
    AcCottageInterior::AttachExterior(*Shell,AcCottageInterior::ExteriorId);
    const int32 First = TInlineComponentArray<UStaticMeshComponent*>(Shell->GetOwner()).Num();
    AcCottageInterior::AttachExterior(*Shell,AcCottageInterior::ExteriorId);
    TestTrue(TEXT("Complete exterior includes surrounds and additions"),First>3);
    TestEqual(TEXT("Exterior attach is idempotent"),TInlineComponentArray<UStaticMeshComponent*>(Shell->GetOwner()).Num(),First);
    TestTrue(TEXT("Source collision is retained"),Shell->GetCollisionEnabled()==ECollisionEnabled::QueryOnly);
    for (UStaticMeshComponent* Drawn : {Beam, Shell})
    {
        if (UAcHoltburgPresentationComponent* DrawnOwner = Drawn->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>())
        {
            DrawnOwner->Present(true);
            ExpectCameraBodies(*this, *Drawn->GetOwner());
        }
        else
        {
            AddError(TEXT("Cottage part has no presentation owner"));
        }
    }
    auto* Owner = Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
    if (TestNotNull(TEXT("Room has presentation owner"),Owner))
    {
        Owner->Present(true);
        ExpectCameraBodies(*this, *Room->GetOwner());
        Owner->DestroyComponent();
        for (auto* Part : RoomParts) { if (Part!=Room) { TestFalse(TEXT("Teardown releases additions"),Part->IsRegistered()); } }
    }
    World->DestroyWorld(false);
    return true;
}
#endif
