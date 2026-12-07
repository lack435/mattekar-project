#include "AcHoltburgDetailMesh.h"
#include "AcDungeonAmbientChannels.h"
#include "AcMeshTextureDensity.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProceduralMeshComponent.h"
#include "RenderUtils.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "Util/AcMeshCollision.h"

static FName DetailSlotName(int32 Slot)
{
    return FName(*FString::Printf(TEXT("detail_%d"), Slot));
}

bool AcHoltburgDetailMesh::BuildDescription(TConstArrayView<FProcMeshSection> Sections, FMeshDescription& OutDescription)
{
    OutDescription.Empty();
    FStaticMeshAttributes Attributes(OutDescription);
    Attributes.Register();
    auto Positions = Attributes.GetVertexPositions();
    auto Normals = Attributes.GetVertexInstanceNormals();
    auto Tangents = Attributes.GetVertexInstanceTangents();
    auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    auto Colors = Attributes.GetVertexInstanceColors();
    auto Uvs = Attributes.GetVertexInstanceUVs();
    Uvs.SetNumChannels(4);
    for (int32 Slot = 0; Slot < Sections.Num(); ++Slot)
    {
        const FProcMeshSection& Section = Sections[Slot];
        if (Section.ProcIndexBuffer.Num() % 3 != 0) { return false; }
        // Keep section identity even when two slots share a material (the eave audition
        // addresses sections). UE's generic PMC conversion merges identical materials.
        const FPolygonGroupID Group = OutDescription.CreatePolygonGroup();
        Attributes.GetPolygonGroupMaterialSlotNames()[Group] = DetailSlotName(Slot);
        TArray<FVertexID> Vertices;
        Vertices.Reserve(Section.ProcVertexBuffer.Num());
        for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
        {
            const FVertexID Id = OutDescription.CreateVertex();
            Positions[Id] = FVector3f(Vertex.Position);
            Vertices.Add(Id);
        }
        for (int32 Offset = 0; Offset < Section.ProcIndexBuffer.Num(); Offset += 3)
        {
            TArray<FVertexInstanceID, TFixedAllocator<3>> Triangle;
            for (int32 Corner = 0; Corner < 3; ++Corner)
            {
                const uint32 Index = Section.ProcIndexBuffer[Offset + Corner];
                if (Index >= static_cast<uint32>(Vertices.Num())) { return false; }
                const FProcMeshVertex& Vertex = Section.ProcVertexBuffer[Index];
                const FVertexInstanceID Id = OutDescription.CreateVertexInstance(Vertices[Index]);
                Normals[Id] = FVector3f(Vertex.Normal);
                Tangents[Id] = FVector3f(Vertex.Tangent.TangentX);
                Signs[Id] = Vertex.Tangent.bFlipTangentY ? -1.0f : 1.0f;
                Colors[Id] = FVector4f(FLinearColor(Vertex.Color));
                Uvs.Set(Id, 0, FVector2f(Vertex.UV0));
                Uvs.Set(Id, 1, FVector2f(Vertex.UV1));
                Uvs.Set(Id, 2, FVector2f(Vertex.UV2));
                Uvs.Set(Id, 3, FVector2f(Vertex.UV3));
                Triangle.Add(Id);
            }
            OutDescription.CreateTriangle(Group, Triangle);
        }
    }
    return OutDescription.Triangles().Num() > 0;
}

static bool IsIndexBufferVariantEnabled(const TCHAR* Name)
{
    const TConsoleVariableData<int32>* Variable = IConsoleManager::Get().FindTConsoleVariableDataInt(Name);
    return Variable && Variable->GetValueOnAnyThread() != 0;
}

static uint32 DetailVertexHash(const FStaticMeshBuildVertex& Vertex, int32 Channels)
{
	uint32 Hash = HashCombineFast(GetTypeHash(Vertex.Position), GetTypeHash(Vertex.TangentX));
	Hash = HashCombineFast(Hash, GetTypeHash(Vertex.TangentY));
	Hash = HashCombineFast(Hash, GetTypeHash(Vertex.TangentZ));
	Hash = HashCombineFast(Hash, GetTypeHash(Vertex.Color));
	for (int32 Channel = 0; Channel < Channels; ++Channel)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Vertex.UVs[Channel]));
	}
	return Hash;
}

