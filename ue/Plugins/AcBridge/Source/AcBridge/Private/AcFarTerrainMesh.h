#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"

/**
 * The far terrain's geometry (#4719): coarse ground past the streamed window, built from the authored
 * landblock heights (UAcWorldStreamer::GetTerrainVertex). Pure: no world, no components.
 *
 * The world is cut into tiles of TileBlocks x TileBlocks landblocks. A tile draws the landblocks inside the far
 * square and outside the window square (both centred on the player's block). Each drawn landblock is
 * SamplesPerBlock x SamplesPerBlock quads (8x8 = 128 triangles at the native 24 m vertex spacing); neighbouring
 * tiles share their edge vertices exactly. Where a drawn block meets the window, a skirt hangs from its edge so
 * the far edge never shows a crack against the full-detail terrain beside it.
 */
namespace AcFarTerrainMesh
{
	constexpr int32 TileBlocks = 8;
	/** Full native 24 m AC vertex spacing (8 quads per 192 m landblock, 128 tris/block, TileVerts = 65):
	 *  zero skipped mountain summit vertices and 1:1 alignment with the 65x65 baked maps (#8816). */
	constexpr int32 SamplesPerBlock = 8;
	constexpr int32 TileVerts = TileBlocks * SamplesPerBlock + 1;
	/** Full authored 24 m vertex resolution across an 8x8 landblock tile (65x65 texels, texel-center aligned). */
	constexpr int32 MapResolution = TileBlocks * 8 + 1;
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
	/** Same vertex with its full 16-bit AC terrain word (road bits 0..1, type bits 2..6, scenery bits 11..15). */
	using FVertexWordSampler = TFunctionRef<bool(uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)>;
	/** True when a landblock inside the streamed window already has a realized full-detail terrain actor. */
	using FBlockRealized = TFunctionRef<bool(uint32 Word)>;
	/** A terrain type's winter cover, 0..1 (AcSeasonTerrainCover::Winter, whatever the season). */
	using FCoverAffinity = TFunctionRef<float(uint8 Type)>;

	/** Settled snow's flat colour, linear (ADR 0062, #7912): the streamed ground's snow (AcSnowShading.ush
	 *  AcSnowAlbedo 0.66, 0.70, 0.76) scaled so its brightest channel is 1. Vertex colours clamp at 1 and the tiles'
	 *  tone (ac.FarTerrain.Albedo, 0.55) multiplies them, so this is the brightest snow of that hue the far tiles can
	 *  show; it lands within ~15% of the near snow at the window edge. The vertex alpha carries the cover, which
	 *  M_AcFarTerrain's shared snow shading reads. */
	inline const FLinearColor SettledSnowColor(0.868f, 0.921f, 1.0f);

	/** Per-tile runtime-baked 24 m maps (65x65, row = AC North / J, col = AC East / I).
	 *  - NormalCanopyPixels (linear RGBA8): R,G = 24 m world normal XY, B = woodland canopy massing, A = valley cavity.
	 *  - AlbedoFeaturePixels (sRGB RGB + linear A): RGB = 24 m terrain + road color, A = water/sea mask (0/128/255). */
	struct FTileMaps
	{
		TArray<FColor> NormalCanopyPixels;
		TArray<FColor> AlbedoFeaturePixels;
	};

	/** A tile's mesh, positions relative to its AC origin (TileX, TileY) x TileBlocks landblocks, in UE axes
	 *  (x = AC x, y = -AC y, z = height). */
	struct FTileMesh
	{
		TArray<FVector> Positions;
		TArray<FVector> Normals;
		TArray<FLinearColor> Colors;
		/** UV0 carries meadow eligibility and local growth stage, independent of the live season. */
		TArray<FVector2D> SpringMeadow;
		/** UV1 carries autumn turf exposure and stage. Sheltered islands keep their colour. */
		TArray<FVector2D> AutumnMeadow;
		/** UV2 carries water surface flags (X = 1 for water types, Y = 1 for sea types) so
		 *  M_AcFarTerrain matches M_AcWaterSurface across the streamed window edge (#8354). */
		TArray<FVector2D> WaterMask;
		/** UV3 carries texel-centered tile UV for the 65x65 24 m NormalCanopy / AlbedoFeature maps (#8816). */
		TArray<FVector2D> TileUV;
		TArray<int32> Triangles;

