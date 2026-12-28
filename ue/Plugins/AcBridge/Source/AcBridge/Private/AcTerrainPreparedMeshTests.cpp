#include "AcWorldStreamerTerrainMeshRep.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"

class FAcTerrainPreparedMeshTestBase : public FAutomationTestBase
{
public:
	using FAutomationTestBase::FAutomationTestBase;

protected:
	bool IsPreparedTheSame(uint64 QuietCells);
};
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FAcTerrainPreparedMeshTest, FAcTerrainPreparedMeshTestBase,
	"Mattekar.Streaming.Terrain.PreparedMeshIsTheSame", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** A hilly square of Cells by Cells, colored by its place. */
static AcTerrainMeshRep::FTerrainLandblockGeometry MakeHills(int32 Cells)
{
	AcTerrainMeshRep::FTerrainLandblockGeometry Hills;
	for (int32 Y = 0; Y <= Cells; ++Y)
	{
		for (int32 X = 0; X <= Cells; ++X)
		{
			const FVector2D At(static_cast<double>(X) / Cells, static_cast<double>(Y) / Cells);
			Hills.Positions.Add(FVector(At.X * 19200.0, At.Y * -19200.0, FMath::Sin(At.X * 5.0) * 300.0 * At.Y));
			Hills.Normals.Add(FVector(At.X - 0.5, At.Y - 0.5, 2.0).GetSafeNormal());
			Hills.UVs.Add(At);
			Hills.Colors.Add(FLinearColor(At.X, At.Y, 0.25f, 0.5f));
		}
	}
	for (int32 Y = 0; Y < Cells; ++Y)
	{
		for (int32 X = 0; X < Cells; ++X)
		{
			const int32 A = Y * (Cells + 1) + X;
			Hills.Triangles.Append({A, A + 1, A + Cells + 1, A + 1, A + Cells + 2, A + Cells + 1});
		}
	}
	return Hills;
}

// What a worker prepares must draw, collide and switch detail as the mesh the game thread builds from the same ground.
bool FAcTerrainPreparedMeshTest::RunTest(const FString&)
{
	// Whole, with some cells in the cheaper section, and with every cell in it.
	return IsPreparedTheSame(0ull) && IsPreparedTheSame(0x00000000FFFF00FFull) && IsPreparedTheSame(~0ull);
}

