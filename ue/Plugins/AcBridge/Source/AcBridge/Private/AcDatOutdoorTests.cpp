#include "AcWorldStreamer.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcWorldStreamerTerrainMeshRep.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatOutdoorTerrainTest, "AcBridge.Native.DatOutdoors.SharedTerrain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatOutdoorTerrainTest::RunTest(const FString& Parameters)
{
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	constexpr uint32 West = 0x1234;
	constexpr uint32 East = 0x1334;
	constexpr int32 Dimension = 9;
	Streamer->WorldHeightTable.Init(0.0f, 256);
	Streamer->DatOutdoorHeightTable.Init(0.0f, 256);
	Streamer->DatOutdoorHeightTable[1] = 23.0f;
	Streamer->WorldVertexDim = Dimension;
	Streamer->WorldCellSizeM = 24.0f;
	FAcLandblockTerrain Installed;
	Installed.Height.Init(0, Dimension * Dimension);
	Installed.Terrain.Init(0, Dimension * Dimension);
	Streamer->WorldTerrain.Add(West, Installed);
	Streamer->WorldHeightTable[2] = 12.0f;
	Installed.Height.Init(2, Dimension * Dimension);
	Streamer->WorldTerrain.Add(East, Installed);
	UAcWorldStreamer::FDatOutdoorBlock& Block = Streamer->DatOutdoorBlocks.Add(East);
	Block.Placements.AddDefaulted_GetRef().ModelId = 0x01000001;
	float Height = 0.0f;
	uint8 Type = 0;
	TestTrue(TEXT("LandBlockInfo installs placements before the height record arrives"), Streamer->BlockHasSceneObjects(East));
	TestFalse(TEXT("placements alone do not select the DAT terrain material"), Streamer->UsesDatOutdoorTerrain(East));
	TestTrue(TEXT("the installed terrain remains available while the grid is pending"),
		Streamer->GetTerrainVertex(East, 0, 5, Height, Type));
	TestEqual(TEXT("the installed terrain keeps its elevation until a usable grid arrives"), Height, 1200.0f);
	FAcLandblockTerrain& Downloaded = Block.Terrain.Emplace();
	Downloaded.Height.Init(1, Dimension * Dimension);
	Downloaded.Terrain.Init(5u << 2, Dimension * Dimension);

	TestTrue(TEXT("Original View can read the patched terrain"), Streamer->GetTerrainVertex(East, 0, 5, Height, Type));
	TestEqual(TEXT("the native Region height replaces the baked height"), Height, 2300.0f);
	TestEqual(TEXT("the patched surface type is used"), Type, static_cast<uint8>(5));
	TestTrue(TEXT("the adjacent baked block can read the shared vertex"), Streamer->GetTerrainVertex(West, 8, 5, Height, Type));
	TestEqual(TEXT("both sides of the seam use the patched height"), Height, 2300.0f);
	TestTrue(TEXT("the untouched interior is still baked"), Streamer->GetTerrainVertex(West, 7, 5, Height, Type));
	TestEqual(TEXT("the baked interior keeps its height"), Height, 0.0f);

	AcTerrainMeshRep::FTerrainLandblockGeometry Geometry;
	if (!TestTrue(TEXT("build the plain runtime block"), Streamer->BuildTerrainLandblockGeometry(East, Geometry)))
	{
		return false;
	}
	TestEqual(TEXT("grid uses the native elevation"), Geometry.GridPositions[0].Z, 2300.0);
	TestEqual(TEXT("full grid renders two triangles per cell"), Geometry.Triangles.Num(), 8 * 8 * 6);
	TestFalse(TEXT("baked cuts are suppressed"), Geometry.bClipped);
	Streamer->OnBridgeLost();
	TestFalse(TEXT("bridge loss clears the cached placements"), Streamer->BlockHasSceneObjects(East));
	TestTrue(TEXT("the installed terrain is available after bridge loss"), Streamer->GetTerrainVertex(East, 0, 5, Height, Type));
	TestEqual(TEXT("a later world cannot inherit the previous overlay height"), Height, 1200.0f);
	return true;
}

#endif
