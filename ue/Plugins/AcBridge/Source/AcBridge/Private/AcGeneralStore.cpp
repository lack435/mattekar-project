#include "AcGeneralStore.h"
#include "AcAluvianPlaster.h"
#include "AcPrefabLightSlots.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace
{
    constexpr const TCHAR* GeneralStoreAssetRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/");
    constexpr const TCHAR* GeneralStoreTavernRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/");

    UMaterialInterface* Material(const TCHAR* Name, bool bStore = false)
    {
        return AcTownDecorationAssets::Resolve<UMaterialInterface>(*(FString(bStore ? GeneralStoreAssetRoot : GeneralStoreTavernRoot) + TEXT("M_") + Name));
    }

    void Surface(UStaticMeshComponent& Source, int32 Slot, const TCHAR* Name, bool bStore = false)
    {
        UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Material(Name, bStore));
    }

    void Piece(UStaticMeshComponent& Source, UStaticMeshComponent& Visual, const TCHAR* Name)
    {
        UAcHoltburgPresentationComponent::AddMesh(Source, Visual,
            AcTownDecorationAssets::Resolve<UStaticMesh>(*(FString(GeneralStoreAssetRoot) + TEXT("SM_") + Name)), EAcPresentationLighting::RetainSource);
    }
}

bool AcGeneralStore::AttachExterior(UStaticMeshComponent& Source, uint32 ModelId)
{
    if (ModelId != ExteriorId || !Source.GetOwner() || !Source.GetStaticMesh()) { return false; }
    if (Source.ComponentHasTag(TEXT("GeneralStoreAttached"))) { return true; }
    UStaticMeshComponent* Visual = &Source;
    TInlineComponentArray<UStaticMeshComponent*> Components(Source.GetOwner());
    for (UStaticMeshComponent* Candidate : Components)
    {
        if (Candidate->ComponentHasTag(TEXT("HoltburgBuildingDetail"))) { Visual = Candidate; break; }
    }
    // Detail sections retain the source section order. Refuse an unexpected shell layout.
    const TArray<FName> Expected = {TEXT("surface_0x080001A5"), TEXT("surface_0x08000371"),
        TEXT("surface_0x08000660"), TEXT("surface_0x08000B21")};
    if (Source.GetMaterialSlotNames() != Expected || Visual->GetNumMaterials() < Expected.Num()) { return true; }
    Surface(*Visual, 0, TEXT("Exterior_1"));
    Surface(*Visual, 1, TEXT("Exterior_1"));
    Surface(*Visual, 2, TEXT("Surface_0"));
    UAcHoltburgPresentationComponent::AddSurface(*Visual, 3,
        AcTownDecorationAssets::Resolve<UMaterialInterface>(AcAluvianPlaster::MaterialPath(AcAluvianPlaster::ELayout::Panel)));
    for (const TCHAR* Name : {TEXT("roof"), TEXT("foundation"), TEXT("timber"), TEXT("surround"),
		TEXT("StoreQuoins_0"), TEXT("StoreQuoins_1"), TEXT("StoreMortar_0")})
    {
        Piece(Source, *Visual, Name);
    }
    Source.ComponentTags.Add(TEXT("GeneralStoreAttached"));
    return true;
}

