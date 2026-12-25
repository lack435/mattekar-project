// The sea inside a river's landblock (#8572).
#include "AcWaterBuild.h"
#include "AcWaterTerrainGrid.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	constexpr int32 MouthVertexDim = 9;
	constexpr int32 MouthCellCm = 2400;
	constexpr int32 MouthBlockCm = (MouthVertexDim - 1) * MouthCellCm;
	constexpr int32 MouthGridSide = 128;
	constexpr uint32 MouthLandblock = 0x5090u;

	/** West of the block is sea, which reaches in to vertex column 3; a river along y = 3..5 meets it there. */
	AcWaterBuild::FTerrain MakeRiverMouth(float RiverHeightMeters)
	{
		AcWaterBuild::FTerrain Terrain;
		Terrain.VertexDim = MouthVertexDim;
		Terrain.CellSizeM = 24.0f;
		Terrain.HeightTable = {0.0f, RiverHeightMeters, RiverHeightMeters + 2.0f};
		for (uint32 Column = 0x4Eu; Column <= 0x52u; ++Column)
		{
			for (uint32 Row = 0x8Eu; Row <= 0x92u; ++Row)
			{
				FAcLandblockTerrain Record;
				for (int32 X = 0; X < MouthVertexDim; ++X)
				{
					for (int32 Y = 0; Y < MouthVertexDim; ++Y)
					{
						const bool bSea = Column < 0x50u || (Column == 0x50u && X <= 3);
						const bool bRiver = !bSea && FMath::Abs(Y - 4) <= 1;
						Record.Height.Add(bSea ? 0 : bRiver ? 1 : 2);
						Record.Terrain.Add(static_cast<uint16>((bSea ? 0x14 : bRiver ? 0x10 : 0x0A) << 2));
					}
				}
				Terrain.World.Add((Column << 8) | Row, MoveTemp(Record));
			}
		}
		return Terrain;
	}

	/** What the offline reconstruction gives such a block: the river, and nothing of the sea. */
	FAcWaterTerrainOwnershipBindingV1 MakeRiverBinding()
	{
		FAcWaterTerrainOwnershipBindingV1 Binding;
		Binding.BoundLandblock = MouthLandblock;
		Binding.AcwmArtifactIdentity.Bytes[0] = 1;
		Binding.BodyId.Bytes[0] = 1;
		Binding.RegionId.Bytes[0] = 1;
		Binding.CandidateGeneration = 1;
		Binding.StreamGeneration = 1;
		Binding.OwnerEpoch = 1;
		Binding.GridSide = MouthGridSide;
		Binding.MinimumXcm = 0x50 * MouthBlockCm;
		Binding.MinimumYcm = 0x90 * MouthBlockCm;
		Binding.MaximumXcm = Binding.MinimumXcm + MouthBlockCm;
		Binding.MaximumYcm = Binding.MinimumYcm + MouthBlockCm;
		for (int32 Row = 0; Row < MouthGridSide; ++Row)
		{
			for (int32 Col = 0; Col < MouthGridSide; ++Col)
			{
				const bool bRiver = Col >= 64 && Row >= 48 && Row < 80;
				Binding.Coverage.Add(bRiver ? 255 : 0);
				Binding.Validity.Add(bRiver ? 1 : 0);
				Binding.RouteBoundary.Add(0);
				Binding.ShoreBand.Add(255);
			}
		}
		return Binding;
	}

	template <typename ValueType>
	void AppendMouthValue(TArray<uint8>& Bytes, int32 Offset, ValueType Value)
	{
		FMemory::Memcpy(Bytes.GetData() + Offset, &Value, sizeof(Value));
	}

	/** One tile of one flat quad per cell. */
	void MakeRiverTile(TConstArrayView<FIntPoint> Cells, const FAcWaterTerrainOwnershipBindingV1& Binding,
		FAcWaterTileStagePlan& OutPlan, TArray<uint8>& OutPayload)
	{
		FAcWaterTilePayload& Tile = OutPlan.Tiles.AddDefaulted_GetRef();
		Tile.VertexCount = Cells.Num() * 4;
		Tile.TriangleCount = Cells.Num() * 2;
		Tile.VertexBytes = Tile.VertexCount * 32;
		Tile.TriangleBytes = Tile.TriangleCount * 16;
		OutPayload.SetNumZeroed(static_cast<int32>(Tile.TotalBytes()));
		int32 Vertex = 0;
		int32 Triangle = static_cast<int32>(Tile.VertexBytes);
		for (const FIntPoint& Cell : Cells)
		{
			for (const uint32 Corner : {0u, 1u, 3u, 0u, 3u, 2u})
			{
				AppendMouthValue<uint32>(OutPayload, Triangle, Vertex + Corner);
				Triangle += 4;
				// Each triangle row ends in four bytes the runtime does not read.
				Triangle += ((Triangle - static_cast<int32>(Tile.VertexBytes)) % 16 == 12) ? 4 : 0;
			}
			for (int32 Corner = 0; Corner < 4; ++Corner, ++Vertex)
			{
				AppendMouthValue<int32>(OutPayload, Vertex * 32 + 8, Binding.MinimumXcm + (Cell.X + (Corner & 1)) * MouthCellCm);
				AppendMouthValue<int32>(OutPayload, Vertex * 32 + 12, Binding.MinimumYcm + (Cell.Y + (Corner >> 1)) * MouthCellCm);
			}
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterRiverMouthTest,
	"Mattekar.Water.Issue8572.RiverMouth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterRiverMouthTest::RunTest(const FString&)
{
	const FString Fixture = FPaths::ProjectDir() / TEXT("../tests/water/p0/contracts_v1");
	TArray<uint8> Acwr, Acwb, Acwt, Acwm;
	FFileHelper::LoadFileToArray(Acwr, *(Fixture / TEXT("water_surface_registry.acwr")));
	FFileHelper::LoadFileToArray(Acwb, *(Fixture / TEXT("water_index.acwb")));
	FFileHelper::LoadFileToArray(Acwt, *(Fixture / TEXT("water_tiles.acwt")));
	FFileHelper::LoadFileToArray(Acwm, *(Fixture / TEXT("water_masks.acwm")));
	FString Error;
	const TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Group =
		FAcWaterArtifactGroup::Parse(Acwr, Acwb, Acwt, Acwm, Error);
	if (!TestTrue(TEXT("water fixture loads"), Group.IsValid())) { return false; }

	const AcWaterBuild::FTerrain Terrain = MakeRiverMouth(0.0f);
	TestTrue(TEXT("the open sea is the runtime sea's"),
		AcWaterBuild::IsRuntimeSeaCell(Terrain.View(), MouthLandblock, 1, 7));
	TestTrue(TEXT("so is the cell the river meets it in"),
		AcWaterBuild::IsRuntimeSeaCell(Terrain.View(), MouthLandblock, 3, 3));
	TestFalse(TEXT("the river stays the river's"),
		AcWaterBuild::IsRuntimeSeaCell(Terrain.View(), MouthLandblock, 4, 3));
	const AcWaterBuild::FTerrain Fall = MakeRiverMouth(6.0f);
	TestFalse(TEXT("a fall into the sea stays the river's"),
		AcWaterBuild::IsRuntimeSeaCell(Fall.View(), MouthLandblock, 3, 3));

	// The same block without any offline river: what the sea there must look like.
	FAcWaterTerrainOwnershipBindingV1 SeaBinding = MakeRiverBinding();
	SeaBinding.bTerrainDerived = true;
	AcWaterBuild::FPlanes SeaPlanes;
	FAcWaterTerrainOwnershipBindingV1 Binding = MakeRiverBinding();
	AcWaterBuild::AddRuntimeSeaCoverage(Terrain.View(), Binding);
	AcWaterBuild::FPlanes Planes;
	const bool bPlanes = AcWaterBuild::FillTerrainDerivedCoverage(Terrain.View(), SeaBinding) &&
		AcWaterBuild::BuildPlanes(Terrain, SeaBinding, *Group, SeaPlanes, Error) &&
		AcWaterBuild::BuildPlanes(Terrain, Binding, *Group, Planes, Error);
	if (!TestTrue(FString::Printf(TEXT("both blocks' planes build: %s"), *Error), bPlanes))
	{
		return false;
	}
	const int32 Gutter = AcWaterTerrainGrid::WaterOwnershipGutter(MouthGridSide);
	const int32 TexelsPerCell = MouthGridSide / (MouthVertexDim - 1);
	int32 WrongCoverage = 0;
	int32 WrongWeight = 0;
	for (int32 Row = 0; Row < Planes.Side; ++Row)
	{
		// The west gutter is the next block's sea, so this runs across the seam.
		for (int32 Col = 0; Col < Gutter + 4 * TexelsPerCell; ++Col)
		{
			const int32 Texel = (Row * Planes.Side + Col) * 4;
			WrongCoverage += Planes.Coverage[Texel] != SeaPlanes.Coverage[Texel] ||
				Planes.Coverage[Texel + 1] != SeaPlanes.Coverage[Texel + 1] ||
				Planes.Boundary[Texel] != SeaPlanes.Boundary[Texel] ? 1 : 0;
			// The river's own weight spreads four texels into the dry corner of the last sea cell.
			if (Col < Gutter + 4 * TexelsPerCell - 4)
			{
				WrongWeight += Planes.Shore[Texel + 2] != SeaPlanes.Shore[Texel + 2] ? 1 : 0;
			}
		}
	}
	TestEqual(TEXT("the sea covers its cells as it does the next block"), WrongCoverage, 0);
	TestEqual(TEXT("and carries the sea's wave weight up to the beach"), WrongWeight, 0);
	const int32 RiverTexel = ((Gutter + 64) * Planes.Side + Gutter + 100) * 4;
	TestEqual(TEXT("the river keeps its own mask"), static_cast<int32>(Planes.Coverage[RiverTexel]), 255);
	const int32 BankTexel = ((Gutter + 24) * Planes.Side + Gutter + 100) * 4;
	TestEqual(TEXT("dry land stays dry"), static_cast<int32>(Planes.Coverage[BankTexel]), 0);

	FAcWaterTileStagePlan Plan;
	TArray<uint8> Payload;
	MakeRiverTile({FIntPoint(3, 3), FIntPoint(5, 3)}, Binding, Plan, Payload);
	TArray<bool> Hover;
	Hover.SetNumZeroed(8);
	AcWaterBuild::FSurface Surface;
	const bool bSurface = AcWaterBuild::BuildTiledSurface(
		Terrain.View(), Plan, Payload, Hover, Binding, false, {}, Surface, Error);
	if (!TestTrue(FString::Printf(TEXT("the mouth's surface builds: %s"), *Error), bSurface) ||
		!TestEqual(TEXT("the river and the sea are a mesh each"), Surface.Meshes.Num(), 2))
	{
		return false;
	}
	TestFalse(TEXT("the river's mesh is a river"), Surface.Meshes[0].bRuntimeSea);
	TestEqual(TEXT("the river gives up its quad in the sea's cell"), Surface.Meshes[0].Near.ProcIndexBuffer.Num(), 6);
	TestTrue(TEXT("the sea's mesh is sea"), Surface.Meshes[1].bRuntimeSea);
	TestEqual(TEXT("the sea draws its four columns of cells"), Surface.Meshes[1].Near.ProcIndexBuffer.Num(), 4 * 8 * 6);
	TestEqual(TEXT("the sea ends where the river starts"), Surface.Meshes[1].Near.SectionLocalBox.Max.X, 4.0 * MouthCellCm, 1.0);

	// A river tile wholly in the sea's cells leaves only the sea.
	FAcWaterTileStagePlan SeaOnlyPlan;
	MakeRiverTile({FIntPoint(3, 3)}, Binding, SeaOnlyPlan, Payload);
	AcWaterBuild::FSurface SeaOnly;
	TestTrue(TEXT("a tile the sea replaces is no error"), AcWaterBuild::BuildTiledSurface(
		Terrain.View(), SeaOnlyPlan, Payload, Hover, Binding, false, {}, SeaOnly, Error));
	TestEqual(TEXT("and leaves the sea alone"), SeaOnly.Meshes.Num(), 1);
	return true;
}

#endif
