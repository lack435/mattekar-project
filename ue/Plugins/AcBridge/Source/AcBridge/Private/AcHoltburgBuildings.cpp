#include "AcHoltburgBuildings.h"
#include "AcChimneyFlues.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcRetailBuildingShells.h"
#include "AcHoltburgDetailMesh.h"
#include "AcHoltburgFrames.h"
#include "AcHoltburgTrim.h"
#include "AcHoltburgRoofClip.h"
#include "AcHoltburgThatch.h"
#include "AcWorldStreamerTypes.h"
#include "ProceduralMeshComponent.h"
#include "AcBridgeLog.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "StaticMeshResources.h"
#include "Util/AcMeshCollision.h"


int32 AcHoltburgBuildings::SurfaceRole(uint32 Surface)
{
    switch (Surface)
    {
    case 0x0800074E: case 0x080007E2: case 0x080007E3:
    case 0x080007E4: case 0x080007E5: return 1; // timber and plaster
    case 0x080001A5: case 0x08000371: case 0x080006E6: return 2; // foundation
    case 0x08000660: return 5; // shingle roof (slope-gated below)
    case 0x08000742: return 3; // plank roof
    default: return 0;
    }
}

bool AcHoltburgBuildings::IsLargeEnough(const UStaticMesh& Shell)
{
    return Shell.GetBounds().BoxExtent.GetMax() >= 450.0;
}

TSharedPtr<AcHoltburgBuildings::FShell> AcHoltburgBuildings::Capture(const UStaticMeshComponent& Source, uint8 Rendition, uint32 ModelId)
{
    const UStaticMesh* Original = Source.GetStaticMesh();
    if (!AcRetailBuildingShells::IsSharedBuilding(ModelId) ||
        Rendition != 2 || !Original || !Original->bAllowCPUAccess ||
        Source.ComponentHasTag(TEXT("HoltburgBuildingShell")) ||
        !IsLargeEnough(*Original)) { return nullptr; }
    const FStaticMeshRenderData* Render = Original->GetRenderData();
    if (!Render || Render->LODResources.IsEmpty()) { return nullptr; }
    const FStaticMeshLODResources& Lod = Render->LODResources[0];
    TSharedPtr<FShell> Shell = MakeShared<FShell>();
    if (const AcChimneyFlues::FFit* Fit = AcChimneyFlues::Find(ModelId))
    {
        if (Fit->MeshPath().ResolveObject()) { Shell->Chimney = Fit; }
    }
    Shell->SourcePath = FString::Printf(TEXT("%s (%s)"), *Source.GetPathName(), *Original->GetPathName());
    Shell->Bounds = Original->GetBounds();
    const uint32 VertexCount = Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices();
    Shell->Positions.Reserve(VertexCount);
    Shell->Normals.Reserve(VertexCount);
    Shell->Tangents.Reserve(VertexCount);
    Shell->Uvs.Reserve(VertexCount);
    for (uint32 Index = 0; Index < VertexCount; ++Index)
    {
        Shell->Positions.Add(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Index));
        Shell->Normals.Add(Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Index));
        Shell->Tangents.Add(Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentX(Index));
        Shell->Uvs.Add(Lod.VertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Index, 0));
    }
    Lod.IndexBuffer.GetCopy(Shell->Indices);
    for (const FStaticMeshSection& Section : Lod.Sections)
    {
        if (!Original->GetStaticMaterials().IsValidIndex(Section.MaterialIndex))
        {
            UE_LOG(LogAcWorldStream, Warning, TEXT("Holtburg detail skipped for %s: invalid material slot %d"),
                *Shell->SourcePath, Section.MaterialIndex);
            return nullptr;
        }
        if (Section.FirstIndex + Section.NumTriangles * 3 > static_cast<uint32>(Shell->Indices.Num()))
        {
            UE_LOG(LogAcWorldStream, Warning, TEXT("Holtburg detail skipped for %s: section exceeds its index buffer"),
                *Shell->SourcePath);
            return nullptr;
        }
        const FString Name = Original->GetStaticMaterials()[Section.MaterialIndex].MaterialSlotName.ToString();
        FShellSection Copy;
        Copy.Surface = static_cast<uint32>(FCString::Strtoui64(*Name.Right(8), nullptr, 16));
        Copy.Slot = Section.MaterialIndex;
        Copy.FirstIndex = Section.FirstIndex;
        Copy.NumTriangles = Section.NumTriangles;
        Copy.bHasMaterial = Source.GetMaterial(Section.MaterialIndex) != nullptr;
        Shell->Sections.Add(Copy);
    }
    return Shell;
}

