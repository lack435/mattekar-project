#pragma once

#include "AcUploadedMeshComponent.h"
#include "AcWaterArtifacts.h"
#include "AcWorldStreamerTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "ProceduralMeshComponent.h"

// Everything a dedicated water block needs that is plain computation: its ownership planes and
// its mesh sections. The water domain runs these on a worker against an FTerrain copy (#9361);
// only the textures, components and materials are made on the game thread.
namespace AcWaterBuild
{
	struct FTerrainView
	{
		int32 VertexDim = 0;
		float CellSizeM = 0.0f;
		const TArray<float>& HeightTable;
		const TMap<uint32, FAcLandblockTerrain>& World;
	};

	/** The terrain that shapes one block's water, copied by UAcWorldStreamer::CaptureWaterTerrain. */
	struct FTerrain
	{
		int32 VertexDim = 0;
		float CellSizeM = 0.0f;
		TArray<float> HeightTable;
		TMap<uint32, FAcLandblockTerrain> World;     // 5x5 blocks
		TMap<uint32, FAcLandblockTerrain> DatBlocks; // of the 3x3 blocks, those a world DAT replaces
		TMap<uint32, FVector3f> RiverFlow;           // the 3x3 blocks' vertices

		FTerrainView View() const { return {VertexDim, CellSizeM, HeightTable, World}; }
		const FAcLandblockTerrain* FindRendered(uint32 Landblock) const
		{
			const FAcLandblockTerrain* Dat = DatBlocks.Find(Landblock);
			return Dat ? Dat : World.Find(Landblock);
		}
	};

	/** The three RGBA8 ownership textures' texels, Side texels a side. */
	struct FPlanes
	{
		int32 Side = 0;
		TArray<uint8> Coverage;
		TArray<uint8> Boundary;
		TArray<uint8> Shore;
		/** The shore distance field coastal tessellation and spray follow; empty for open water. */
		TArray<uint8> SurfProximity;
	};

	/** One component's sections. Far and Spray are empty where the surface has none. */
	struct FMesh
	{
		FProcMeshSection Near;
		FProcMeshSection Far;
		FProcMeshSection Spray;
		/** Open sea in a river's block: it wears the runtime sea's look and phase, not the river's. */
		bool bRuntimeSea = false;
		/** The sections as their components take them (PackSurface). */
		FAcPackedMeshSection PackedNear;
		FAcPackedMeshSection PackedFar;
		FAcPackedMeshSection PackedSpray;
	};

	struct FSurface
	{
		TArray<FMesh> Meshes;
		float BaseZcm = 0.0f;
		float BaseZMinCm = 0.0f;
		float BaseZMaxCm = 0.0f;
	};

	/** Lays every mesh out for the card and frees the sections it was laid out from. */
	void PackSurface(FSurface& Surface);
	bool HasTerrainDerivedWater(const FTerrainView& Terrain, uint32 Landblock);
	/** See UAcWorldStreamer::SampleTerrainDerivedWater. */
	void SampleTerrainDerivedWater(const FTerrainView& Terrain, double AcXcm, double AcYcm,
		float& OutLandWeight, float& OutTypeWeight);
	/** One vertex of the terrain-derived sheet (grid coordinates may run one past the block edge
	 *  into the neighbour). False when the vertex is land with no water neighbour. */
	bool ResolveSheetVertexZ(const FTerrainView& Terrain, int32 LbX, int32 LbY, int32 GX, int32 GY,
		float& OutSheetZcm, bool& bOutWaterVertex);
	/** #8572: a cell of an ACWM block that the runtime sea draws. The offline reconstruction covers type 0x10
	 *  only, so the sea at a river's mouth has no mask or tile of its own. True for a cell with a sea-typed
	 *  corner, except a cascade that drops into the sea. */
	bool IsRuntimeSeaCell(const FTerrainView& Terrain, uint32 Landblock, int32 CellX, int32 CellY);
	/** Those cells as a mask over the block's padded planes (row-major, gutter included). */
	TArray<bool> BuildRuntimeSeaTexels(const FTerrainView& Terrain, const FAcWaterTerrainOwnershipBindingV1& Binding);
	/** Give those cells of an ACWM binding the terrain-derived coverage the neighbouring sea blocks have. */
	void AddRuntimeSeaCoverage(const FTerrainView& Terrain, FAcWaterTerrainOwnershipBindingV1& Binding);
	/** Issue #1164: the flat sheet a terrain-derived region renders, in absolute AC centimetres
	 *  (x, y, z). One cell is emitted per 24 m terrain cell that has at least one water-typed
	 *  corner; a water corner keeps its authored height, a land corner takes the lowest water
	 *  height among its eight neighbours (across landblock edges) so the sheet stays level under
	 *  the bank instead of climbing it, and shared vertices resolve identically in both blocks.
	 *  Triangles use the terrain's own diagonal split. False without a terrain record or when no
	 *  cell qualifies. bRuntimeSeaOnly keeps only the cells of IsRuntimeSeaCell. */
	bool BuildTerrainDerivedSheet(const FTerrainView& Terrain, uint32 Landblock,
		TArray<FVector>& OutPositionsAcCm, TArray<int32>& OutTriangles, bool bRuntimeSeaOnly = false);