void AcGeneralStore::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
    const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
    if (!IsRoom(Shape) || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("GeneralStoreAttached"))) { return; }
    const bool bUpper = Source.GetStaticMesh()->GetBounds().GetBox().Min.Z >= 299.0;
    const bool bBasement = Source.GetStaticMesh()->GetBounds().GetBox().Max.Z < 0.0;
    for (const auto& Entry : Slots)
    {
        if (!Surfaces.IsValidIndex(Entry.Value)) { continue; }
        const int32 Slot = Source.GetMaterialIndex(Entry.Key);
        // Read this cell's tileset: shared shape slot names name only a representative cell.
        switch (Surfaces[Entry.Value])
        {
        case 0x080001A5:
			// The cellar ceiling faces into the room. Its back must stay hidden
			// where this prefab's basement extends under sloping outdoor terrain.
			Surface(Source, Slot, Shape == 0x033D0008 ? TEXT("BasementFloor") : TEXT("StoneFloor"), true);
			break;
        case 0x0800032A: Surface(Source, Slot, TEXT("Surface_0")); break;
        case 0x0800074E: Surface(Source, Slot, TEXT("Plaster"), true); break;
        case 0x08000371:
            // The shop's arched opening includes its counter and deep reveals.
            // Wall-height/stone projection collapses across the reveal depth.
            if (Shape == 0x033D0010) { Surface(Source, Slot, TEXT("Opening"), true); }
            else
            {
                Surface(Source, Slot, bBasement ? TEXT("BasementWall") :
                    bUpper ? TEXT("Plaster") : TEXT("StoneWall"), true);
            }
            break;
        case 0x080007E3: case 0x0800074C: Surface(Source, Slot, TEXT("Surface_6")); break;
        case 0x080005AB: Surface(Source, Slot, TEXT("Rug"), true); break;
        default: break;
        }
    }
    const TCHAR* Name = nullptr;
    switch (Shape)
    {
    case 0x033D0000: Name = TEXT("ceiling_main"); break;
    case 0x033D0002: Name = TEXT("ceiling_wing_north"); break;
    case 0x033D0003: Name = TEXT("ceiling_wing_link"); break;
    case 0x033D0004: Name = TEXT("ceiling_wing_south"); break;
    case 0x033D0008: Name = TEXT("basement_cap"); break;
    case 0x033D000C: Name = TEXT("upper_cross"); break;
    case 0x033D000E: Name = TEXT("upper_wing"); break;
    default: break;
    }
    if (Name) { Piece(Source, Source, Name); }
    // A room the light slots own (#3091) keeps this torch as a required slot instead.
    if (Shape == 0x033D0004 && !FAcPrefabLightTable::Shipped().FindRoom(Shape))
    {
        // South wing: the wall beside the cellar stair and exterior door.
        // Tavern kit faces +Y; its backplate sits just inside the stone face.
        UAcHoltburgPresentationComponent::AddWallTorch(Source,
            FTransform(FVector(-922.0, -760.1, 155.0)));
    }
    Source.ComponentTags.Add(TEXT("GeneralStoreAttached"));
}

void AcGeneralStore::AttachStructure(UStaticMeshComponent& Source, uint32 Shape, uint32 ModelId)
{
    if (!IsRoom(Shape)) { return; }
    if (ModelId == 0x01000BC9)
    {
        Surface(Source, Source.GetMaterialIndex(TEXT("surface_0x0800074C")), TEXT("Surface_6"));
    }
}

void AcGeneralStore::AttachStairs(UStaticMeshComponent& Source, uint32 ModelId)
{
    if (!IsStair(ModelId)) { return; }
    // Shared setup identities, independent of the room family or town. Both keep
    // their source geometry/collision; only their coordinate frames differ.
    const TCHAR* Path = ModelId == 0x02000278
        ? TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/M_StraightStairs")
        : TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_Stairs");
    UMaterialInterface* StairMaterial = AcTownDecorationAssets::Resolve<UMaterialInterface>(Path);
    if (!StairMaterial) { return; }
    for (const TCHAR* Slot : {TEXT("surface_0x080002D2"), TEXT("surface_0x08000753"),
        TEXT("surface_0x0800032A"), TEXT("surface_0x080007D8")})
    {
        UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Slot), StairMaterial);
    }
}

bool AcGeneralStore::IsLightAboveBasement(const FAcScenePlacement& Light, const FAcScenePlacement& Building)
{
    if (Building.ModelId != ExteriorId) { return false; }
    // Both placements are in the same block's AC frame. Reflect the inverse-rotated
    // displacement into the prefab's UE centimetres; no absolute-world coordinates.
    const FVector Delta = Building.AcRot.Inverse().RotateVector(Light.AcPos - Building.AcPos) * 100.0;
    const FVector Local(Delta.X, -Delta.Y, Delta.Z);
    if (Local.Z < 0 || Local.Z > 280) { return false; }
    return (Local.X >= -1172 && Local.X <= 212 && Local.Y >= -1262 && Local.Y <= 12) ||
        (Local.X >= 198 && Local.X <= 372 && Local.Y >= -1012 && Local.Y <= -188);
}

float AcGeneralStore::LightSourceRadius(const AActor* Owner, float Radius)
{
    // An emitter wider than the floor is thick wraps light around it into the basement.
    // Keep the lamp's intensity/range; constrain only fixtures above this prefab's cellar.
    return Owner && Owner->ActorHasTag(BasementLightTag) ? FMath::Min(Radius, 25.0f) : Radius;
}