namespace
{
    struct FDetailSection
    {
        TArray<FVector> Positions, Normals;
        TArray<FVector2D> Uvs;
        TArray<int32> Indices;
        TArray<FProcMeshTangent> Tangents;
        TArray<FColor> Colors;
    };

    struct FShellVertex { FVector3f Position, Normal, Tangent; FVector2f Uv; };
}

// Unshared triangle-list arrays to the section layout the description builder consumes.
static void ToProcSection(const FDetailSection& Section, FProcMeshSection& OutSection)
{
    OutSection.ProcVertexBuffer.Reserve(Section.Positions.Num());
    for (int32 Index = 0; Index < Section.Positions.Num(); ++Index)
    {
        FProcMeshVertex& Vertex = OutSection.ProcVertexBuffer.AddDefaulted_GetRef();
        Vertex.Position = Section.Positions[Index];
        Vertex.Normal = Section.Normals[Index];
        Vertex.Tangent = Section.Tangents[Index];
        Vertex.UV0 = Section.Uvs[Index];
        Vertex.Color = Section.Colors.IsValidIndex(Index) ? Section.Colors[Index] : FColor::White;
        OutSection.SectionLocalBox += Vertex.Position;
    }
    OutSection.ProcIndexBuffer.Reserve(Section.Indices.Num());
    for (const int32 Index : Section.Indices) { OutSection.ProcIndexBuffer.Add(static_cast<uint32>(Index)); }
    OutSection.bEnableCollision = false;
}

static TSharedPtr<AcHoltburgBuildings::FDetail> Skip(TSharedPtr<AcHoltburgBuildings::FDetail> Detail, FString Reason, bool bWarn)
{
    Detail->SkipReason = MoveTemp(Reason);
    Detail->bSkipIsWarning = bWarn;
    return Detail;
}