static bool AreDetailVerticesEqual(const FStaticMeshBuildVertex& A, const FStaticMeshBuildVertex& B, int32 Channels)
{
	if (A.Position != B.Position || A.TangentX != B.TangentX || A.TangentY != B.TangentY ||
		A.TangentZ != B.TangentZ || A.Color != B.Color) { return false; }
	for (int32 Channel = 0; Channel < Channels; ++Channel)
	{
		if (A.UVs[Channel] != B.UVs[Channel]) { return false; }
	}
	return true;
}

// The fill of UStaticMesh::BuildFromMeshDescription (the runtime fast build), which is a member
// only to resolve section materials by slot name. Here section N draws slot N, as BuildDescription
// names group N detail_N, so the fill needs no UObject and runs on the worker that generated the
// geometry. Building a 20k-triangle building this way on the game thread cost 11-16 ms (#1864).
// Group N draws slot FirstSlot + N.
static bool BuildDetailLod(const FMeshDescription& Description, int32 FirstSlot, FStaticMeshLODResources& Lod)
{
    const int32 NumVertexInstances = Description.VertexInstances().GetArraySize();
    const int32 NumTriangles = Description.Triangles().Num();
    if (NumVertexInstances == 0 || NumTriangles == 0) { return false; }
    FStaticMeshConstAttributes Attributes(Description);
    const auto Positions = Attributes.GetVertexPositions();
    const auto Normals = Attributes.GetVertexInstanceNormals();
    const auto Tangents = Attributes.GetVertexInstanceTangents();
    const auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    const auto Colors = Attributes.GetVertexInstanceColors();
    const auto Uvs = Attributes.GetVertexInstanceUVs();

    TArray<FStaticMeshBuildVertex> BuildVertices;
    BuildVertices.Reserve(NumVertexInstances);
    TArray<uint32> VertexIndices;
    VertexIndices.SetNumZeroed(NumVertexInstances);
    TMap<uint32, int32> FirstByHash;
    TArray<int32> NextByHash;
    bool bHasVertexColors = false;
    for (const FVertexInstanceID Id : Description.VertexInstances().GetElementIDs())
    {
        FStaticMeshBuildVertex Vertex;
        Vertex.CurveRadius = 0.0f;
        Vertex.Position = Positions[Description.GetVertexInstanceVertex(Id)];
        Vertex.TangentX = Tangents[Id];
        Vertex.TangentY = FVector3f::CrossProduct(Normals[Id], Tangents[Id]).GetSafeNormal() * Signs[Id];
        Vertex.TangentZ = Normals[Id];
        for (int32 Channel = 0; Channel < Uvs.GetNumChannels(); ++Channel)
        {
            Vertex.UVs[Channel] = Uvs.Get(Id, Channel);
        }
        const FLinearColor Color(Colors[Id]);
        Vertex.Color = Color != FLinearColor::White ? Color.ToFColor(true) : FColor::White;
        bHasVertexColors |= Color != FLinearColor::White;
        // A clipped donor repeats corners at triangle boundaries. Preserve every
        // render attribute while sharing identical vertices instead of uploading
        // one full vertex per triangle corner (millions for a lush dungeon cell).
        const uint32 Hash = DetailVertexHash(Vertex, Uvs.GetNumChannels());
        const int32* First = FirstByHash.Find(Hash);
        int32 Match = First ? *First : INDEX_NONE;
        while (Match != INDEX_NONE && !AreDetailVerticesEqual(BuildVertices[Match], Vertex, Uvs.GetNumChannels()))
        {
            Match = NextByHash[Match];
        }
        if (Match == INDEX_NONE)
        {
            Match = BuildVertices.Add(Vertex);
            NextByHash.Add(First ? *First : INDEX_NONE);
            FirstByHash.Add(Hash, Match);
        }
        VertexIndices[Id.GetValue()] = static_cast<uint32>(Match);
    }

    Lod.IndexBuffer.TrySetAllowCPUAccess(true);
    Lod.VertexBuffers.PositionVertexBuffer.Init(BuildVertices);
    FStaticMeshVertexBufferFlags VertexBufferFlags;
    VertexBufferFlags.bNeedsCPUAccess = true;
    VertexBufferFlags.bUseBackwardsCompatibleF16TruncUVs = false;
    Lod.VertexBuffers.StaticMeshVertexBuffer.Init(BuildVertices, Uvs.GetNumChannels(), VertexBufferFlags);
    if (bHasVertexColors)
    {
        Lod.VertexBuffers.ColorVertexBuffer.Init(BuildVertices);
    }
    else
    {
        Lod.VertexBuffers.ColorVertexBuffer.InitFromSingleColor(FColor::White, BuildVertices.Num());
    }

    TArray<uint32> Indices;
    Indices.SetNumZeroed(NumTriangles * 3);
    int32 Cursor = 0;
    uint32 MaxVertexIndex = 0;
    for (const FPolygonGroupID Group : Description.PolygonGroups().GetElementIDs())
    {
        if (Description.GetNumPolygonGroupPolygons(Group) == 0) { continue; }
        FStaticMeshSection& Section = Lod.Sections.AddDefaulted_GetRef();
        Section.FirstIndex = Cursor;
        Section.MinVertexIndex = TNumericLimits<uint32>::Max();
        Section.MaxVertexIndex = 0;
        for (const FTriangleID Triangle : Description.GetPolygonGroupTriangles(Group))
        {
            for (const FVertexInstanceID Corner : Description.GetTriangleVertexInstances(Triangle))
            {
                const uint32 Index = VertexIndices[Corner.GetValue()];
                Section.MinVertexIndex = FMath::Min(Section.MinVertexIndex, Index);
                Section.MaxVertexIndex = FMath::Max(Section.MaxVertexIndex, Index);
                Indices[Cursor++] = Index;
            }
            ++Section.NumTriangles;
        }
        Section.MaterialIndex = FirstSlot + Group.GetValue();
        Section.bEnableCollision = true;
        Section.bCastShadow = true;
        MaxVertexIndex = FMath::Max(MaxVertexIndex, Section.MaxVertexIndex);
    }
    const EIndexBufferStride::Type Stride = MaxVertexIndex > TNumericLimits<uint16>::Max()
        ? EIndexBufferStride::Force32Bit : EIndexBufferStride::Force16Bit;
    Lod.IndexBuffer.SetIndices(Indices, Stride);
    Lod.bHasColorVertexData = true; // as the engine fill leaves it

    const bool bDepthOnly = IsIndexBufferVariantEnabled(TEXT("r.SupportDepthOnlyIndexBuffers"));
    TArray<uint32> DepthOnlyIndices;
    if (bDepthOnly)
    {
        // Retain the description's position-only sharing through the render-vertex remap.
        TArray<uint32> DepthVertices;
        DepthVertices.SetNumUninitialized(BuildVertices.Num());
        for (const FVertexInstanceID Id : Description.VertexInstances().GetElementIDs())
        {
            const FVertexInstanceID First = Description.GetVertexVertexInstanceIDs(Description.GetVertexInstanceVertex(Id))[0];
            DepthVertices[VertexIndices[Id.GetValue()]] = VertexIndices[First.GetValue()];
        }
        DepthOnlyIndices = Indices;
        for (uint32& Index : DepthOnlyIndices)
        {
            Index = DepthVertices[Index];
        }
        Lod.bHasDepthOnlyIndices = true;
        Lod.DepthOnlyIndexBuffer.SetIndices(DepthOnlyIndices, Stride);
        Lod.DepthOnlyNumTriangles = DepthOnlyIndices.Num() / 3;
    }
    if (IsIndexBufferVariantEnabled(TEXT("r.SupportReversedIndexBuffers")))
    {
        const auto Reverse = [](TArray<uint32> Source)
        {
            for (int32 Offset = 0; Offset < Source.Num(); Offset += 3) { Swap(Source[Offset], Source[Offset + 2]); }
            return Source;
        };
        Lod.AdditionalIndexBuffers = new FAdditionalStaticMeshIndexBuffers();
        Lod.bHasReversedIndices = true;
        Lod.AdditionalIndexBuffers->ReversedIndexBuffer.SetIndices(Reverse(Indices), Stride);
        if (bDepthOnly)
        {
            Lod.bHasReversedDepthOnlyIndices = true;
            Lod.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer.SetIndices(Reverse(DepthOnlyIndices), Stride);
        }
    }
    return true;
}