bool FAcTerrainPreparedMeshTestBase::IsPreparedTheSame(uint64 QuietCells)
{
	const AcTerrainMeshRep::FTerrainLandblockGeometry Fine = MakeHills(6);
	const AcTerrainMeshRep::FTerrainLandblockGeometry Coarse = MakeHills(2);
	UStaticMesh* Meshes[2] = {};
	for (int32 Index = 0; Index < 2; ++Index)
	{
		AcTerrainMeshRep::FTerrainMeshDescriptions Descriptions;
		Descriptions.QuietCells = QuietCells;
		if (!TestTrue(TEXT("the ground is described"), AcTerrainMeshRep::PopulateTerrainMeshDescriptions(Fine.Positions, Fine.Normals,
			Fine.UVs, Fine.Colors, Fine.Triangles, &Coarse, 1.65f, Descriptions)))
		{
			return false;
		}
		if (Index == 1)
		{
			AcTerrainMeshRep::PrepareTerrainRenderData(Descriptions);
			TestTrue(TEXT("a worker prepares it"), Descriptions.Prepared.IsValid());
		}
		FString Error;
		Meshes[Index] = AcTerrainMeshRep::BuildTerrainStaticMeshFromDescriptions(nullptr, Descriptions, 400.0f, Error);
		if (!TestNotNull(*FString::Printf(TEXT("mesh %d stands (%s)"), Index, *Error), Meshes[Index]))
		{
			return false;
		}
	}
	const FStaticMeshRenderData& Built = *Meshes[0]->GetRenderData();
	const FStaticMeshRenderData& Prepared = *Meshes[1]->GetRenderData();
	if (!TestEqual(TEXT("levels of detail"), Prepared.LODResources.Num(), Built.LODResources.Num()))
	{
		return false;
	}
	for (int32 Level = 0; Level < Built.LODResources.Num(); ++Level)
	{
		const FStaticMeshLODResources& A = Built.LODResources[Level];
		const FStaticMeshLODResources& B = Prepared.LODResources[Level];
		TestEqual(TEXT("the level's screen size"), Prepared.ScreenSize[Level].Default, Built.ScreenSize[Level].Default);
		const FIndexArrayView IndicesA = A.IndexBuffer.GetArrayView();
		const FIndexArrayView IndicesB = B.IndexBuffer.GetArrayView();
		if (!TestEqual(TEXT("sections"), B.Sections.Num(), A.Sections.Num()) ||
			!TestEqual(TEXT("corners"), IndicesB.Num(), IndicesA.Num()))
		{
			return false;
		}
		for (int32 Section = 0; Section < A.Sections.Num(); ++Section)
		{
			// By the ground, not by the other mesh: the editor numbers a built mesh's slots by its sections once it draws,
			// so a block that is all quiet has the first slot there, and the right one in the game.
			TestEqual(TEXT("the slot a section draws"), B.Sections[Section].MaterialIndex, QuietCells == ~0ull ? 1 : Section);
			TestEqual(TEXT("its triangles"), B.Sections[Section].NumTriangles, A.Sections[Section].NumTriangles);
		}
		int32 Different = 0;
		for (int32 Corner = 0; Corner < IndicesA.Num(); ++Corner)
		{
			const uint32 V = IndicesA[Corner];
			const uint32 W = IndicesB[Corner];
			const FStaticMeshVertexBuffer& TangentsA = A.VertexBuffers.StaticMeshVertexBuffer;
			const FStaticMeshVertexBuffer& TangentsB = B.VertexBuffers.StaticMeshVertexBuffer;
			Different += A.VertexBuffers.PositionVertexBuffer.VertexPosition(V) != B.VertexBuffers.PositionVertexBuffer.VertexPosition(W) ||
				A.VertexBuffers.ColorVertexBuffer.VertexColor(V) != B.VertexBuffers.ColorVertexBuffer.VertexColor(W) ||
				TangentsA.VertexTangentX(V) != TangentsB.VertexTangentX(W) || TangentsA.VertexTangentZ(V) != TangentsB.VertexTangentZ(W) ||
				TangentsA.GetVertexUV(V, 0) != TangentsB.GetVertexUV(W, 0) ? 1 : 0;
		}
		TestEqual(TEXT("corners that differ"), Different, 0);
	}
	TestTrue(TEXT("bounds"), Meshes[1]->GetBounds().GetBox().Equals(Meshes[0]->GetBounds().GetBox(), 0.01));
	const TArray<FStaticMaterial>& SlotsA = Meshes[0]->GetStaticMaterials();
	const TArray<FStaticMaterial>& SlotsB = Meshes[1]->GetStaticMaterials();
	if (!TestEqual(TEXT("material slots"), SlotsB.Num(), SlotsA.Num()))
	{
		return false;
	}
	for (int32 Slot = 0; Slot < SlotsA.Num(); ++Slot)
	{
		TestEqual(TEXT("a slot's name"), SlotsB[Slot].MaterialSlotName, SlotsA[Slot].MaterialSlotName);
		TestEqual(TEXT("its texture streaming"), SlotsB[Slot].UVChannelData.LocalUVDensities[0], SlotsA[Slot].UVChannelData.LocalUVDensities[0]);
	}
	TestEqual(TEXT("the level it collides with"), Meshes[1]->LODForCollision, Meshes[0]->LODForCollision);
	const UBodySetup* const Body = Meshes[1]->GetBodySetup();
	TestTrue(TEXT("its body is cooked"), Body && Body->bCreatedPhysicsMeshes && Body->TriMeshGeometries.Num() == 1 &&
		Body->CollisionTraceFlag == CTF_UseComplexAsSimple && Body->bDoubleSidedGeometry);
	return true;
}
#endif
