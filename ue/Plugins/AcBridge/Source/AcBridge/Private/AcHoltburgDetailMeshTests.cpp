#include "AcHoltburgDetailMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MattekarRenditionCatalog.h"
#include "MaterialDomain.h"
#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "RenderingThread.h"
#include "Async/Async.h"
#include "AcWallReliefDepth.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "Util/AcMeshCollision.h"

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

    // A body cooked on a worker is the one the engine cooks from the same level.
    const auto CreateWithBody = [&Description, &Slots](bool bWorker)
    {
        AcHoltburgDetailMesh::FRenderData Data = AcHoltburgDetailMesh::BuildRenderData(Description, 2);
        if (bWorker) { Async(EAsyncExecution::ThreadPool, [&Data]() { AcHoltburgDetailMesh::CookCollision(Data, 0); }).Wait(); }
        UStaticMesh* WithBody = AcHoltburgDetailMesh::Create(GetTransientPackage(), MoveTemp(Data), Slots);
        AcUtil::PrepareCameraBodySetup(WithBody);
        return WithBody->GetBodySetup();
    };
    UBodySetup* Cooked = CreateWithBody(true);
    UBodySetup* Expected = CreateWithBody(false);
    TestTrue(TEXT("a mesh with a worker's body has it at once"), Cooked->bCreatedPhysicsMeshes);
    TestFalse(TEXT("the other still has to cook"), Expected->bCreatedPhysicsMeshes);
    Expected->CreatePhysicsMeshes();
    if (TestEqual(TEXT("one triangle mesh each"), Cooked->TriMeshGeometries.Num(), 1) &&
        TestEqual(TEXT("the engine's too"), Expected->TriMeshGeometries.Num(), 1))
    {
        const Chaos::FTriangleMeshImplicitObject& Ours = *Cooked->TriMeshGeometries[0];
        const Chaos::FTriangleMeshImplicitObject& Theirs = *Expected->TriMeshGeometries[0];
        TestEqual(TEXT("the same triangles"), Ours.Elements().GetNumTriangles(), Theirs.Elements().GetNumTriangles());
        TestEqual(TEXT("the same corners"), Ours.Particles().Size(), Theirs.Particles().Size());
        for (int32 Face = 0; Face < Ours.Elements().GetNumTriangles(); ++Face)
        {
            TestTrue(TEXT("facing the same way"), Ours.GetFaceNormal(Face).Equals(Theirs.GetFaceNormal(Face)));
            TestEqual(TEXT("with the same material"), Ours.GetMaterialIndex(Face), Theirs.GetMaterialIndex(Face));
        }
        TestEqual(TEXT("and for queries only"), Ours.GetDoCollide(), Theirs.GetDoCollide());
        // Counted by its triangles, not by writing the body into memory (#9328).
        UObject* const Owner = Expected->GetOuter();
        const uint64 WithBody = FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Owner);
        const uint64 Body = FMattekarRenditionCachePolicy::EstimateTriangleMeshBytes(Theirs);
        TestTrue(TEXT("a mesh's size counts its triangles"), Body > 0 && WithBody > Body);
        Expected->TriMeshGeometries.Reset();
        TestEqual(TEXT("which are the difference without them"),
            WithBody - FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Owner), Body);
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
    // A generated dungeon room keeps in RAM only the triangles that are read there (#9608).
    const FMeshDescription* Levels[3] = {&SquareDescription, &SquareDescription, &SquareDescription};
    const AcHoltburgDetailMesh::FRenderData Kept = AcHoltburgDetailMesh::BuildRenderData(Levels, 1);
    UStaticMesh* Trimmed = AcHoltburgDetailMesh::Create(GetTransientPackage(),
        AcHoltburgDetailMesh::BuildRenderData(Levels, 1, AcHoltburgDetailMesh::ECpuCopy::Shape), SquareSlots);
    if (TestTrue(TEXT("three whole levels built"), Kept.IsValid()) && TestNotNull(TEXT("trimmed mesh created"), Trimmed))
    {
        for (int32 Index = 0; Index < 3; ++Index)
        {
            const FStaticMeshLODResources& Whole = Kept.Mesh->LODResources[Index];
            TestTrue(TEXT("a whole level keeps everything"), Whole.IndexBuffer.GetAllowCPUAccess() &&
                Whole.VertexBuffers.PositionVertexBuffer.GetAllowCPUAccess() &&
                Whole.VertexBuffers.StaticMeshVertexBuffer.GetAllowCPUAccess() &&
                Whole.VertexBuffers.ColorVertexBuffer.GetAllowCPUAccess());
            const FStaticMeshLODResources& Level = Trimmed->GetRenderData()->LODResources[Index];
            const bool bKept = Index != 1;
            TestEqual(TEXT("the first and last level keep their indices"), Level.IndexBuffer.GetAllowCPUAccess(), bKept);
            TestEqual(TEXT("and their positions"), Level.VertexBuffers.PositionVertexBuffer.GetAllowCPUAccess(), bKept);
            TestFalse(TEXT("no level keeps its attributes"), Level.VertexBuffers.StaticMeshVertexBuffer.GetAllowCPUAccess() ||
                Level.VertexBuffers.ColorVertexBuffer.GetAllowCPUAccess());
        }
        UStaticMeshComponent* Stone = NewObject<UStaticMeshComponent>();
        Stone->SetStaticMesh(Trimmed);
        // The square lies in X and Y, so a wall whose way out is up sees it 7 cm out.
        FAcWallReliefDepth Relief(FTransform(FRotationMatrix::MakeFromXY(FVector::XAxisVector, FVector::ZAxisVector).ToQuat(),
            FVector(50, 50, -7)), FVector2D(-20, -20), FVector2D(20, 20), 5.0, -10.0, 50.0);
        Relief.Add(*Stone);
        TestTrue(TEXT("a wall mount still reads the stone"), Relief.Read() && Relief.HasRead());
        TestEqual(TEXT("where it stands"), Relief.GetDepth(0), 7.0, 0.01);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDetailMeshUploadTest,
    "Mattekar.Rendering.DetailMeshWorkerUpload",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDetailMeshUploadTest::RunTest(const FString& Parameters)
{
    const auto BuildOnWorker = []()
    {
        return Async(EAsyncExecution::ThreadPool, []()
        {
            FProcMeshSection Section;
            Section.ProcIndexBuffer = {0, 1, 2};
            for (const FVector& Position : {FVector(0, 0, 0), FVector(100, 0, 0), FVector(0, 100, 0)})
            {
                Section.ProcVertexBuffer.AddDefaulted_GetRef().Position = Position;
            }
            FMeshDescription Description;
            AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Section, 1), Description);
            AcHoltburgDetailMesh::FRenderData Data = AcHoltburgDetailMesh::BuildRenderData(Description, 1);
            AcHoltburgDetailMesh::UploadBuffers(Data);
            return Data;
        }).Consume();
    };
    AcHoltburgDetailMesh::FRenderData Data = BuildOnWorker();
    if (!TestTrue(TEXT("built on the worker"), Data.IsValid())) { return false; }
    const FStaticMeshLODResources& Lod = Data.Mesh->LODResources[0];
    // A run without a renderer has no buffers to create.
    TestEqual(TEXT("the worker created the vertex buffer"), Lod.VertexBuffers.PositionVertexBuffer.IsInitialized(), FApp::CanEverRender());
    const FRHIBuffer* const Positions = Lod.VertexBuffers.PositionVertexBuffer.VertexBufferRHI;
    const FRHIBuffer* const Indices = Lod.IndexBuffer.IndexBufferRHI;
    UMaterialInterface* const Material = UMaterial::GetDefaultMaterial(MD_Surface);
    UStaticMesh* const Mesh = AcHoltburgDetailMesh::Create(GetTransientPackage(), MoveTemp(Data), MakeArrayView(&Material, 1));
    if (!TestNotNull(TEXT("the mesh takes the data over"), Mesh)) { return false; }
    FlushRenderingCommands();
    TestTrue(TEXT("and draws from the same buffers"), Mesh->GetRenderData()->LODResources[0].VertexBuffers.PositionVertexBuffer.VertexBufferRHI == Positions &&
        Mesh->GetRenderData()->LODResources[0].IndexBuffer.IndexBufferRHI == Indices);
    Mesh->MarkAsGarbage();

    // Data no mesh took over: freeing a created buffer without releasing it first is a fatal error.
    AcHoltburgDetailMesh::FRenderData Unused = BuildOnWorker();
    Unused = AcHoltburgDetailMesh::FRenderData();
    FlushRenderingCommands();
    TestFalse(TEXT("unused data frees its buffers"), Unused.IsValid());
    return true;
}
#endif