		void Reset()
		{
			Positions.Reset();
			Normals.Reset();
			Colors.Reset();
			SpringMeadow.Reset();
			AutumnMeadow.Reset();
			WaterMask.Reset();
			TileUV.Reset();
			Triangles.Reset();
		}
	};

	/** Per-tile procedural distant forest ridge silhouette cross-cards (#8998), positioned relative to the
	 *  tile's AC origin and drawn as section 1 of the tile's procedural mesh component with M_AcFarForestCards. */
	struct FForestCardsMesh
	{
		TArray<FVector> Positions;
		TArray<FVector> Normals;
		/** RGB = (CanopyDensity, AutumnExposure, RidgeExposure), A = VertexSnowCover. */
		TArray<FLinearColor> Colors;
		/** UV0 = (u, v) on the multi-tree copse strip (v = 0 base, v = 1 crown top). */
		TArray<FVector2D> CardUV;
		/** UV1 = (Seed, ConiferShare) for procedural multi-crown silhouette variation. */
		TArray<FVector2D> CardMeta;
		/** UV2 = (CardHeightCm, 0) for smooth distance-based WPO emergence past the streamed window. */
		TArray<FVector2D> CardHeight;
		TArray<int32> Triangles;

		void Reset()
		{
			Positions.Reset();
			Normals.Reset();
			Colors.Reset();
			CardUV.Reset();
			CardMeta.Reset();
			CardHeight.Reset();
			Triangles.Reset();
		}
	};

	/** A tile's grid vertices, which no choice of drawn blocks changes. The tiles beside the streamed window redraw
	 *  for every block that streams in or out, so the domain keeps theirs (#9385). */
	struct FTileGround
	{
		/** The TileVerts x TileVerts grid, without triangles. */
		FTileMesh Grid;
		/** Which grid points have terrain, with a one-point border. */
		TArray<bool> Valid;

		void Reset()
		{
			Grid.Reset();
			Valid.Reset();
		}
	};

	/** A tile's forest cards block by block. A block's cards depend on the drawn blocks around it only, so a redraw
	 *  makes again just those near a block that changed (#9385). */
	struct FForestCardBlocks
	{
		FIntPoint GridTile{INT32_MIN, INT32_MIN};
		TArray<float> Heights;
		TArray<uint16> Words;
		TArray<uint8> Valid;
		TArray<FForestCardsMesh> Blocks;
		/** The drawn blocks around each block its cards were made for. */
		TArray<uint16> Neighbours;

		void Invalidate()
		{
			GridTile = FIntPoint(INT32_MIN, INT32_MIN);
		}
	};

	/** Bounded GameThread scratch reused across UAcFarTerrainDomain::BuildPendingTiles and freed once PendingTiles empties. */
	struct FBuildScratch
	{
		TArray<float> GroundHeights;
		TArray<uint8> GroundTypes;
		TArray<float> MapHeights;
		TArray<uint16> MapWords;
		TArray<uint8> MapValid;
		FTileGround NonNearGround;
		FTileMesh Mesh;
		FTileMaps Maps;
		FForestCardBlocks NonNearCardsBlocks;
		FForestCardsMesh Cards;
	};

	/** The tile holding a landblock coordinate. */
	inline int32 TileOf(int32 Block)
	{
		return Block >= 0 ? Block / TileBlocks : -((-Block + TileBlocks - 1) / TileBlocks);
	}

	/** Which of a tile's landblocks it draws: bit (LocalX * TileBlocks + LocalY), inside Far, outside Window and
	 *  inside the world's 0..255 grid. */
	uint64 DrawnBlocks(int32 TileX, int32 TileY, const FBlockRect& Window, const FBlockRect& Far);
	/** Residency-aware cutout: keeps far terrain drawn under a Window block until IsRealized(Word) returns true. */
	uint64 DrawnBlocks(int32 TileX, int32 TileY, const FBlockRect& Window, const FBlockRect& Far,
		FBlockRealized IsRealized);
	/** A place far terrain is drawn around: the player's, or one behind character select (#9476). */
	struct FFarView
	{
		FBlockRect Window;
		FBlockRect Far;
	};
	/** The same around several places at once: inside any Far, and a block realized in any Window is left out. */
	uint64 DrawnBlocks(int32 TileX, int32 TileY, TConstArrayView<FFarView> Views, FBlockRealized IsRealized);

