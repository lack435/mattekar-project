#include "Util/AcMeshGeometry.h"

#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLod0GeometryBoxTest, "Mattekar.Util.MeshGeometry.Lod0GeometryBox",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static FBox Lod0VertexBox(const UStaticMesh& Mesh)
{
	FBox Box(ForceInit);
	const FStaticMeshRenderData* Data = Mesh.GetRenderData();
	if (!Data || Data->LODResources.IsEmpty()) { return Box; }
	const FPositionVertexBuffer& Positions = Data->LODResources[0].VertexBuffers.PositionVertexBuffer;
	if (!Positions.GetVertexData()) { return Box; }
	for (uint32 Index = 0; Index < Positions.GetNumVertices(); ++Index)
	{
		Box += FVector(Positions.VertexPosition(Index));
	}
	return Box;
}

// Placement measures the drawn LOD0 geometry, not the culling box. A full build (an editor rebuild,
// every cook) makes the culling box the union of every LOD (#4465): the saved fire ring's stone has
// a reduced LOD3 that rises 18 cm past LOD0.
bool FAcLod0GeometryBoxTest::RunTest(const FString& Parameters)
{
	for (const TCHAR* Path : {TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_fire_ring_stone.SM_fire_ring_stone"),
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_grapes_grapes.SM_grapes_grapes")})
	{
		const UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Path);
		if (!TestNotNull(Path, Mesh)) { continue; }
		const FBox Drawn = Lod0VertexBox(*Mesh);
		const FBox Geometry = AcUtil::Lod0GeometryBox(*Mesh);
		TestTrue(FString::Printf(TEXT("%s measures its LOD0 vertices (%s, drawn %s, culling %s)"), Path, *Geometry.ToString(),
			*Drawn.ToString(), *Mesh->GetBoundingBox().ToString()),
			Drawn.IsValid && Geometry.Min.Equals(Drawn.Min, .01) && Geometry.Max.Equals(Drawn.Max, .01));
	}

	// A fast-built runtime mesh carries no per-LOD bounds: its culling box, set from LOD0, is the answer.
	const UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const FMeshDescription* Source = Cube ? Cube->GetMeshDescription(0) : nullptr;
	if (TestNotNull(TEXT("The engine cube's mesh description"), Source))
	{
		UStaticMesh* Fast = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
		Fast->SetStaticMaterials(Cube->GetStaticMaterials());
		UStaticMesh::FBuildMeshDescriptionsParams Params;
		Params.bFastBuild = true;
		Params.bCommitMeshDescription = false;
		Params.bMarkPackageDirty = false;
		Params.bBuildSimpleCollision = false;
		if (TestTrue(TEXT("The fast build"), Fast->BuildFromMeshDescriptions({Source}, Params)))
		{
			const FBox Expected = Source->GetBounds().GetBox();
			const FBox Geometry = AcUtil::Lod0GeometryBox(*Fast);
			TestTrue(FString::Printf(TEXT("A fast build measures LOD0 (%s, expected %s)"), *Geometry.ToString(), *Expected.ToString()),
				Geometry.Min.Equals(Expected.Min, .01) && Geometry.Max.Equals(Expected.Max, .01));
		}
	}
	return !HasAnyErrors();
}

#endif