AcHoltburgDetailMesh::FRenderData AcHoltburgDetailMesh::BuildRenderData(const FMeshDescription& Description, int32 MaterialCount)
{
    const FMeshDescription* Descriptions[] = {&Description};
    return BuildRenderData(MakeArrayView(Descriptions), MaterialCount);
}

AcHoltburgDetailMesh::FRenderData AcHoltburgDetailMesh::BuildRenderData(TConstArrayView<const FMeshDescription*> Descriptions, int32 MaterialCount)
{
    for (const FMeshDescription* Description : Descriptions)
    {
        if (!Description || Description->PolygonGroups().Num() != MaterialCount) { return FRenderData(); }
    }
    TArray<int32> FirstSlots;
    FirstSlots.Init(0, Descriptions.Num());
    return BuildRenderData(Descriptions, FirstSlots, MaterialCount);
}

AcHoltburgDetailMesh::FRenderData AcHoltburgDetailMesh::BuildRenderData(TConstArrayView<const FMeshDescription*> Descriptions,
    TConstArrayView<int32> FirstSlots, int32 SlotCount)
{
    FRenderData Result;
    if (Descriptions.IsEmpty() || Descriptions.Num() > MAX_STATIC_MESH_LODS || FirstSlots.Num() != Descriptions.Num()) { return Result; }
    for (int32 Index = 0; Index < Descriptions.Num(); ++Index)
    {
        if (!Descriptions[Index] || FirstSlots[Index] < 0 ||
            FirstSlots[Index] + Descriptions[Index]->PolygonGroups().Num() > SlotCount) { return Result; }
    }
    TUniquePtr<FStaticMeshRenderData> RenderData = MakeUnique<FStaticMeshRenderData>();
    RenderData->AllocateLODResources(Descriptions.Num());
    for (int32 Index = 0; Index < Descriptions.Num(); ++Index)
    {
        if (!BuildDetailLod(*Descriptions[Index], FirstSlots[Index], RenderData->LODResources[Index])) { return Result; }
        RenderData->ScreenSize[Index].Default = FMath::Pow(0.5f, Index);
    }
    RenderData->Bounds = Descriptions[0]->GetBounds();
    // A slot's density spans every level that draws it (slot N at every level for the shared layout), as the
    // engine averages a material's sections.
    for (int32 Slot = 0; Slot < SlotCount; ++Slot)
    {
        float WeightedDensity = 0.0f;
        float Weight = 0.0f;
        for (int32 Index = 0; Index < Descriptions.Num(); ++Index)
        {
            const int32 Group = Slot - FirstSlots[Index];
            if (Group >= 0 && Group < Descriptions[Index]->PolygonGroups().Num())
            {
                AcMeshTextureDensity::Accumulate(*Descriptions[Index], Group, WeightedDensity, Weight);
            }
        }
        Result.UVChannels.Add(AcMeshTextureDensity::Measured(WeightedDensity, Weight));
    }
    Result.Mesh = MoveTemp(RenderData);
    return Result;
}

