#include "AcFarTerrainPrefetch.h"

#include "AcWorldStreamer.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Util/AcSeasonTerrainCover.h"
#include "Util/AcSpringAridity.h"

void FAcFarTileInputs::CopyFrom(const FIntPoint& InTile, FWordSampler InWords, FBlockSampler InAridity, FBlockSampler InShelter)
{
	using AcFarTerrainMesh::TileBlocks;
	Tile = InTile;
	constexpr int32 VertexCount = Blocks * Blocks * BlockVerts * BlockVerts;
	Heights.SetNumZeroed(VertexCount);
	Words.SetNumZeroed(VertexCount);
	Valid.SetNumZeroed(VertexCount);
	int32 Index = 0;
	for (int32 BlockX = Tile.X * TileBlocks - 1; BlockX <= (Tile.X + 1) * TileBlocks; ++BlockX)
	{
		for (int32 BlockY = Tile.Y * TileBlocks - 1; BlockY <= (Tile.Y + 1) * TileBlocks; ++BlockY)
		{
			if (BlockX < 0 || BlockX > 0xFF || BlockY < 0 || BlockY > 0xFF)
			{
				Index += BlockVerts * BlockVerts;
				continue;
			}
			const uint32 Word = (static_cast<uint32>(BlockX) << 8) | static_cast<uint32>(BlockY);
			for (int32 VertexX = 0; VertexX < BlockVerts; ++VertexX)
			{
				for (int32 VertexY = 0; VertexY < BlockVerts; ++VertexY, ++Index)
				{
					Valid[Index] = InWords(Word, VertexX, VertexY, Heights[Index], Words[Index]);
				}
			}
		}
	}
	Aridity.Reset(ClimateBlocks * ClimateBlocks);
	Shelter.Reset(ClimateBlocks * ClimateBlocks);
	for (int32 X = 0; X < ClimateBlocks; ++X)
	{
		for (int32 Y = 0; Y < ClimateBlocks; ++Y)
		{
			const int32 BlockX = Tile.X * TileBlocks - ClimateBorder + X;
			const int32 BlockY = Tile.Y * TileBlocks - ClimateBorder + Y;
			Aridity.Add(InAridity(BlockX, BlockY));
			Shelter.Add(InShelter(BlockX, BlockY));
		}
	}
}

bool FAcFarTileInputs::SampleWord(uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord) const
{
	using AcFarTerrainMesh::TileBlocks;
	const int32 LocalX = static_cast<int32>((Word >> 8) & 0xFF) - (Tile.X * TileBlocks - 1);
	const int32 LocalY = static_cast<int32>(Word & 0xFF) - (Tile.Y * TileBlocks - 1);
	if (!ensureMsgf(LocalX >= 0 && LocalX < Blocks && LocalY >= 0 && LocalY < Blocks,
		TEXT("far tile %d,%d read landblock 0x%04X outside its copy"), Tile.X, Tile.Y, Word))
	{
		return false;
	}
	const int32 Index = ((LocalX * Blocks + LocalY) * BlockVerts + VertexX) * BlockVerts + VertexY;
	if (!Valid[Index])
	{
		return false;
	}
	OutHeightCm = Heights[Index];
	OutWord = Words[Index];
	return true;
}

bool FAcFarTileInputs::SampleType(uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType) const
{
	uint16 TerrainWord = 0;
	if (!SampleWord(Word, VertexX, VertexY, OutHeightCm, TerrainWord))
	{
		return false;
	}
	OutType = static_cast<uint8>((TerrainWord >> 2) & 0x1f);
	return true;
}

float FAcFarTileInputs::SampleClimate(const TArray<float>& Values, double AcXM, double AcYM) const
{
	using AcFarTerrainMesh::TileBlocks;
	return AcSpringAridity::Sample(AcXM, AcYM, [this, &Values](int32 BlockX, int32 BlockY)
	{
		return Values[(BlockX - Tile.X * TileBlocks + ClimateBorder) * ClimateBlocks +
			BlockY - Tile.Y * TileBlocks + ClimateBorder];
	});
}

