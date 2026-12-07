#include "AcCottageInterior.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcHoltburgSurrounds.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "GameFramework/Actor.h"

namespace
{
    const FString CottageRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/Interior/");

    UMaterialInterface* CottageMaterial(const TCHAR* Name)
    {
        return AcTownDecorationAssets::Resolve<UMaterialInterface>(*(CottageRoot + TEXT("M_") + Name));
    }

    // Room and timber pieces dress a cell that stays drawn with the kit's surfaces and stays the
    // room's Lumen proxy, so they add no distance field or cards of their own (#4127, as #4111).
    void CottagePiece(UStaticMeshComponent& Source, const TCHAR* Name)
    {
        UAcHoltburgPresentationComponent::AddMesh(Source, Source,
            AcTownDecorationAssets::Resolve<UStaticMesh>(*(CottageRoot + TEXT("SM_") + Name)), EAcPresentationLighting::SourceProxy);
    }
}

bool AcCottageInterior::AttachExterior(UStaticMeshComponent& Source, uint32 Model)
{
    if (Model != ExteriorId || !Source.GetOwner() || !Source.GetStaticMesh()) { return false; }
    if (Source.ComponentHasTag(TEXT("CottageExteriorAttached"))) { return true; }
    const auto* Data = AcTownDecorationAssets::Resolve<UAcHoltburgSurrounds>(
        TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/DA_Cottage"));
    if (!Data || Data->GetParts().Num() != 1) { return true; }
    const auto& Part = Data->GetParts()[0];
    UStaticMeshComponent* Visual = &Source;
    TInlineComponentArray<UStaticMeshComponent*> Components(Source.GetOwner());
    for (auto* Candidate : Components)
    {
        if (Candidate->ComponentHasTag(TEXT("HoltburgBuildingDetail"))) { Visual = Candidate; break; }
    }
    if (!Part.Mesh) { return true; }
    for (const auto& Surface : Part.Surfaces)
    {
        if (!Surface.Material || Surface.Slot < 0 || Surface.Slot >= Visual->GetNumMaterials()) { return true; }
    }
    for (UStaticMesh* Mesh : Part.Additions) { if (!Mesh) { return true; } }
    UAcHoltburgPresentationComponent::AddMesh(Source, *Visual, Part.Mesh, EAcPresentationLighting::RetainSource);
    for (const auto& Surface : Part.Surfaces)
    { UAcHoltburgPresentationComponent::AddSurface(*Visual, Surface.Slot, Surface.Material); }
    for (UStaticMesh* Mesh : Part.Additions) { UAcHoltburgPresentationComponent::AddMesh(Source, *Visual, Mesh, EAcPresentationLighting::RetainSource); }
    Source.ComponentTags.Add(TEXT("CottageExteriorAttached"));
    return true;
}

void AcCottageInterior::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
    const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
    if (!IsRoom(Shape) || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("CottageInteriorAttached"))) { return; }
    for (const auto& Entry : Slots)
    {
        if (!Surfaces.IsValidIndex(Entry.Value)) { continue; }
        UMaterialInterface* Material = nullptr;
        switch (Surfaces[Entry.Value])
        {
        case 0x080001A5:
            Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(
                TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_StoneFloor")); break;
        case 0x08000371: Material = CottageMaterial(TEXT("wall")); break;
        case 0x080005AB: Material = CottageMaterial(TEXT("rug")); break;
        case 0x080007E3:
            Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(
                TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_Plaster")); break;
        default: break;
        }
        UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Entry.Key), Material);
    }
    if (Shape == 0x03480000) { CottagePiece(Source, TEXT("lower")); }
    if (Shape == 0x03480001) { CottagePiece(Source, TEXT("roof")); }
    Source.ComponentTags.Add(TEXT("CottageInteriorAttached"));
}

void AcCottageInterior::AttachStructure(UStaticMeshComponent& Source, uint32 Model)
{
    if (!IsTimber(Model) || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("CottageTimberAttached"))) { return; }
    const bool bTruss = Model == 0x01000BC6;
    UMaterialInterface* Material = CottageMaterial(bTruss ? TEXT("truss") : TEXT("post"));
    if (!Material) { return; }
    for (const TCHAR* Slot : {TEXT("surface_0x0800010B"), TEXT("surface_0x08000133")})
    {
        UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Slot), Material);
    }
    CottagePiece(Source, bTruss ? TEXT("truss_iron") : TEXT("post_iron"));
    CottagePiece(Source, bTruss ? TEXT("truss_fitting") : TEXT("post_fitting"));
    Source.ComponentTags.Add(TEXT("CottageTimberAttached"));
}
