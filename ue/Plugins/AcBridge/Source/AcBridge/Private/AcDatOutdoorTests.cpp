#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDatLandScenery.h"
#include "AcDatGroundPrefetch.h"
#include "AcOriginalViewTerrain.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerTerrainMeshRep.h"
#include "Misc/AutomationTest.h"
#include "../../AcClientCoreTests/DatTestFile.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTerrainNewCatalogTest, "AcBridge.WorldStreamer.TerrainFollowsNewCatalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcTerrainNewCatalogTest::RunTest(const FString&)
{
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	constexpr uint32 Built = 0x1234;
	constexpr uint32 Imported = 0x1334;
	Streamer->State().WorldTerrain.Add(Built, FAcLandblockTerrain{});
	TMap<uint32, uint64>& Applied = Streamer->State().TerrainContextualMeshGenerations;
	Applied.Add(Built, 1);
	Applied.Add(Imported, 1);
	TestFalse(TEXT("nothing changes under the same catalog"),
		Streamer->TakesNewTerrainMesh(Built, 1) || Streamer->TakesNewTerrainMesh(Imported, 1));
	TestTrue(TEXT("an imported block takes the new catalog's mesh"), Streamer->TakesNewTerrainMesh(Imported, 2));
	TestFalse(TEXT("one built from the world's own data stands"), Streamer->TakesNewTerrainMesh(Built, 2));
	Applied.Remove(Imported);
	TestTrue(TEXT("and does not keep streaming from settling"), AcWorldStreamerPrivate::AreStreamedGenerationsCurrent(Applied, 2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatOutdoorTerrainTest, "AcBridge.Native.DatOutdoors.SharedTerrain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatOutdoorTerrainTest::RunTest(const FString& Parameters)
{
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	constexpr uint32 West = 0x1234;
	constexpr uint32 East = 0x1334;
	constexpr int32 Dimension = 9;
	Streamer->State().WorldHeightTable.Init(0.0f, 256);
	Streamer->State().DatOutdoorHeightTable.Init(0.0f, 256);
	Streamer->State().DatOutdoorHeightTable[1] = 23.0f;
	Streamer->State().WorldVertexDim = Dimension;
	Streamer->State().WorldCellSizeM = 24.0f;
	FAcLandblockTerrain Installed;
	Installed.Height.Init(0, Dimension * Dimension);
	Installed.Terrain.Init(0, Dimension * Dimension);
	Streamer->State().WorldTerrain.Add(West, Installed);
	Streamer->State().WorldHeightTable[2] = 12.0f;
	Installed.Height.Init(2, Dimension * Dimension);
	Streamer->State().WorldTerrain.Add(East, Installed);
	FAcDatOutdoorBlock& Block = Streamer->State().DatOutdoorBlocks.Add(East);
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
	TArray<FVector> PavingGrid;
	if (TestTrue(TEXT("road paving reads the baked block's grid"), Streamer->GetTerrainGridPositions(West, PavingGrid)))
	{
		TestEqual(TEXT("road paving sits on the patched seam height"), PavingGrid[8 * Dimension + 5].Z, 2300.0);
		TestEqual(TEXT("road paving keeps the baked interior"), PavingGrid[7 * Dimension + 5].Z, 0.0);
	}

	AcTerrainMeshRep::FTerrainLandblockGeometry Geometry;
	if (!TestTrue(TEXT("build the plain runtime block"), Streamer->BuildTerrainLandblockGeometry(East, Geometry)))
	{
		return false;
	}
	TestEqual(TEXT("grid uses the native elevation"), Geometry.GridPositions[0].Z, 2300.0);
	TestEqual(TEXT("full grid renders two triangles per cell"), Geometry.Triangles.Num(), 8 * 8 * 6);
	TestFalse(TEXT("baked cuts are suppressed"), Geometry.bClipped);
	// A present block with an unreadable grid drops its paving and says so, once; an absent block is silent.
	constexpr uint32 Truncated = 0x1434;
	FAcLandblockTerrain Short;
	Short.Height.Init(0, 3);
	Short.Terrain.Init(0, 3);
	Streamer->State().WorldTerrain.Add(Truncated, Short);
	AddExpectedMessage(TEXT("landblock 0x1434 has terrain"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	TestFalse(TEXT("an unreadable grid gives no paving grid"), Streamer->GetTerrainGridPositions(Truncated, PavingGrid));
	TestFalse(TEXT("it stays unreadable"), Streamer->GetTerrainGridPositions(Truncated, PavingGrid));
	TestFalse(TEXT("an absent block gives no paving grid"), Streamer->GetTerrainGridPositions(0x1534, PavingGrid));
	Streamer->OnBridgeLost();
	TestFalse(TEXT("bridge loss clears the cached placements"), Streamer->BlockHasSceneObjects(East));
	TestTrue(TEXT("the installed terrain is available after bridge loss"), Streamer->GetTerrainVertex(East, 0, 5, Height, Type));
	TestEqual(TEXT("a later world cannot inherit the previous overlay height"), Height, 1200.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatOutdoorSceneryTest, "AcBridge.Native.DatOutdoors.TreesGrowWhereTheyStopThePlayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatOutdoorSceneryTest::RunTest(const FString& Parameters)
{
	using namespace AcCoreTest;
	const std::vector<uint8> LandBytes = OneTree::MakeLand();
	AcCore::FDatLandBlock Land;
	if (!TestTrue(TEXT("decode the landblock"), AcCore::DecodeDatLandBlock(LandBytes.data(), LandBytes.size(), Land)))
	{
		return false;
	}
	constexpr uint32 Word = OneTree::LandId >> 16;
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	Streamer->State().LandblockScenery.Add(Word).AddDefaulted(2); // prepared for the earlier ground
	Streamer->State().DatOutdoorBlocks.Add(Word).Terrain.Emplace();
	TestTrue(TEXT("the prepared trees do not stand on the server's new ground"), Streamer->ResolveScenery(Word) == nullptr);
	Streamer->State().DatSceneryGenerator = MakeShared<AcCore::FDatLandScenery>([](uint32_t Id, std::vector<uint8_t>& OutBytes)
	{
		OutBytes = Id == OneTree::SceneId ? OneTree::MakeScene(0.8660254f) : OneTree::MakeRegion();
		return true;
	});
	Streamer->GrowDatScenery(Word, &Land, {});
	const TArray<FAcScenePlacement>* Grown = Streamer->ResolveScenery(Word);
	if (TestTrue(TEXT("its own tree does"), Streamer->BlockHasScenery(Word) && Grown && Grown->Num() == 1))
	{
		TestEqual(TEXT("with the scene's model"), (*Grown)[0].ModelId, OneTree::SetupId);
		TestTrue(TEXT("where collision has it"), (*Grown)[0].AcPos.Equals(FVector(139.457, 160.72156, 23.393463), 0.0001));
	}
	Streamer->OnBridgeLost();
	TestEqual(TEXT("a later world has the prepared ones again"), Streamer->ResolveScenery(Word) ? Streamer->ResolveScenery(Word)->Num() : 0, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatGroundPictureTest, "AcBridge.Native.DatOutdoors.GroundPicture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatGroundPictureTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr int32 Cells = FAcDatGroundPrefetch::Cells;
	constexpr uint32 Grass = 1;
	constexpr uint32 Road = 2;
	constexpr uint32 Unknown = 3;
	const FColor GrassSouth(10, 90, 10), GrassNorth(20, 180, 20), RoadColor(120, 110, 100);
	FAcDatGroundPrefetch::FCodes Codes(InPlace, Grass);
	Codes[2 * Cells + 5] = Road; // east 2, north 5
	Codes[7 * Cells + 0] = Unknown;
	int32 Composed = 0;
	const auto Compose = [&](uint32 Code, AcOriginalView::FTerrainTileLevels& OutTile)
	{
		++Composed;
		if (Code == Unknown) { return false; }
		// Rows run from the north, as the retail tiles are stored.
		const FColor Texels[] = {Code == Road ? RoadColor : GrassNorth, Code == Road ? RoadColor : GrassNorth,
			Code == Road ? RoadColor : GrassSouth, Code == Road ? RoadColor : GrassSouth};
		OutTile.Size = 2;
		OutTile.Bytes.Append(reinterpret_cast<const uint8*>(Texels), sizeof(Texels));
		return true;
	};
	FAcRuntimeTextureData Picture;
	if (!TestTrue(TEXT("the picture is painted"), FAcDatGroundPrefetch::Paint(Codes, Compose, Picture)) ||
		!TestEqual(TEXT("in one level"), Picture.Mips.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("each kind of tile is composed once"), Composed, 3);
	const int32 Side = Picture.Width / Cells;
	const FColor* const Pixels = reinterpret_cast<const FColor*>(Picture.Mips[0].Bytes.GetData());
	const auto At = [&](int32 X, int32 Y, int32 Row) { return Pixels[((Cells - 1 - Y) * Side + Row) * Picture.Width + X * Side + Side / 2]; };
	TestEqual(TEXT("a cell keeps its tile's north side up"), At(0, 0, 0), GrassNorth);
	TestEqual(TEXT("and its south side down"), At(0, 0, Side - 1), GrassSouth);
	TestEqual(TEXT("the road lies in its own cell"), At(2, 5, Side / 2), RoadColor);
	TestEqual(TEXT("and not in the mirrored one"), At(2, 2, 0), GrassNorth);
	TestEqual(TEXT("a cell without a tile is plain ground"), At(7, 0, 0), FAcDatGroundPrefetch::PlainGround);
	Codes = FAcDatGroundPrefetch::FCodes(InPlace, Unknown);
	TestFalse(TEXT("no tile at all makes no picture"), FAcDatGroundPrefetch::Paint(Codes, Compose, Picture));

	FAcDatGroundPrefetch Prefetch({TEXT("no such folder"), false});
	Prefetch.Request(0x1234, Codes);
	Prefetch.Request(0x1234, Codes);
	Prefetch.Request(0x1235, Codes);
	TestEqual(TEXT("a block is painted once"), Prefetch.Num(), 2);
	TestFalse(TEXT("a block nobody asked for is not ready"), Prefetch.IsReady(0x1236));
	Prefetch.Take(0x1234, Codes);
	Prefetch.Prune([](uint32 Word) { return Word != 0x1235; });
	TestEqual(TEXT("a taken and a dropped block are forgotten"), Prefetch.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatOutdoorWinterGroundTest, "AcBridge.Native.DatOutdoors.WinterPrintsNeedDrawnSnow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatOutdoorWinterGroundTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	constexpr uint32 Holtburg = 0xA9B4;
	constexpr uint32 Custom = 0xAAB4;
	constexpr int32 Dimension = 9;
	Streamer->State().WorldHeightTable.Init(0.0f, 256);
	Streamer->State().DatOutdoorHeightTable.Init(0.0f, 256);
	Streamer->State().WorldVertexDim = Dimension;
	Streamer->State().WorldCellSizeM = 24.0f;
	FAcLandblockTerrain Grass;
	Grass.Height.Init(0, Dimension * Dimension);
	Grass.Terrain.Init(1u << 2, Dimension * Dimension);
	Streamer->State().WorldTerrain.Add(Holtburg, Grass);
	Streamer->State().WorldTerrain.Add(Custom, Grass);
	Streamer->State().DatOutdoorBlocks.Add(Custom).Terrain = Grass;
	const FVector Middle(96.0, 96.0, 0.0);
	const float Cover = Streamer->SampleWinterCover(Holtburg, Middle);
	TestTrue(TEXT("Winter covers the retail grass"), Cover > 0.05f);
	TestEqual(TEXT("the retail ground draws that cover"), Streamer->SampleWinterGroundCover(Holtburg, Middle), Cover);
	TestTrue(TEXT("the server's own grass has the same site cover"), Streamer->SampleWinterCover(Custom, Middle) > 0.05f);
	TestEqual(TEXT("but its plain ground draws no snow to print"), Streamer->SampleWinterGroundCover(Custom, Middle), 0.0f);
	return true;
}

#endif