TSharedPtr<AcHoltburgBuildings::FDetail> AcHoltburgBuildings::Generate(const FShell& Shell)
{
    using namespace AcHoltburgBuildings;
    const double Start = FPlatformTime::Seconds();
    TSharedPtr<FDetail> Detail = MakeShared<FDetail>();
    TArray<FVector> FramePositions, FrameNormals;
    TArray<int32> FrameIndices;
    TArray<FVector2D> FrameUvs;
    TArray<FProcMeshTangent> FrameTangents;
    TArray<FColor> FrameColors;
    AcHoltburgTrim::FEdges TrimEdges;
    TArray<AcHoltburgRoofClip::FRoof> RoofFaces;
    constexpr int32 MaxBuildingTriangles = 30000;
    const auto ShellVertex = [&Shell](uint32 Index)
    {
        FShellVertex Vertex;
        Vertex.Position = Shell.Positions[Index];
        Vertex.Normal = Shell.Normals[Index];
        Vertex.Tangent = Shell.Tangents[Index];
        Vertex.Uv = Shell.Uvs[Index];
        return Vertex;
    };
    // Reserve room for roofs and framing; large shells get a coarser stone grid.
    double StoneEstimate = 0, RoofEstimate = 0;
    for (const FShellSection& Section : Shell.Sections)
    {
        const int32 EstimateRole = SurfaceRole(Section.Surface);
        if (EstimateRole != 2 && EstimateRole != 3) { continue; }
        for (uint32 T = 0; T < Section.NumTriangles; ++T)
        {
            FVector3f P[3];
            for (int32 I = 0; I < 3; ++I) { P[I] = Shell.Positions[Shell.Indices[Section.FirstIndex + T * 3 + I]]; }
            const float Edge = FMath::Max3((P[1] - P[0]).Size(), (P[2] - P[0]).Size(), (P[2] - P[1]).Size());
            if (EstimateRole == 2) { StoneEstimate += FMath::Square(FMath::CeilToDouble(Edge / 6.0)); }
            else { RoofEstimate += FMath::Square(FMath::CeilToDouble(Edge / 15.0)); }
        }
    }
    // Geometry carries the broad relief; the material carries small surface detail.
    // Leave the remainder of the 30k ceiling for source faces, framing and skirts.
    const double StoneSpacing = 6.0 * FMath::Max(1.0, FMath::Sqrt(StoneEstimate / 6000.0));
    const double RoofSpacing = 15.0 * FMath::Max(1.0, FMath::Sqrt(RoofEstimate / 3000.0));
    int32 TotalTriangles = 0;
    int32 DetailedSections = 0;
    TArray<FProcMeshSection> ProcSections;
    for (const FShellSection& Section : Shell.Sections)
    {
        const uint32 Surface = Section.Surface;
        int32 Role = SurfaceRole(Surface);
        if (Role == 5)
        {
            uint32 Sloped = 0;
            for (uint32 T = 0; T < Section.NumTriangles; ++T)
            {
                const float Z = FMath::Abs(Shell.Normals[Shell.Indices[Section.FirstIndex + T * 3]].Z);
                if (Z > 0.2f && Z < 0.95f) { ++Sloped; }
            }
            if (Sloped * 2 < Section.NumTriangles) { Role = 0; }
        }
        FSectionRecipe Recipe;
        Recipe.Role = Role;
        Recipe.Surface = Surface;
        Recipe.SourceSlot = Section.Slot;
        if (Role && Section.bHasMaterial)
        {
            Recipe.bDetailMaterial = true;
            if ((Role == 2 || Role == 5) && Section.NumTriangles > 0)
            {
                FVector P[3]; FVector2D UV[3];
                for (int32 I = 0; I < 3; ++I)
                {
                    const uint32 Index = Shell.Indices[Section.FirstIndex + I];
                    P[I] = FVector(Shell.Positions[Index]);
                    UV[I] = FVector2D(Shell.Uvs[Index]);
                }
                const FVector2D A = UV[1] - UV[0], B = UV[2] - UV[0];
                const double Det = A.X * B.Y - A.Y * B.X;
                if (FMath::Abs(Det) > 1e-8)
                {
                    const FVector U = ((P[1] - P[0]) * B.Y - (P[2] - P[0]) * A.Y) / Det;
                    const FVector V = ((P[2] - P[0]) * A.X - (P[1] - P[0]) * B.X) / Det;
                    const float Width = Role == 5 ? 30.0f : 45.0f;
                    Recipe.bHasSurfaceRepeat = true;
                    Recipe.SurfaceRepeat = FLinearColor(
                        FMath::Clamp(U.Size() / Width, 1.0, 100.0), FMath::Clamp(V.Size() / 22.0, 1.0, 100.0), 0, 0);
                }
                Recipe.StoneTrim = Surface == 0x08000371 ? 1.0f : (Surface == 0x080006E6 ? 2.0f : 0.0f);
            }
            ++DetailedSections;
        }
        FDetailSection Out;
        AcHoltburgThatch::FEdges ThatchEdges;
        for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
        {
            FShellVertex V[3];
            for (int32 Corner = 0; Corner < 3; ++Corner)
            {
                V[Corner] = ShellVertex(Shell.Indices[Section.FirstIndex + Triangle * 3 + Corner]);
            }
            FVector FaceNormal = FVector(V[0].Normal);
            // Only discard the lid from the remastered visual. The untouched
            // source shell remains the camera and gameplay collision proxy.
            if (Section.Slot == 0 && Shell.Chimney && Shell.Chimney->IsCapVertex(V[0].Position) &&
                Shell.Chimney->IsCapVertex(V[1].Position) && Shell.Chimney->IsCapVertex(V[2].Position))
            {
                Detail->OpenChimney = Shell.Chimney;
                continue;
            }
            if (Role == 5)
            {
                const FVector A(V[0].Position), B(V[1].Position), C(V[2].Position);
                FVector N = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
                if (FVector::DotProduct(N, FaceNormal) < 0) { N = -N; }
                // Two-sided retail roofs also emit an explicit downward-facing triangle.
                // Only the upper side bounds the cut volume; the reverse side would
                // remove framing below the roof and leave coplanar scraps in the plaster.
                if (N.Z > 0) { RoofFaces.Add({A, B, C, N}); }
            }
            if (Role == 1)
            {
                // Retail smooth normals can point into the roof at a gable apex.
                // Framing must project out of the actual wall plane.
                FVector Plane = FVector::CrossProduct(FVector(V[1].Position - V[0].Position),
                    FVector(V[2].Position - V[0].Position)).GetSafeNormal();
                const FVector Hint = FVector(V[0].Normal + V[1].Normal + V[2].Normal);
                if (FVector::DotProduct(Plane, Hint) < 0) { Plane = -Plane; }
                if (!Plane.IsNearlyZero())
                {
                    FaceNormal = Plane;
                    for (FShellVertex& Point : V) { Point.Normal = FVector3f(Plane); }
                }
            }
            const float MeanZ = (V[0].Position.Z + V[1].Position.Z + V[2].Position.Z) / 3.0f;
            if (Role == 3)
            {
                for (int32 I = 0; I < 3; ++I)
                {
                    const int32 J = (I + 1) % 3;
                    ThatchEdges.Add(FVector(V[I].Position), FVector(V[J].Position),
                        FVector2D(V[I].Uv), FVector2D(V[J].Uv),
                        FVector((V[0].Position + V[1].Position + V[2].Position) / 3.0f),
                        FVector(V[I].Normal), FVector(V[J].Normal));
                }
            }
            const bool bRoof = FMath::Abs(FaceNormal.Z) > 0.2 && FMath::Abs(FaceNormal.Z) < 0.95 &&
                MeanZ > Shell.Bounds.Origin.Z;
            // Thatch covers its triangulation and folds; gable framing supplies the fascia.
            if (Role == 1 || (bRoof && Role != 3))
            {
                FVector TrimNormal = FaceNormal;
                if (bRoof)
                {
                    TrimNormal = FVector::CrossProduct(FVector(V[1].Position - V[0].Position),
                        FVector(V[2].Position - V[0].Position)).GetSafeNormal();
                    if (FVector::DotProduct(TrimNormal, FaceNormal) < 0) { TrimNormal = -TrimNormal; }
                }
                const FVector TriCenter = (FVector(V[0].Position) + FVector(V[1].Position) + FVector(V[2].Position)) / 3.0;
                for (int32 I = 0; I < 3; ++I)
                {
                    const FVector A(V[I].Position), B(V[(I + 1) % 3].Position), D = B - A;
                    const bool bAxisEdge = FMath::Abs(D.Z) < D.Size() * .01 || D.Size2D() < D.Size() * .01;
                    // Low diagonal wall seams are portal/triangle cuts, not architectural edges.
                    if (bRoof || bAxisEdge || FMath::Min(A.Z, B.Z) > Shell.Bounds.Origin.Z)
                    { TrimEdges.Add(A, B, TrimNormal, bRoof, &TriCenter); }
                }
            }
            if (Role == 1)
            {
                AcHoltburgFrames::FPoint Points[3];
                for (int32 I = 0; I < 3; ++I)
                { Points[I] = {FVector(V[I].Position), FVector2D(V[I].Uv.X, 1 - V[I].Uv.Y)}; }
                AcHoltburgFrames::Append(Surface, Points, FVector(V[0].Normal), FramePositions,
                    FrameIndices, FrameNormals, FrameUvs, FrameTangents, &FrameColors);
            }
            const float Edge = FMath::Max3((V[1].Position - V[0].Position).Size(),
                (V[2].Position - V[0].Position).Size(), (V[2].Position - V[1].Position).Size());
            const int32 Steps = Role == 2 ? FMath::Clamp(FMath::CeilToInt(Edge / StoneSpacing), 1, 256) :
                (Role == 3 ? FMath::Clamp(FMath::CeilToInt(Edge / RoofSpacing), 1, 80) : 1);
            const auto Emit = [&Out, &V, Steps, Role](int32 X, int32 Y)
            {
                const float U = static_cast<float>(X) / Steps, W = static_cast<float>(Y) / Steps;
                FShellVertex P;
                P.Position = V[0].Position * (1 - U - W) + V[1].Position * U + V[2].Position * W;
                P.Normal = (V[0].Normal * (1 - U - W) + V[1].Normal * U + V[2].Normal * W).GetSafeNormal();
                P.Uv = V[0].Uv * (1 - U - W) + V[1].Uv * U + V[2].Uv * W;
                P.Tangent = (V[0].Tangent * (1 - U - W) + V[1].Tangent * U + V[2].Tangent * W).GetSafeNormal();
                FVector Position(P.Position), Normal(P.Normal);
                if (Role == 3)
                {
                    Normal = AcHoltburgThatch::SurfaceNormal(Position, Normal);
                    Position += FVector(P.Normal) * AcHoltburgThatch::Relief(Position);
                }
                Out.Indices.Add(Out.Positions.Add(Position));
                Out.Normals.Add(Normal); Out.Uvs.Add(FVector2D(P.Uv));
                Out.Tangents.Add(FProcMeshTangent(FVector(P.Tangent), true));
            };
            for (int32 Y = 0; Y < Steps; ++Y)
            {
                for (int32 X = 0; X < Steps - Y; ++X)
                {
                    Emit(X, Y); Emit(X + 1, Y); Emit(X, Y + 1);
                    if (X + Y + 1 < Steps) { Emit(X + 1, Y); Emit(X + 1, Y + 1); Emit(X, Y + 1); }
                }
            }
            if (TotalTriangles + Out.Indices.Num() / 3 + FrameIndices.Num() / 3 > MaxBuildingTriangles)
            {
                return Skip(Detail, FString::Printf(TEXT("section triangle budget %d exceeds %d"),
                    TotalTriangles + Out.Indices.Num() / 3 + FrameIndices.Num() / 3, MaxBuildingTriangles), true);
            }
        }
        const int32 BaseVertexCount = Out.Positions.Num();
        ThatchEdges.Append(Out.Positions, Out.Indices, Out.Normals, Out.Uvs, Out.Tangents);
        if (Role == 3) { AcHoltburgThatch::ShapeEave(Out.Positions, Out.Normals, BaseVertexCount); }
        if (TotalTriangles + Out.Indices.Num() / 3 + FrameIndices.Num() / 3 > MaxBuildingTriangles)
        {
            return Skip(Detail, FString::Printf(TEXT("skirt triangle budget %d exceeds %d"),
                TotalTriangles + Out.Indices.Num() / 3 + FrameIndices.Num() / 3, MaxBuildingTriangles), true);
        }
        ToProcSection(Out, ProcSections.AddDefaulted_GetRef());
        Detail->Recipes.Add(Recipe);
        TotalTriangles += Out.Indices.Num() / 3;
    }
    if (DetailedSections < 2) { return Skip(Detail, TEXT("fewer than two detailed sections"), false); }
    TrimEdges.Append(FramePositions, FrameIndices, FrameNormals, FrameUvs, FrameTangents, &FrameColors);
    AcHoltburgRoofClip::ClipWallFraming(FramePositions, FrameIndices, FrameNormals, FrameUvs, FrameTangents, RoofFaces, &FrameColors);
    if (TotalTriangles + FrameIndices.Num() / 3 > MaxBuildingTriangles)
    {
        return Skip(Detail, FString::Printf(TEXT("trim triangle budget %d exceeds %d"),
            TotalTriangles + FrameIndices.Num() / 3, MaxBuildingTriangles), true);
    }
    if (!FrameIndices.IsEmpty())
    {
        FDetailSection Frame;
        Frame.Positions = MoveTemp(FramePositions);
        Frame.Indices = MoveTemp(FrameIndices);
        Frame.Normals = MoveTemp(FrameNormals);
        Frame.Uvs = MoveTemp(FrameUvs);
        Frame.Tangents = MoveTemp(FrameTangents);
        Frame.Colors = MoveTemp(FrameColors);
        ToProcSection(Frame, ProcSections.AddDefaulted_GetRef());
        FSectionRecipe FrameRecipe;
        FrameRecipe.Role = 4;
        FrameRecipe.bDetailMaterial = true;
        Detail->Recipes.Add(FrameRecipe);
        TotalTriangles += Frame.Indices.Num() / 3;
    }
    if (!AcHoltburgDetailMesh::BuildDescription(ProcSections, Detail->Description))
    {
        return Skip(Detail, TEXT("mesh description build failed"), true);
    }
    Detail->Triangles = TotalTriangles;
    Detail->GenerateMs = (FPlatformTime::Seconds() - Start) * 1000.0;
    return Detail;
}