UStaticMesh* AcHoltburgDetailMesh::Create(UObject* Outer, FRenderData RenderData, TConstArrayView<UMaterialInterface*> Materials,
    bool bRayTracing, TConstArrayView<FName> SlotNames)
{
    if (!RenderData.IsValid() || RenderData.Mesh->LODResources.IsEmpty()) { return nullptr; }
    for (const FStaticMeshLODResources& Lod : RenderData.Mesh->LODResources)
    {
        for (const FStaticMeshSection& Section : Lod.Sections)
        {
            if (!Materials.IsValidIndex(Section.MaterialIndex)) { return nullptr; }
        }
    }
    UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer, NAME_None, RF_Transient);
    for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
    {
        FStaticMaterial Material(Materials[Slot], SlotNames.IsValidIndex(Slot) ? SlotNames[Slot] : DetailSlotName(Slot));
        Material.UVChannelData = RenderData.UVChannels.IsValidIndex(Slot)
            ? RenderData.UVChannels[Slot] : AcMeshTextureDensity::Measured(0.0f, 0.0f);
        Mesh->GetStaticMaterials().Add(MoveTemp(Material));
    }
    // Preserve the generator's basis and colors; no normal/tangent recomputation.
    Mesh->bAllowCPUAccess = true; // reversible editor geometry auditions
    // What UStaticMesh::BuildFromMeshDescriptions does around its fill for a new fast-built mesh
    // (the runtime path FAcRuntimeStaticMesh::CreateTransient also takes), minus the fill itself.
    Mesh->NeverStream = true;
    Mesh->bDoFastBuild = true;
    Mesh->SetRenderData(MoveTemp(RenderData.Mesh));
