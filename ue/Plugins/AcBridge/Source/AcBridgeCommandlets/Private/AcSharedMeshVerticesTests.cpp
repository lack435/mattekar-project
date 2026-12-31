// Issue #9560: a mesh whose triangles each carry a private UV chart holds three vertices a triangle. The shared import
// step merges them on the finishes that never read those charts, and leaves the finishes that do alone.

#include "AcSharedMeshVertices.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

static constexpr int32 GridSide = 4;
static constexpr int32 GridTriangles = 2 * GridSide * GridSide;
static constexpr int32 GridVertices = (GridSide + 1) * (GridSide + 1);

/** A 4 m grid, flat unless its normals Bend, as the kits' recipe leaves one: every triangle in a chart of its own, its tangents along the chart. */
static UStaticMesh* MakeChartedGrid(UMaterialInterface& Finish, float Bend = 0.0f)
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage());
	Mesh->GetStaticMaterials().Add(FStaticMaterial(&Finish, TEXT("Finish"), TEXT("Finish")));
	FMeshBuildSettings& Settings = Mesh->AddSourceModel().BuildSettings;
	Settings.bRecomputeNormals = false;
	Settings.bRecomputeTangents = false;
	Settings.bGenerateLightmapUVs = false;
	FMeshDescription* Description = Mesh->CreateMeshDescription(0);
	FStaticMeshAttributes Attributes(*Description);
	const FPolygonGroupID Group = Description->CreatePolygonGroup();
	Attributes.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Finish");
	TArray<FVertexID> Vertices;
	for (int32 Index = 0; Index < GridVertices; ++Index)
	{
		Vertices.Add(Description->CreateVertex());
		Attributes.GetVertexPositions()[Vertices.Last()] =
			FVector3f(100.0f * (Index % (GridSide + 1)), 100.0f * (Index / (GridSide + 1)), 0.0f);
	}
	for (int32 Index = 0; Index < GridTriangles; ++Index)
	{
		const int32 Corner = Index / 2 / GridSide * (GridSide + 1) + Index / 2 % GridSide;
		const int32 Across = Corner + GridSide + 2;
		const int32 Ends[3] = {Corner, Index % 2 ? Across : Corner + GridSide + 1, Index % 2 ? Corner + 1 : Across};
		TArray<FVertexInstanceID> Corners;
		for (int32 End = 0; End < 3; ++End)
		{
			const FVertexInstanceID Instance = Corners.Add_GetRef(Description->CreateVertexInstance(Vertices[Ends[End]]));
			const FVector3f& Position = Attributes.GetVertexPositions()[Vertices[Ends[End]]];
			const FVector3f Normal = FVector3f(Bend * (Position.X - 200.0f), Bend * (Position.Y - 200.0f), 1.0f).GetSafeNormal();
			const FVector3f Along = Index % 2 ? FVector3f::XAxisVector : FVector3f::YAxisVector;
			Attributes.GetVertexInstanceNormals()[Instance] = Normal;
			Attributes.GetVertexInstanceTangents()[Instance] = (Along - Normal * Along.Dot(Normal)).GetSafeNormal();
			Attributes.GetVertexInstanceBinormalSigns()[Instance] = 1.0f;
			Attributes.GetVertexInstanceColors()[Instance] = FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
			Attributes.GetVertexInstanceUVs().Set(Instance, 0, FVector2f(2.0f * Index + (End == 1), End == 2));
		}
		Description->CreateTriangle(Group, Corners);
	}
	Mesh->CommitMeshDescription(0);
	Mesh->Build(true);
	return Mesh;
}

