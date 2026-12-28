#include "AcHoltburgCommonStones.h"
#include "AcCharacterSceneClearing.h"
#include "AcInstancedLod.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgStoneLayout.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

// Stones and tufts lie on the terrain, which stays their GI proxy: in the distance field they
// would stop Lumen's traces short of it (#4109). Shadows are unchanged.
static void LeaveLumenScene(UInstancedStaticMeshComponent& Mesh)
{
    Mesh.SetAffectDistanceFieldLighting(false);
    Mesh.SetAffectDynamicIndirectLighting(false);
}

static void AddKept(UInstancedStaticMeshComponent& Mesh, const TArray<FTransform>& Instances,
    const TArray<FAcCharacterSceneClearing>& Clearings)
{
    Mesh.AddInstances(Clearings.IsEmpty() ? Instances : Instances.FilterByPredicate([&Clearings](const FTransform& Instance)
    {
        const FVector Place = Instance.GetLocation();
        return AcCharacterSceneClearing::IsKept(Clearings, FVector2D(Place), static_cast<uint8>(GetTypeHash(Place)));
    }), false, false, false);
}

UInstancedStaticMeshComponent* AddHoltburgCommonStones(AActor& Owner, uint32 Word, bool bVisible,
    const TArray<FAcCharacterSceneClearing>& Clearings)
{
    if (Word != 0xA9B4) { return nullptr; }
    auto* Layout = AcTownDecorationAssets::Resolve<UAcHoltburgStoneLayout>(
        TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/DA_CommonStones.DA_CommonStones"));
    auto* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(
        TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMossRock.SM_ForestMossRock"));
    if (!Layout || Layout->Instances.IsEmpty() || !Shape) { return nullptr; }
    UInstancedStaticMeshComponent* Mesh = AcInstancedLod::NewComponent(Owner);
    Mesh->ComponentTags.Add(TEXT("HoltburgCommonStones"));
    Mesh->SetupAttachment(Owner.GetRootComponent());
    Mesh->SetMobility(EComponentMobility::Static);
    Mesh->SetStaticMesh(Shape);
    // The drawn stones stop the camera (#2804).
    AcUtil::PrepareCameraBody(*Mesh);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetVisibility(bVisible);
    LeaveLumenScene(*Mesh);
    AddKept(*Mesh, Layout->Instances, Clearings);
    Owner.AddInstanceComponent(Mesh);
    AcInstancedLod::MatchComponentSwaps(*Mesh);
    Mesh->RegisterComponent();
    return Mesh;
}

UInstancedStaticMeshComponent* AddHoltburgContact(AActor& Owner, uint32 Word, bool bGrass,
    const TArray<FAcCharacterSceneClearing>& Clearings)
{
    if (Word != 0xA9B4) { return nullptr; }
    const TCHAR* LayoutPath = bGrass ?
        TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/DA_ContactTufts.DA_ContactTufts") :
        TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/DA_ContactStones.DA_ContactStones");
    const TCHAR* MeshPath = bGrass ?
        TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgFineGrass.SM_HoltburgFineGrass") :
        TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMossRock.SM_ForestMossRock");
    auto* Layout = AcTownDecorationAssets::Resolve<UAcHoltburgStoneLayout>(LayoutPath);
    auto* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(MeshPath);
    if (!Layout || Layout->Instances.IsEmpty() || !Shape) { return nullptr; }
    UInstancedStaticMeshComponent* Mesh = AcInstancedLod::NewComponent(Owner);
    Mesh->ComponentTags.Add(bGrass ? TEXT("HoltburgContactTufts") : TEXT("HoltburgContactStones"));
    Mesh->SetupAttachment(Owner.GetRootComponent());
    Mesh->SetMobility(EComponentMobility::Static);
    Mesh->SetStaticMesh(Shape);
    // Contact stones stop the camera (#2804); grass tufts are foliage the camera passes through.
    AcUtil::PrepareCameraBody(*Mesh);
    if (bGrass) { AcUtil::OptOutOfCameraCollision(*Mesh); }
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(!bGrass);
    LeaveLumenScene(*Mesh);
    AddKept(*Mesh, Layout->Instances, Clearings);
    Owner.AddInstanceComponent(Mesh);
    AcInstancedLod::MatchComponentSwaps(*Mesh);
    Mesh->RegisterComponent();
    return Mesh;
}

void RevealHoltburgStoneCamera(AActor& Owner)
{
    TInlineComponentArray<UInstancedStaticMeshComponent*> Meshes(&Owner);
    for (UInstancedStaticMeshComponent* Mesh : Meshes)
    {
        if (Mesh->ComponentHasTag(TEXT("HoltburgCommonStones")) || Mesh->ComponentHasTag(TEXT("HoltburgContactStones")))
        {
            AcUtil::SetDrawnWithCameraBody(*Mesh, Mesh->IsVisible());
        }
    }
}