	/** Rasterize the bilinear coverage of a binding from PrepareTerrainDerivedWaterBinding, with full
	 *  validity and no route boundary. False when no texel holds water. */
	bool FillTerrainDerivedCoverage(const FTerrainView& Terrain, FAcWaterTerrainOwnershipBindingV1& Binding);
	/** The bound block's own planes, packed for the textures and without the neighbour gutter. */
	bool BuildResourcePlanes(const FAcWaterTerrainOwnershipBindingV1& Binding,
		TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
		TArray<uint8>& OutShoreBand, FString& OutError);
	// Issue #1102: (GridSide + 2G)^2 planes = the exact block planes plus a G-texel gutter
	// (WaterOwnershipGutter) copied from the eight neighbour ACWM regions, so bilinear and blurred
	// reads agree across landblock joints and the #1118 trough-floor scan sees a full cell of
	// neighbour. Issue #1164: a neighbour (or the bound block itself) without an ACWM region takes
	// its TERRAIN-DERIVED planes when its record carries water, else it is land (coverage 0,
	// validity 0, shore 255). The runtime-sea cells of an ACWM block take derived planes too (#8572).
	// OutTypeWeight is the per-texel wave/foam weight (255 on every ACWM texel, the per-type weight
	// on derived ones).
	bool BuildPaddedPlanes(const FTerrainView& Terrain,
		const FAcWaterTerrainOwnershipBindingV1& Binding, const FAcWaterArtifactGroup& Artifacts,
		TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
		TArray<uint8>& OutShoreBand, TArray<uint8>& OutTypeWeight, FString& OutError);
	bool BuildPlanes(const FTerrain& Terrain, const FAcWaterTerrainOwnershipBindingV1& Binding,
		const FAcWaterArtifactGroup& Artifacts, FPlanes& OutPlanes, FString& OutError);

	/** The one flat sheet of a terrain-derived region. bSea adds the swell mesh, spray and far mesh. */
	bool BuildTerrainDerivedSurface(const FTerrainView& Terrain, const FAcWaterTerrainOwnershipBindingV1& Binding,
		bool bSea, TConstArrayView<uint8> SurfProximity, FSurface& OutSurface, FString& OutError);
	/** One mesh per ACWT tile in Payload. HoverVertices has a flag per vertex of every tile in order:
	 *  true where the water hangs more than 4 m above the land. The block's sea cells leave their tile for
	 *  one terrain-derived sheet, the last mesh. */
	bool BuildTiledSurface(const FTerrainView& Terrain, const FAcWaterTileStagePlan& Plan, TConstArrayView<uint8> Payload,
		TConstArrayView<bool> HoverVertices, const FAcWaterTerrainOwnershipBindingV1& Binding,
		bool bSea, TConstArrayView<uint8> SurfProximity, FSurface& OutSurface, FString& OutError);
}