/** The same grid with one continuous UV layout and tilted normals, whose tangents differ from triangle to triangle by a rounding error. */
static UStaticMesh* MakeNearlyEqualGrid(UMaterialInterface& Finish)
{
	UStaticMesh* Mesh = MakeChartedGrid(Finish);
	FMeshDescription& Description = *Mesh->GetMeshDescription(0);
	FStaticMeshAttributes Attributes(Description);
	for (const FTriangleID Triangle : Description.Triangles().GetElementIDs())
	{
		for (const FVertexInstanceID Corner : Description.GetTriangleVertexInstances(Triangle))
		{
			const FVector3f& Position = Attributes.GetVertexPositions()[Description.GetVertexInstanceVertex(Corner)];
			const FVector3f Normal = FVector3f(0.2f, 0.3f, 1.0f).GetSafeNormal();
			const FVector3f Along = FVector3f(1.0f, 0.0001f * (Triangle.GetValue() % 4), 0.0f);
			Attributes.GetVertexInstanceNormals()[Corner] = Normal;
			Attributes.GetVertexInstanceTangents()[Corner] = (Along - Normal * Along.Dot(Normal)).GetSafeNormal();
			Attributes.GetVertexInstanceUVs().Set(Corner, 0, FVector2f(Position.X, Position.Y) * 0.01f);
		}
	}
	Mesh->CommitMeshDescription(0);
	Mesh->Build(true);
	return Mesh;
}

/** The position, normal, tangent and UV of each triangle's corners, as the vertex buffers hold them, whatever order the triangles are in. */
static TArray<FString> DrawnTriangles(const UStaticMesh& Mesh)
{
	const FStaticMeshLODResources& Level = Mesh.GetRenderData()->LODResources[0];
	const FStaticMeshVertexBuffer& Attributes = Level.VertexBuffers.StaticMeshVertexBuffer;
	TArray<uint32> Indices;
	Level.IndexBuffer.GetCopy(Indices);
	TArray<FString> Triangles;
	for (int32 Index = 0; Index < Indices.Num(); ++Index)
	{
		FString& Triangle = Index % 3 ? Triangles.Last() : Triangles.AddDefaulted_GetRef();
		const uint32 Vertex = Indices[Index];
		Triangle += Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Vertex).ToString();
		Triangle += Attributes.VertexTangentZ(Vertex).ToString() + Attributes.VertexTangentX(Vertex).ToString();
		Triangle += Attributes.GetVertexUV(Vertex, 0).ToString();
	}
	Triangles.Sort();
	return Triangles;
}

