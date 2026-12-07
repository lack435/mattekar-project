#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Templates/Function.h"

/**
 * The far terrain's geometry (#4719): coarse ground past the streamed window, built from the authored
 * landblock heights (UAcWorldStreamer::GetTerrainVertex). Pure: no world, no components.
 *
 * The world is cut into tiles of TileBlocks x TileBlocks landblocks. A tile draws the landblocks inside the far
 * square and outside the window square (both centred on the player's block). Each drawn landblock is
 * SamplesPerBlock x SamplesPerBlock quads on every fourth authored vertex (0, 4, 8), so a landblock is eight
 * triangles; neighbouring tiles share their edge vertices exactly. Where a drawn block meets the window, a skirt
 * hangs from its edge so the coarse edge never shows a crack against the full-detail terrain beside it.
 */
namespace AcFarTerrainMesh
{
	constexpr int32 TileBlocks = 8;
	constexpr int32 SamplesPerBlock = 2;
	constexpr int32 TileVerts = TileBlocks * SamplesPerBlock + 1;
	/** How far a skirt hangs below the coarse edge: past the deepest dip a full-detail edge makes under it. */
	constexpr float SkirtDepthCm = 3000.0f;

	/** An inclusive square of landblocks. */
	struct FBlockRect
	{
		int32 MinX = 0;
		int32 MinY = 0;
		int32 MaxX = -1;
		int32 MaxY = -1;

		static FBlockRect Around(int32 CenterX, int32 CenterY, int32 Radius)
		{
			return {CenterX - Radius, CenterY - Radius, CenterX + Radius, CenterY + Radius};
		}
		bool Contains(int32 X, int32 Y) const
		{
			return X >= MinX && X <= MaxX && Y >= MinY && Y <= MaxY;
		}
	};

	/** A landblock vertex's height (UE cm) and terrain type; false when the landblock has no terrain. */
	using FVertexSampler = TFunctionRef<bool(uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType)>;

	/** A tile's mesh, positions relative to its AC origin (TileX, TileY) x TileBlocks landblocks, in UE axes
	 *  (x = AC x, y = -AC y, z = height). */
	struct FTileMesh
	{
		TArray<FVector> Positions;
		TArray<FVector> Normals;
		TArray<FLinearColor> Colors;
		TArray<int32> Triangles;
	};

	/** The tile holding a landblock coordinate. */
	inline int32 TileOf(int32 Block)
	{
		return Block >= 0 ? Block / TileBlocks : -((-Block + TileBlocks - 1) / TileBlocks);
	}

	/** Which of a tile's landblocks it draws: bit (LocalX * TileBlocks + LocalY), inside Far, outside Window and
	 *  inside the world's 0..255 grid. */
	uint64 DrawnBlocks(int32 TileX, int32 TileY, const FBlockRect& Window, const FBlockRect& Far);

	/** Build a tile's drawn landblocks. Empty when none of them has terrain. */
	void BuildTile(int32 TileX, int32 TileY, uint64 Drawn, const FBlockRect& Window, FVertexSampler Sample,
		FTileMesh& Out);

	/** The flat colour of a terrain type, linear (the map's palette). */
	FLinearColor TypeColor(uint8 Type);
}