#if WITH_EDITOR
    // Editor InitResources resolves section info and recomputes LOD thresholds from
    // source models. Seed those before initialization so prepared data survives it.
    if (Mesh->GetRenderData()->LODResources.Num() > 1)
    {
        Mesh->SetAutoComputeLODScreenSize(false);
        Mesh->SetNumSourceModels(Mesh->GetRenderData()->LODResources.Num());
        for (int32 LodIndex = 0; LodIndex < Mesh->GetRenderData()->LODResources.Num(); ++LodIndex)
        {
            Mesh->GetSourceModel(LodIndex).ScreenSize = Mesh->GetRenderData()->ScreenSize[LodIndex];
        }
    }
    for (int32 LodIndex = 0; LodIndex < Mesh->GetRenderData()->LODResources.Num(); ++LodIndex)
    {
        const FStaticMeshSectionArray& Sections = Mesh->GetRenderData()->LODResources[LodIndex].Sections;
        for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
        {
            FMeshSectionInfo Info;
            Info.MaterialIndex = Sections[SectionIndex].MaterialIndex;
            Info.bEnableCollision = Sections[SectionIndex].bEnableCollision;
            Info.bCastShadow = Sections[SectionIndex].bCastShadow;
            Mesh->GetSectionInfoMap().Set(LodIndex, SectionIndex, Info);
        }
    }
#endif
    Mesh->bSupportRayTracing = Mesh->bSupportRayTracing && bRayTracing;
#if WITH_EDITOR
    const bool bBuildRayTracing = Mesh->bSupportRayTracing;
#else
    const bool bBuildRayTracing = Mesh->bSupportRayTracing && IsRayTracingAllowed();
#endif
    if (bBuildRayTracing)
    {
        Mesh->GetRenderData()->InitializeRayTracingRepresentationFromRenderingLODs();
    }
    // Headless runs keep the CPU data and skip RHI resources, as the engine build does.
    if (FApp::CanEverRender())
    {
        Mesh->InitResources();
    }
    else
    {
        Mesh->UpdateUVChannelData(false);
    }
    Mesh->CalculateExtendedBounds();
    Mesh->CreateBodySetup();
    Mesh->GetBodySetup()->InvalidatePhysicsData();
    return Mesh;
}

UStaticMesh* AcHoltburgDetailMesh::Build(UProceduralMeshComponent& Sections)
{
    TArray<FProcMeshSection> Copies;
    TArray<UMaterialInterface*> Materials;
    for (int32 Slot = 0; Slot < Sections.GetNumSections(); ++Slot)
    {
        const FProcMeshSection* Section = Sections.GetProcMeshSection(Slot);
        if (!Section) { return nullptr; }
        Copies.Add(*Section);
        Materials.Add(Sections.GetMaterial(Slot));
    }
    FMeshDescription Description;
    if (!BuildDescription(Copies, Description)) { return nullptr; }
    return Create(Sections.GetOuter(), BuildRenderData(Description, Materials.Num()), Materials);
}

UStaticMeshComponent* AcHoltburgDetailMesh::Attach(UStaticMeshComponent& Source, UStaticMesh& Mesh)
{
    UStaticMeshComponent* Detail = NewObject<UStaticMeshComponent>(Source.GetOwner(), NAME_None, RF_Transient);
    Detail->SetupAttachment(&Source);
    Detail->SetMobility(EComponentMobility::Static);
    Detail->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Detail->SetGenerateOverlapEvents(false);
    Detail->SetCanEverAffectNavigation(false);
    Detail->bCastShadowAsTwoSided = true;
    // The original shell remains the sole collision / Lumen representation.
    Detail->bAffectDistanceFieldLighting = false;
    Detail->bAffectDynamicIndirectLighting = false;
    Detail->ComponentTags.Add(TEXT("HoltburgBuildingDetail"));
    if (!AcDungeonAmbientChannels::IsInDungeonCell(Source))
    {
        AcDungeonAmbientChannels::SelectArchitecture(*Detail);
    }
    Detail->ComponentTags.Add(AcUtil::NoCameraCollisionTag);
    Detail->SetStaticMesh(&Mesh);
    const TArray<float>& PrimitiveData = Source.GetCustomPrimitiveData().Data;
    for (int32 Index = 0; Index < PrimitiveData.Num(); ++Index)
    {
        Detail->SetCustomPrimitiveDataFloat(Index, PrimitiveData[Index]);
    }
    Detail->SetBoundsScale(1.02f);
    return Detail;
}
