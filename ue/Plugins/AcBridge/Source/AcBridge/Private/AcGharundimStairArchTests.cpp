#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

static TArray<FString> StairArchCorners(const FStaticMeshLODResources& Level)
{
	TArray<FString> Corners;
	for (const FStaticMeshSection& Section : Level.Sections)
	{
		for (uint32 Corner = 0; Corner < Section.NumTriangles * 3; ++Corner)
		{
			const uint32 Vertex = Level.IndexBuffer.GetIndex(Section.FirstIndex + Corner);
			const FVector3f Position = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Vertex);
			const FVector2f Coordinates = Level.VertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Vertex, 0);
			const FColor Color = Level.VertexBuffers.ColorVertexBuffer.VertexColor(Vertex);
			Corners.Add(FString::Printf(TEXT("%u:%d,%d,%d:%d,%d:%u,%u,%u,%u"), Section.MaterialIndex,
				FMath::RoundToInt(Position.X * 100.f), FMath::RoundToInt(Position.Y * 100.f), FMath::RoundToInt(Position.Z * 100.f),
				FMath::RoundToInt(Coordinates.X * 100000.f), FMath::RoundToInt(Coordinates.Y * 100000.f),
				Color.R, Color.G, Color.B, Color.A));
		}
	}
	Corners.Sort();
	return Corners;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimStairArchTest,
	"Mattekar.Rendering.GharundimTerrace.SavedStairArchProfiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimStairArchTest::RunTest(const FString& Parameters)
{
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior/SM_StairHead"));
	if (!TestNotNull(TEXT("The saved stair arch loads"), Mesh))
	{
		return false;
	}
	const FStaticMeshRenderData* Data = Mesh->GetRenderData();
	if (!TestNotNull(TEXT("The stair arch has render data"), Data))
	{
		return false;
	}
	TestEqual(TEXT("The arch retains four distance levels"), Data->LODResources.Num(), 4);
	TArray<FString> NearCorners;
	for (int32 Index = 0; Index < Data->LODResources.Num(); ++Index)
	{
		const FStaticMeshLODResources& Level = Data->LODResources[Index];
		const FString Context = FString::Printf(TEXT("Stair arch LOD%d"), Index);
		if (!TestTrue(*(Context + TEXT(" retains packed finish colours and UVs")),
			Level.VertexBuffers.ColorVertexBuffer.GetNumVertices() == Level.GetNumVertices() &&
			Level.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords() > 0))
		{
			return false;
		}
		const TArray<FString> Corners = StairArchCorners(Level);
		if (Index == 0)
		{
			NearCorners = Corners;
			TestTrue(TEXT("The near arch contains its stone and mortar"), NearCorners.Num() > 0 && Level.Sections.Num() == 2);
		}
		else
		{
			TestTrue(*(Context + TEXT(" preserves the fitted stone/bed geometry, mapping, colours and material ownership")), Corners == NearCorners);
		}
	}
	return !HasAnyErrors();
}
#endif