static UMaterialInterface* LoadFinish(FAutomationTestBase& Test, const TCHAR* Name)
{
	UMaterialInterface* Finish = LoadObject<UMaterialInterface>(nullptr,
		*FString::Printf(TEXT("/Game/Mattekar/Rendition/%s"), Name));
	Test.TestNotNull(FString::Printf(TEXT("%s loads"), Name), Finish);
	return Finish;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSharedMeshVerticesTest, "Mattekar.Rendering.Presentation.SharedMeshVertices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSharedMeshVerticesTest::RunTest(const FString&)
{
	UMaterialInterface* Clay = LoadFinish(*this, TEXT("WorldArt/Gharundim/Bazaar/M_roof_clay"));
	UMaterialInterface* Plaster = LoadFinish(*this, TEXT("WorldArt/Gharundim/Terrace/M_plaster"));
	UMaterialInterface* Oak = LoadFinish(*this, TEXT("Holtburg/Town/TowerHouse/M_oak"));
	UMaterialInterface* Foliage = LoadFinish(*this, TEXT("WorldArt/Dungeons/MossGarden/M_Foliage"));
	if (!Clay || !Plaster || !Oak || !Foliage)
	{
		return false;
	}

	UStaticMesh* Grid = MakeChartedGrid(*Clay);
	TestEqual(TEXT("private charts cost three vertices a triangle"), Grid->GetNumVertices(0), 3 * GridTriangles);
	TestFalse(TEXT("sharing reports what it changed"), UAcSharedMeshVertices::ShareVertices(Grid).IsEmpty());
	TestEqual(TEXT("a finish projected by position shares every vertex"), Grid->GetNumVertices(0), GridVertices);
	TestEqual(TEXT("and keeps every triangle"), Grid->GetNumTriangles(0), GridTriangles);
	TestTrue(TEXT("a second run changes nothing"), UAcSharedMeshVertices::ShareVertices(Grid).IsEmpty());
	const FStaticMeshVertexBuffer& ClayVertices = Grid->GetRenderData()->LODResources[0].VertexBuffers.StaticMeshVertexBuffer;
	TestTrue(TEXT("its UVs still vary, for the snow grain of a moving object"),
		ClayVertices.GetVertexUV(0, 0) != ClayVertices.GetVertexUV(1, 0));

	// A second level that stands 1 cm taller than the first.
	Grid = MakeChartedGrid(*Clay);
	FMeshDescription Taller = *Grid->GetMeshDescription(0);
	for (FVector3f& Position : FStaticMeshAttributes(Taller).GetVertexPositions().GetRawArray())
	{
		Position.Z += 1.0f;
	}
	Grid->AddSourceModel().BuildSettings = Grid->GetSourceModel(0).BuildSettings;
	Grid->CreateMeshDescription(1, MoveTemp(Taller));
	Grid->CommitMeshDescription(1);
	Grid->Build(true);
	UAcSharedMeshVertices::ShareVertices(Grid);
	TestEqual(TEXT("both levels share"), Grid->GetNumVertices(0) + Grid->GetNumVertices(1), 2 * GridVertices);
	TestEqual(TEXT("the bounds cover the level that stands out"), Grid->GetBoundingBox().Max.Z, 1.0, 0.001);

	// A reduced level that rebuilds its tangents from the UVs, on a mesh where another finish reads them.
	Grid = MakeChartedGrid(*Clay);
	Grid->GetStaticMaterials().Add(FStaticMaterial(Oak, TEXT("Oak"), TEXT("Oak")));
	FStaticMeshAttributes(*Grid->GetMeshDescription(0)).GetPolygonGroupMaterialSlotNames()[
		Grid->GetMeshDescription(0)->CreatePolygonGroup()] = TEXT("Oak");
	Grid->CommitMeshDescription(0);
	Grid->GetSectionInfoMap().Set(0, 1, FMeshSectionInfo(1));
	FStaticMeshSourceModel& Reduced = Grid->AddSourceModel();
	Reduced.ReductionSettings.PercentTriangles = 0.5f;
	Reduced.BuildSettings = Grid->GetSourceModel(0).BuildSettings;
	Reduced.BuildSettings.bRecomputeTangents = true;
	UAcSharedMeshVertices::ShareVertices(Grid);
	TestEqual(TEXT("a level others rebuild tangents from stays as it was"), Grid->GetNumVertices(0), 3 * GridTriangles);
	TestTrue(TEXT("and so does the reduced one"), Grid->GetSourceModel(1).BuildSettings.bRecomputeTangents != 0);

	Grid = MakeChartedGrid(*Clay, 0.01f);
	UAcSharedMeshVertices::ShareVertices(Grid);
	TestTrue(TEXT("where normals bend hard, triangles keep the tangents they shade with"), Grid->GetNumVertices(0) > GridVertices);

	Grid = MakeChartedGrid(*Plaster);
	UAcSharedMeshVertices::ShareVertices(Grid);
	TestEqual(TEXT("a porous finish shares every vertex of a flat face"), Grid->GetNumVertices(0), GridVertices);
	const FStaticMeshVertexBuffers& Buffers = Grid->GetRenderData()->LODResources[0].VertexBuffers;
	for (uint32 Vertex = 1; Vertex < Buffers.PositionVertexBuffer.GetNumVertices(); ++Vertex)
	{
		const double Metres = 0.01 * FVector3f::Distance(Buffers.PositionVertexBuffer.VertexPosition(Vertex), Buffers.PositionVertexBuffer.VertexPosition(0));
		const double Charted = FVector2f::Distance(Buffers.StaticMeshVertexBuffer.GetVertexUV(Vertex, 0), Buffers.StaticMeshVertexBuffer.GetVertexUV(0, 0));
		TestEqual(TEXT("and its UVs measure metres, for the wet breakup"), Charted, Metres, 0.01);
	}

	Grid = MakeChartedGrid(*Oak);
	UAcSharedMeshVertices::ShareVertices(Grid);
	TestEqual(TEXT("a finish that reads its UVs keeps its charts"), Grid->GetNumVertices(0), 3 * GridTriangles);

	// #9584: corners whose tangents differ by less than a packed step are separate vertices with the same bytes.
	Grid = MakeNearlyEqualGrid(*Oak);
	const TArray<FString> Before = DrawnTriangles(*Grid);
	TestTrue(TEXT("a rounding error in the tangents splits vertices"), Grid->GetNumVertices(0) > GridVertices);
	TestFalse(TEXT("merging equal vertices reports it"), UAcSharedMeshVertices::ShareVertices(Grid).IsEmpty());
	TestEqual(TEXT("equal vertices merge on a finish that reads them"), Grid->GetNumVertices(0), GridVertices);
	TestTrue(TEXT("and every corner is drawn as before"), DrawnTriangles(*Grid) == Before);
	TestTrue(TEXT("a second merge changes nothing"), UAcSharedMeshVertices::ShareVertices(Grid).IsEmpty());

	// A second level that stands 1 cm taller than the first.
	Grid = MakeNearlyEqualGrid(*Oak);
	Taller = *Grid->GetMeshDescription(0);
	for (FVector3f& Position : FStaticMeshAttributes(Taller).GetVertexPositions().GetRawArray())
	{
		Position.Z += 1.0f;
	}
	Grid->AddSourceModel().BuildSettings = Grid->GetSourceModel(0).BuildSettings;
	Grid->CreateMeshDescription(1, MoveTemp(Taller));
	Grid->CommitMeshDescription(1);
	Grid->Build(true);
	UAcSharedMeshVertices::ShareVertices(Grid);
	TestEqual(TEXT("both levels merge"), Grid->GetNumVertices(1), GridVertices);
	TestEqual(TEXT("the bounds cover the level that stands out"), Grid->GetBoundingBox().Max.Z, 1.0, 0.001);

	Grid = MakeNearlyEqualGrid(*Oak);
	Grid->GetSourceModel(0).BuildSettings.bGenerateLightmapUVs = true;
	Grid->SetLightMapCoordinateIndex(1);
	Grid->Build(true);
	UAcSharedMeshVertices::ShareVertices(Grid);
	TestEqual(TEXT("dropping the lightmap channel merges them in the same pass"), Grid->GetNumVertices(0), GridVertices);
	TestEqual(TEXT("and the channel is gone"), Grid->GetNumTexCoords(0), 1);

	Grid = MakeChartedGrid(*Oak);
	Grid->GetSourceModel(0).BuildSettings.bGenerateLightmapUVs = true;
	Grid->SetLightMapCoordinateIndex(1);
	TestTrue(TEXT("an unread lightmap channel goes"), UAcSharedMeshVertices::ClearLightmapChannel(Grid));
	TestFalse(TEXT("from the build settings"), Grid->GetSourceModel(0).BuildSettings.bGenerateLightmapUVs != 0);
	TestEqual(TEXT("and the mesh points at a channel it has"), Grid->GetLightMapCoordinateIndex(), 0);
	Grid->GetStaticMaterials()[0].MaterialInterface = Foliage;
	Grid->GetSourceModel(0).BuildSettings.bGenerateLightmapUVs = true;
	TestFalse(TEXT("a finish that reads the channel keeps it"), UAcSharedMeshVertices::ClearLightmapChannel(Grid));
	return true;
}

#endif