void AcHoltburgBuildings::PrepareMesh(FDetail& Detail)
{
    if (!Detail.SkipReason.IsEmpty()) { return; }
    const double Start = FPlatformTime::Seconds();
    Detail.RenderData = AcHoltburgDetailMesh::BuildRenderData(Detail.Description, Detail.Recipes.Num());
    Detail.Description.Empty(); // the render data carries the geometry from here
    Detail.PrepareMs = (FPlatformTime::Seconds() - Start) * 1000.0;
    if (!Detail.RenderData.IsValid())
    {
        Detail.SkipReason = TEXT("static mesh render data build failed");
        Detail.bSkipIsWarning = true;
    }
}

UStaticMesh* AcHoltburgBuildings::BuildMesh(UObject& Outer, FDetail& Detail)
{
    UMaterialInterface* Master = AcTownDecorationAssets::Resolve<UMaterialInterface>(AcTownDecorationAssets::BuildingMasterPath);
    if (!Master || !Detail.SkipReason.IsEmpty() || Detail.Recipes.IsEmpty() || !Detail.RenderData.IsValid()) { return nullptr; }
    // The asset carries the master in every slot; each installed component overrides its own
    // slots, so a mesh shared between placements never holds another actor's instances.
    TArray<UMaterialInterface*> Materials;
    Materials.Init(Master, Detail.Recipes.Num());
    return AcHoltburgDetailMesh::Create(&Outer, MoveTemp(Detail.RenderData), Materials);
}

