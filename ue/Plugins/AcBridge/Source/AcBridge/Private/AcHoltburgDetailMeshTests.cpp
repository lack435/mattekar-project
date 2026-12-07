#include "AcHoltburgDetailMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Async/Async.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "MeshDescription.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgDetailMeshTest,
    "Mattekar.Rendering.HoltburgStaticDetail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgDetailMeshTest::RunTest(const FString& Parameters)
{
    UProceduralMeshComponent* Source = NewObject<UProceduralMeshComponent>();
    TestNull(TEXT("empty geometry fails without hiding a source"), AcHoltburgDetailMesh::Build(*Source));
    FProcMeshSection Section;
    Section.ProcIndexBuffer = {0, 1, 2};
    for (int32 Index = 0; Index < 3; ++Index)
    {
        FProcMeshVertex Vertex;
        Vertex.Position = Index == 0 ? FVector(0, 0, 0) :
            (Index == 1 ? FVector(100, 0, 0) : FVector(0, 100, 0));
        Vertex.Normal = FVector(0, 0, 1);
        Vertex.Tangent = FProcMeshTangent(0, 1, 0);
        Vertex.Tangent.bFlipTangentY = true;
        Vertex.Color = FColor(64, 128, 192, 255);
        Vertex.UV0 = FVector2D(Index * .25, .5);
        Vertex.UV1 = FVector2D(.125, .25);
        Vertex.UV2 = FVector2D(.375, .5);
        Vertex.UV3 = FVector2D(.625, .75);
        Section.ProcVertexBuffer.Add(Vertex);
    }
    UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
    for (int32 Slot = 0; Slot < 2; ++Slot)
    {
        Source->SetProcMeshSection(Slot, Section);
        Source->SetMaterial(Slot, Material);
    }
    UStaticMesh* Mesh = AcHoltburgDetailMesh::Build(*Source);
    if (!TestNotNull(TEXT("static mesh built"), Mesh)) { return false; }
    const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
    TestEqual(TEXT("shared material keeps two sections"), Lod.Sections.Num(), 2);
    TestEqual(TEXT("all triangles retained"), Lod.IndexBuffer.GetNumIndices(), 6);
    // UE 5.8's fast builder allocates the full static vertex UV capacity.
    TestTrue(TEXT("all UV channels retained"), Lod.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords() >= 4u);
    for (const FStaticMeshSection& BuiltSection : Lod.Sections)
    {
        TestEqual(TEXT("material retained"), Mesh->GetStaticMaterials()[BuiltSection.MaterialIndex].MaterialInterface.Get(), Material);
        for (uint32 Corner = 0; Corner < 3; ++Corner)
        {
            const uint32 Index = Lod.IndexBuffer.GetIndex(BuiltSection.FirstIndex + Corner);
            const FProcMeshVertex& Expected = Section.ProcVertexBuffer[Corner];
            TestTrue(TEXT("position and winding retained"),
                Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Index).Equals(FVector3f(Expected.Position), .001f));
            TestTrue(TEXT("authored tangent retained"),
                Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentX(Index).Equals(FVector3f(0, 1, 0), .01f));
            TestTrue(TEXT("flipped binormal retained"),
                Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentY(Index).Equals(FVector3f(1, 0, 0), .01f));
            TestEqual(TEXT("vertex color retained"), Lod.VertexBuffers.ColorVertexBuffer.VertexColor(Index), Expected.Color);
            TestTrue(TEXT("fourth UV channel retained"),
                Lod.VertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Index, 3).Equals(FVector2f(Expected.UV3), .001f));
        }
    }
    Source->DestroyComponent();

    // Streaming fills the render data on a pool thread and only creates the mesh here.
    const FProcMeshSection Sections[2] = {Section, Section};
    FMeshDescription Description;
    if (!TestTrue(TEXT("description built"), AcHoltburgDetailMesh::BuildDescription(Sections, Description))) { return false; }
    TestFalse(TEXT("a material count that is not the group count builds nothing"),
        AcHoltburgDetailMesh::BuildRenderData(Description, 3).IsValid());
    AcHoltburgDetailMesh::FRenderData RenderData = Async(EAsyncExecution::ThreadPool,
        [&Description]() { return AcHoltburgDetailMesh::BuildRenderData(Description, 2); }).Consume();
    if (!TestTrue(TEXT("render data built on a worker"), RenderData.IsValid() && RenderData.Mesh->LODResources.Num() == 1)) { return false; }
    TestEqual(TEXT("worker render data keeps both sections"), RenderData.Mesh->LODResources[0].Sections.Num(), 2);
    TestEqual(TEXT("identical corners share GPU vertices across sections"),
        RenderData.Mesh->LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices(), 3u);
    TestEqual(TEXT("second section draws the second slot"), RenderData.Mesh->LODResources[0].Sections[1].MaterialIndex, 1);
    UMaterialInterface* Slots[2] = {Material, Material};
    TestNull(TEXT("a section without a material slot creates no mesh"),
        AcHoltburgDetailMesh::Create(GetTransientPackage(), MoveTemp(RenderData), MakeArrayView(Slots, 1)));
    RenderData = AcHoltburgDetailMesh::BuildRenderData(Description, 2);
    UStaticMesh* Created = AcHoltburgDetailMesh::Create(GetTransientPackage(), MoveTemp(RenderData), Slots);
    if (TestNotNull(TEXT("mesh created from worker render data"), Created))
    {
        TestEqual(TEXT("created mesh draws every triangle"), Created->GetRenderData()->LODResources[0].IndexBuffer.GetNumIndices(), 6);
        TestTrue(TEXT("created mesh bounds cover the triangle"), Created->GetBounds().BoxExtent.X > 45.0);
        TestNotNull(TEXT("created mesh has a body setup like an engine fast build"), Created->GetBodySetup());
        // The triangle spans 100 x 100 cm over UV0 (0..0.5, 0.5): no UV area, so the slot is
        // initialized at zero density rather than a placeholder (#3671).
        for (const FStaticMaterial& Slot : Created->GetStaticMaterials())
        {
            TestTrue(TEXT("slot streaming data is initialized"), Slot.UVChannelData.bInitialized);
            TestEqual(TEXT("a slot with no UV area has no density"), Slot.UVChannelData.LocalUVDensities[0], 0.0f);
        }
    }

    // A 100 cm square over one UV unit measures 100 cm per UV, carried from the worker to the slot.
    FProcMeshSection Square;
    Square.ProcIndexBuffer = {0, 1, 2, 0, 2, 3};
    const FVector2D Corners[4] = {FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1)};
    for (const FVector2D& Corner : Corners)
    {
        FProcMeshVertex Vertex;
        Vertex.Position = FVector(Corner.X * 100.0, Corner.Y * 100.0, 0.0);
        Vertex.Normal = FVector(0, 0, 1);
        Vertex.Tangent = FProcMeshTangent(1, 0, 0);
        Vertex.UV0 = Corner;
        Square.ProcVertexBuffer.Add(Vertex);
    }
    FMeshDescription SquareDescription;
    if (!TestTrue(TEXT("square description built"), AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Square, 1), SquareDescription))) { return false; }
    UMaterialInterface* SquareSlots[1] = {Material};
    UStaticMesh* Measured = AcHoltburgDetailMesh::Create(GetTransientPackage(),
        AcHoltburgDetailMesh::BuildRenderData(SquareDescription, 1), SquareSlots);
    if (TestNotNull(TEXT("square mesh created"), Measured))
    {
        TestEqual(TEXT("adjacent triangles reuse their two shared render vertices"),
            Measured->GetRenderData()->LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices(), 4u);
        TestEqual(TEXT("slot carries the measured UV density"),
            Measured->GetStaticMaterials()[0].UVChannelData.LocalUVDensities[0], 100.0f, 0.01f);
    }
    for (int32 Difference = 0; Difference < 3; ++Difference)
    {
        FProcMeshSection Seam = Section;
        if (Difference == 0) { Seam.ProcVertexBuffer[0].UV3.X += .25; }
        if (Difference == 1) { Seam.ProcVertexBuffer[0].Normal = FVector(1, 0, 0); }
        if (Difference == 2) { Seam.ProcVertexBuffer[0].Color.A = 77; }
        const FProcMeshSection SeamSections[] = {Section, Seam};
        FMeshDescription SeamDescription;
        if (!AcHoltburgDetailMesh::BuildDescription(SeamSections, SeamDescription)) { return false; }
        AcHoltburgDetailMesh::FRenderData SeamData = AcHoltburgDetailMesh::BuildRenderData(SeamDescription, 2);
        if (!TestTrue(TEXT("attribute seam builds"), SeamData.IsValid())) { return false; }
        const FStaticMeshLODResources& SeamLod = SeamData.Mesh->LODResources[0];
        TestEqual(TEXT("UV, hard normal and cavity seams remain split"),
            SeamLod.VertexBuffers.PositionVertexBuffer.GetNumVertices(), 4u);
        if (SeamLod.bHasDepthOnlyIndices)
        {
            for (int32 Index = 0; Index < SeamLod.DepthOnlyIndexBuffer.GetNumIndices(); ++Index)
            {
                TestTrue(TEXT("depth-only remap stays inside the welded vertex buffer"),
                    SeamLod.DepthOnlyIndexBuffer.GetIndex(Index) < SeamLod.VertexBuffers.PositionVertexBuffer.GetNumVertices());
            }
        }
    }
    return true;
}
#endif
