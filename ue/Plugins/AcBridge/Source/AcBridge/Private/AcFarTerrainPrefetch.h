#pragma once

#include "AcFarTerrainMesh.h"
#include "Containers/Map.h"
#include "Math/IntPoint.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class UAcWorldStreamer;

/** What a far tile is built from, whichever of its blocks are drawn. */
struct FAcFarTileSources
{
	AcFarTerrainMesh::FTileGround Ground;
	AcFarTerrainMesh::FForestCardBlocks Cards;
};

/** A copy of the terrain and the climate fields around one far tile, so that a worker can build the tile while the
 *  streamer's own records change. Covers the tile and one landblock around it. */
struct FAcFarTileInputs
{
	static constexpr int32 Blocks = AcFarTerrainMesh::TileBlocks + 2;
	static constexpr int32 BlockVerts = 9;
	/** The climate fields blend each block with its neighbours, and a tile's far edge belongs to the next block. */
	static constexpr int32 ClimateBorder = 2;
	static constexpr int32 ClimateBlocks = AcFarTerrainMesh::TileBlocks + 2 * ClimateBorder + 1;

	FIntPoint Tile{0, 0};
	TArray<float> Heights;
	TArray<uint16> Words;
	TArray<bool> Valid;
	TArray<float> Aridity;
	TArray<float> Shelter;

	using FWordSampler = TFunctionRef<bool(uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)>;
	using FBlockSampler = TFunctionRef<float(int32 BlockX, int32 BlockY)>;

	/** Copies what the samplers give; on the game thread, as they read the streamer's records. */
	void CopyFrom(const FIntPoint& InTile, FWordSampler InWords, FBlockSampler InAridity, FBlockSampler InShelter);
	bool SampleWord(uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord) const;
	bool SampleType(uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType) const;
	float SampleAridity(double AcXM, double AcYM) const;
	float SampleShelter(double AcXM, double AcYM) const;

private:
	float SampleClimate(const TArray<float>& Values, double AcXM, double AcYM) const;
};

/** A far tile's sources, and its surface maps if the tile has none yet. */
struct FAcPreparedFarTile
{
	TSharedPtr<FAcFarTileSources> Sources;
	bool bHasMaps = false;
	AcFarTerrainMesh::FTileMaps Maps;
};

/**
 * Builds the far tiles a landblock crossing will redraw on workers, before the player reaches the edge (#9385).
 * Built from scratch in the frames of the crossing, they took 2-4 ms each. The result does not depend on which blocks
 * are drawn when it is used: the forest cards check each block against the drawn ones, and make again those that differ.
 */
class FAcFarTerrainPrefetch final
{
public:
	~FAcFarTerrainPrefetch() { Reset(); }

	/** Starts a tile. Drawn is the blocks it is expected to draw; bWithMaps also bakes its maps. */
	void Request(const UAcWorldStreamer& Streamer, const FIntPoint& Tile, uint64 Drawn, bool bWithMaps);
	/** The tile, or null when it was never asked for. Waits for one that is not finished; forgets it. */
	TSharedPtr<FAcPreparedFarTile> Take(const FIntPoint& Tile);
	bool Contains(const FIntPoint& Tile) const { return Tasks.Contains(Tile); }
	bool IsEmpty() const { return Tasks.IsEmpty(); }
	/** Forgets every tile; a worker still building one finishes on its own copy. */
	void Reset() { Tasks.Empty(); }

	static TSharedPtr<FAcPreparedFarTile> Build(const FAcFarTileInputs& Inputs, uint64 Drawn, bool bWithMaps);

private:
	TMap<FIntPoint, UE::Tasks::TTask<TSharedPtr<FAcPreparedFarTile>>> Tasks;
};