float FAcFarTileInputs::SampleAridity(double AcXM, double AcYM) const
{
	return SampleClimate(Aridity, AcXM, AcYM);
}

float FAcFarTileInputs::SampleShelter(double AcXM, double AcYM) const
{
	return SampleClimate(Shelter, AcXM, AcYM);
}

TSharedPtr<FAcPreparedFarTile> FAcFarTerrainPrefetch::Build(const FAcFarTileInputs& Inputs, uint64 Drawn, bool bWithMaps)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AcFarTilePrepare);
	const auto Sample = [&Inputs](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType)
	{
		return Inputs.SampleType(Word, VertexX, VertexY, OutHeightCm, OutType);
	};
	const auto SampleWord = [&Inputs](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
	{
		return Inputs.SampleWord(Word, VertexX, VertexY, OutHeightCm, OutWord);
	};
	const auto CoverAffinity = [](uint8 Type) { return AcSeasonTerrainCover::Winter(Type); };
	const auto SpringArid = [&Inputs](double AcXM, double AcYM) { return Inputs.SampleAridity(AcXM, AcYM); };
	const auto WinterShelter = [&Inputs](double AcXM, double AcYM) { return Inputs.SampleShelter(AcXM, AcYM); };
	TSharedPtr<FAcPreparedFarTile> Out = MakeShared<FAcPreparedFarTile>();
	Out->Sources = MakeShared<FAcFarTileSources>();
	AcFarTerrainMesh::BuildTileGround(Inputs.Tile.X, Inputs.Tile.Y, Sample, CoverAffinity, SpringArid, WinterShelter,
		Out->Sources->Ground);
	AcFarTerrainMesh::FForestCardsMesh Cards;
	AcFarTerrainMesh::BuildForestCards(Inputs.Tile.X, Inputs.Tile.Y, Drawn, SampleWord, CoverAffinity, SpringArid,
		WinterShelter, Out->Sources->Cards, Cards);
	if (bWithMaps)
	{
		AcFarTerrainMesh::BuildTileMaps(Inputs.Tile.X, Inputs.Tile.Y, SampleWord, Out->Maps);
		Out->bHasMaps = true;
	}
	return Out;
}

void FAcFarTerrainPrefetch::Request(const UAcWorldStreamer& Streamer, const FIntPoint& Tile, uint64 Drawn, bool bWithMaps)
{
	if (Tasks.Contains(Tile))
	{
		return;
	}
	TSharedRef<FAcFarTileInputs> Inputs = MakeShared<FAcFarTileInputs>();
	Inputs->CopyFrom(Tile,
		[&Streamer](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
		{
			return Streamer.GetTerrainVertexWord(Word, VertexX, VertexY, OutHeightCm, OutWord);
		},
		[&Streamer](int32 BlockX, int32 BlockY) { return Streamer.SpringAridityBlock(BlockX, BlockY); },
		[&Streamer](int32 BlockX, int32 BlockY) { return Streamer.WinterShelterBlock(BlockX, BlockY); });
	Tasks.Add(Tile, UE::Tasks::Launch(UE_SOURCE_LOCATION, [Inputs, Drawn, bWithMaps]()
	{
		return Build(*Inputs, Drawn, bWithMaps);
	}, UE::Tasks::ETaskPriority::BackgroundNormal));
}

TSharedPtr<FAcPreparedFarTile> FAcFarTerrainPrefetch::Take(const FIntPoint& Tile)
{
	UE::Tasks::TTask<TSharedPtr<FAcPreparedFarTile>> Task;
	if (!Tasks.RemoveAndCopyValue(Tile, Task))
	{
		return nullptr;
	}
	// Waiting runs a task no worker has started here, so this takes no longer than building the tile here.
	return Task.GetResult();
}
