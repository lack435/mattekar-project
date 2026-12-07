#include "AcHoltburgPreviewLibrary.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"

UProceduralMeshComponent* UAcHoltburgPreviewLibrary::CreateBuildingDetailPreview(UStaticMeshComponent* Source)
{
    if (!Source || !Source->GetWorld() || Source->GetWorld()->WorldType != EWorldType::PIE ||
        !Source->ComponentHasTag(TEXT("HoltburgBuildingDetail"))) { return nullptr; }
    const UStaticMesh* Mesh = Source->GetStaticMesh();
    if (!Mesh || !Mesh->bAllowCPUAccess || !Mesh->GetRenderData() ||
        Mesh->GetRenderData()->LODResources.IsEmpty()) { return nullptr; }
    const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
    UProceduralMeshComponent* Preview = NewObject<UProceduralMeshComponent>(Source->GetOwner(), NAME_None, RF_Transient);
    Preview->SetupAttachment(Source);
    Preview->SetMobility(EComponentMobility::Static);
    Preview->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Preview->SetGenerateOverlapEvents(false);
    Preview->SetCanEverAffectNavigation(false);
    Preview->bCastShadowAsTwoSided = Source->bCastShadowAsTwoSided;
    Preview->bAffectDistanceFieldLighting = false;
    Preview->bAffectDynamicIndirectLighting = false;
    Preview->SetCastShadow(Source->CastShadow);
    Preview->SetVisibility(false);
    Preview->SetBoundsScale(Source->BoundsScale);
    for (int32 Slot = 0; Slot < Lod.Sections.Num(); ++Slot)
    {
        const FStaticMeshSection& Section = Lod.Sections[Slot];
        FProcMeshSection Copy;
        TMap<uint32, uint32> Remap;
        for (uint32 Offset = 0; Offset < Section.NumTriangles * 3; ++Offset)
        {
            const uint32 Index = Lod.IndexBuffer.GetIndex(Section.FirstIndex + Offset);
            uint32* Existing = Remap.Find(Index);
            if (!Existing)
            {
                FProcMeshVertex Vertex;
                Vertex.Position = FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Index));
                const FStaticMeshVertexBuffer& Buffer = Lod.VertexBuffers.StaticMeshVertexBuffer;
                const FVector3f Normal = Buffer.VertexTangentZ(Index);
                const FVector3f Tangent = Buffer.VertexTangentX(Index);
                Vertex.Normal = FVector(Normal);
                Vertex.Tangent = FProcMeshTangent(FVector(Tangent), FVector3f::DotProduct(
                    FVector3f::CrossProduct(Normal, Tangent), Buffer.VertexTangentY(Index)) < 0);
                Vertex.Color = Lod.VertexBuffers.ColorVertexBuffer.GetNumVertices() > Index
                    ? Lod.VertexBuffers.ColorVertexBuffer.VertexColor(Index) : FColor::White;
                FVector2D* Uvs[] = {&Vertex.UV0, &Vertex.UV1, &Vertex.UV2, &Vertex.UV3};
                for (uint32 Channel = 0; Channel < FMath::Min(4u, Buffer.GetNumTexCoords()); ++Channel)
                {
                    *Uvs[Channel] = FVector2D(Buffer.GetVertexUV(Index, Channel));
                }
                Copy.SectionLocalBox += Vertex.Position;
                const uint32 NewIndex = Copy.ProcVertexBuffer.Add(Vertex);
                Existing = &Remap.Add(Index, NewIndex);
            }
            Copy.ProcIndexBuffer.Add(*Existing);
        }
        Copy.bEnableCollision = false;
        Preview->SetProcMeshSection(Section.MaterialIndex, Copy);
        Preview->SetMaterial(Section.MaterialIndex, Source->GetMaterial(Section.MaterialIndex));
    }
    const TArray<float>& Data = Source->GetCustomPrimitiveData().Data;
    for (int32 Index = 0; Index < Data.Num(); ++Index) { Preview->SetCustomPrimitiveDataFloat(Index, Data[Index]); }
    Source->GetOwner()->AddInstanceComponent(Preview);
    Preview->RegisterComponent();
    return Preview;
}