bool AcHoltburgBuildings::Install(UStaticMeshComponent& Source, UStaticMesh& Mesh, const TArray<FSectionRecipe>& Recipes,
    UMaterialInterface& DetailMaterial, const AcChimneyFlues::FFit* OpenChimney)
{
    AActor* Owner = Source.GetOwner();
    if (!Owner || !Mesh.GetRenderData() || Mesh.GetRenderData()->LODResources.IsEmpty() ||
        Mesh.GetRenderData()->LODResources[0].Sections.Num() != Recipes.Num()) { return false; }
    UStaticMeshComponent* Detail = AcHoltburgDetailMesh::Attach(Source, Mesh);
    Detail->ComponentTags.AddUnique(AcSurfaceTier::OwnedMaterialsTag);
    for (int32 Slot = 0; Slot < Recipes.Num(); ++Slot)
    {
        const FSectionRecipe& Recipe = Recipes[Slot];
        UMaterialInterface* SourceMaterial = Recipe.SourceSlot == INDEX_NONE ? nullptr : Source.GetMaterial(Recipe.SourceSlot);
        if (!Recipe.bDetailMaterial)
        {
            Detail->SetMaterial(Slot, SourceMaterial);
            continue;
        }
        UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(&DetailMaterial, Owner);
        if (Recipe.Role == 4)
        {
            Material->SetScalarParameterValue(TEXT("BuildingRole"), 4.0f);
            Material->SetScalarParameterValue(TEXT("VFlip"), 0.0f);
        }
        else
        {
            if (SourceMaterial) { Material->CopyMaterialUniformParameters(SourceMaterial); }
            Material->SetScalarParameterValue(TEXT("BuildingRole"), static_cast<float>(Recipe.Role));
            Material->SetScalarParameterValue(TEXT("PlankCladding"), Recipe.Surface == 0x080007E4 ? 1.0f : 0.0f);
            Material->SetScalarParameterValue(TEXT("GeometricFraming"),
                Recipe.Surface == 0x0800074E || Recipe.Surface == 0x080007E3 || Recipe.Surface == 0x080007E5 ? 2.0f : 0.0f);
            if (Recipe.Role == 2 || Recipe.Role == 5)
            {
                if (Recipe.bHasSurfaceRepeat) { Material->SetVectorParameterValue(TEXT("SurfaceRepeat"), Recipe.SurfaceRepeat); }
                Material->SetScalarParameterValue(TEXT("StoneTrim"), Recipe.StoneTrim);
            }
        }
        Detail->SetMaterial(Slot, Material);
    }
    // The master's world position offset is a fixed displacement along the normal, not motion
    // (issue #1604): it must not draw the building again in the velocity pass or redraw its
    // shadow pages every frame.
    Detail->bWorldPositionOffsetWritesVelocity = false;
    Detail->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
    Owner->AddInstanceComponent(Detail);
    Detail->RegisterComponent();
    if (OpenChimney)
    {
        UStaticMesh* Crown = Cast<UStaticMesh>(OpenChimney->MeshPath().ResolveObject());
        const FTransform Fit(FRotator(0, OpenChimney->Yaw, 0), OpenChimney->Center);
        UStaticMeshComponent* Flue = UAcHoltburgPresentationComponent::AddMesh(Source, *Detail, Crown,
            EAcPresentationLighting::RetainSource, NAME_None, Fit);
        if (!Flue)
        {
            Detail->DestroyComponent();
            return false;
        }
        AcUtil::OptOutOfCameraCollision(*Flue);
    }
    Source.ComponentTags.Add(TEXT("HoltburgBuildingShell"));
    // Keep the original physics body and all source-owned placements. Only rendering changes. The
    // fast-built detail mesh carries no query body, so the hidden shell stays the camera's wall.
    Source.ComponentTags.Add(AcUtil::CameraProxyTag);
    Source.SetAffectIndirectLightingWhileHidden(true);
    Source.SetVisibility(false, false);
    Source.SetCastShadow(false);
    return true;
}