	/** #8111: Spring aridity at an absolute AC position in metres (UAcWorldStreamer::SampleSpringAridity). */
	using FSpringArid = TFunctionRef<float(double AcXM, double AcYM)>;
	/** #8155: Winter's shelter at an absolute AC position in metres (UAcWorldStreamer::SampleWinterShelter). */
	using FWinterShelter = TFunctionRef<float(double AcXM, double AcYM)>;

	/** Build a tile's drawn landblocks. Empty when none of them has terrain. Arid ground keeps only
	 *  AcSeasonSpringAridMeadow of its meadow eligibility; sheltered ground takes less cover (AcWinterShelter::Apply). */
	void BuildTile(int32 TileX, int32 TileY, uint64 Drawn, const FBlockRect& Window, FVertexSampler Sample,
		FCoverAffinity CoverAffinity, FSpringArid SpringArid, FWinterShelter WinterShelter, FTileMesh& Out);
	/** BuildTile in two steps: the grid, then the triangles and skirts of the drawn blocks. */
	void BuildTileGround(int32 TileX, int32 TileY, FVertexSampler Sample, FCoverAffinity CoverAffinity,
		FSpringArid SpringArid, FWinterShelter WinterShelter, FTileGround& Out);
	void BuildTileGround(int32 TileX, int32 TileY, FVertexSampler Sample, FCoverAffinity CoverAffinity,
		FSpringArid SpringArid, FWinterShelter WinterShelter, FTileGround& Out, FBuildScratch& Scratch);
	void BuildTileFaces(int32 TileX, int32 TileY, uint64 Drawn, const FBlockRect& Window, const FTileGround& Ground,
		FTileMesh& Out);
	/** The same with no arid or sheltered ground. */
	void BuildTile(int32 TileX, int32 TileY, uint64 Drawn, const FBlockRect& Window, FVertexSampler Sample,
		FCoverAffinity CoverAffinity, FTileMesh& Out);

	/** Bake the tile's 65x65 24 m Normal/Canopy/Cavity and Albedo/Road/Water maps from full terrain words (#8816). */
	void BuildTileMaps(int32 TileX, int32 TileY, FVertexWordSampler SampleWord, FTileMaps& OutMaps);
	void BuildTileMaps(int32 TileX, int32 TileY, FVertexWordSampler SampleWord, FTileMaps& OutMaps, FBuildScratch& Scratch);

	/** Give the volcanic ash of a tile's blocks (bits as DrawnBlocks) the grey of the streamed ground's. The map's colour
	 *  for it, which the far ground takes, is a scorched brown: from up close, on a block this ground stands in for, the
	 *  change to its own ground showed (#9798). */
	void PaintAshAsNear(uint64 Blocks, TArray<FColor>& AlbedoFeaturePixels);

	/** Build procedural distant forest ridge silhouette cross-cards on wooded drawn blocks of a tile (#8998). */
	void BuildForestCards(int32 TileX, int32 TileY, uint64 Drawn, FVertexWordSampler SampleWord,
		FCoverAffinity CoverAffinity, FSpringArid SpringArid, FWinterShelter WinterShelter, FForestCardsMesh& Out);
	/** The same, reusing what InOutBlocks holds of this tile from an earlier build (empty = nothing). */
	void BuildForestCards(int32 TileX, int32 TileY, uint64 Drawn, FVertexWordSampler SampleWord,
		FCoverAffinity CoverAffinity, FSpringArid SpringArid, FWinterShelter WinterShelter,
		FForestCardBlocks& InOutBlocks, FForestCardsMesh& Out);

	/** Woodland canopy density (0..1) from an AC terrain word, excluding water and road cells. */
	float WoodlandCanopy(uint16 TerrainWord);

	/** Conifer vs broadleaf species mix (0 = broadleaf, 1 = spruce/fir conifer) from AC scenery slot, latitude and height. */
	float WoodlandConiferShare(uint16 TerrainWord, double NorthM, float HeightM);

	/** The flat colour of a terrain type, linear (the map's palette). */
	FLinearColor TypeColor(uint8 Type);

	/** RGB stores the terrain type's flat colour. BuildTile scales terrain affinity by latitude and elevation.
	 *  Alpha stores that site cover clamped to [0, 1] and then multiplied by the Winter slope mean (AcSeasonWinterSlopeMean). M_AcFarTerrain
	 *  scales alpha by the Winter weight. Spring and Autumn have separate meadow channels. */
	FLinearColor SeasonalTypeColor(uint8 Type, float SiteCover, float NormalZ);
}
