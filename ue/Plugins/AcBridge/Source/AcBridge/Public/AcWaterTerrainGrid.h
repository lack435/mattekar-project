#pragma once

#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"

struct FAcWaterTerrainOwnershipBindingV1;

// The water-ownership texel grid and the AC terrain water classification shared by the
// streamer's terrain cut, the water domain's dedicated surfaces, the sea mesh and the water
// audio. Pure: no streamer state.
namespace AcWaterTerrainGrid
{
/** Authored depth and water class in shore B (0 on land). Exposure scales the waves separately. */
ACBRIDGE_API float TerrainDerivedWaterTypeWeight(uint8 TerrainType);
/** Issue #1164: the derived shore band quantizes distance-to-land over this range, the same
 *  800 cm the ACWM reader uses (AcWaterArtifacts.cpp), so a derived edge fades like an ACWM one. */
inline constexpr int32 TerrainDerivedShoreBandCm = 800;

/** Issue #1102 / #1118: the ownership textures carry a neighbour gutter of this many texels on
 *  every side (side GridSide + 2 * gutter). One mesh cell (16 texels at grid 128) plus one, so
 *  the dedicated surface's trough-floor scan (+-1 cell, bilinear taps on texel boundaries) reads
 *  real neighbour data at a tile border and both tiles classify a shared vertex identically. */
inline constexpr int32 WaterOwnershipGutterTexels = 17;
inline int32 WaterOwnershipGutter(uint32 GridSide)
{
	return FMath::Min(WaterOwnershipGutterTexels,
		static_cast<int32>(FMath::Max<uint32>(1u, GridSide)));
}
/** Issue #1118: the dedicated surface's trough-floor scan assumes the shipped ownership grid
 *  (128 texels per block = 16 per mesh cell, taps two texels apart, a full 17-texel gutter).
 *  The parser accepts any grid up to 128, so the scan is enabled per binding through the
 *  WaterTroughScanValid material scalar only when the grid matches; any other grid floors
 *  every vertex (safe, troughs clipped). */
inline constexpr uint32 WaterTroughScanGridSide = 128u;
inline bool IsWaterTroughScanCompatible(uint32 GridSide)
{
	return GridSide == WaterTroughScanGridSide &&
		WaterOwnershipGutter(GridSide) == WaterOwnershipGutterTexels;
}

/** Issue #1119: the shore texture is RGBA8 (R8G8 before #1164) -- R is the ACWM ShoreBand (0 =
 *  shoreline, 255 = far), B the per-type wave/foam weight, A the impassable depth ramp, and
 *  G is a runtime SHORE-PROXIMITY plane built from the terrain types: 255 on the terrain
 *  waterline (the 0.5 contour of the bilinear land weight over the 9x9 vertex types), falling
 *  linearly to 0 WaterLandProximityReachTexels away (1.5 mesh cells = 36 m at grid 128). It is
 *  the distance the dedicated shore foam runs its wash along and the gate that keeps foam off an
 *  edge of the dedicated mesh that ends inside a body (classic water beyond it: the #1102
 *  fringe, a 0x10 channel inside 0x12 shallows -- no terrain waterline nearby, so G ~ 0). The
 *  offline ShoreBand cannot serve either role: the ACWM mask is 0x10-only, so every 0x10/0x12
 *  boundary reads as a shoreline there, and its distances saturate within a metre or two.
 *  Authored water is the contiguous terrain type range 0x10 WaterRunning .. 0x14 WaterDeepSea
 *  (issue #1118, M_AcTerrainSplat) plus 0x16 FauxWaterRunning, the waterfall pools (issue #1164
 *  live inspection; 0x15 between them is forestfloor). 0x17 SeaSlime is a rock texture, not water. */
inline constexpr int32 WaterLandProximityReachTexels = 24;
inline constexpr uint8 WaterTerrainTypeFirst = 0x10;
inline constexpr uint8 WaterTerrainTypeLast = 0x14;
inline constexpr uint8 FauxWaterTerrainType = 0x16;
inline bool IsWaterTerrainType(uint8 TerrainType)
{
	return (TerrainType >= WaterTerrainTypeFirst && TerrainType <= WaterTerrainTypeLast) ||
		TerrainType == FauxWaterTerrainType;
}
/** Pure: the padded (PaddedSide^2) proximity plane from shoreline sample positions given in
 *  padded texel coordinates. Texel centres are sampled; 255 at distance 0, 0 at the reach. */
ACBRIDGE_API void BuildWaterLandProximityPlane(
	int32 PaddedSide, const TArray<FVector2f>& ShorelineTexels, TArray<uint8>& OutPlane);
/** Issue #7686: marsh/mud water-tint affinity (0..1) for a non-water AC terrain type. */
ACBRIDGE_API float WaterMarshWeightForTerrainType(uint8 TerrainType);
/** The water share of the ground blend the terrain material paints (terrain_splat_inputs), from the 2x2 control
 *  texels around a point in the order 00, 10, 01, 11: each texel's base and overlay type and its overlay share. */
ACBRIDGE_API float PaintedWaterShare(const uint8 (&Types)[4][2], const float (&OverlayShares)[4], float U, float V);
/** Whether that share shows as water once a road has covered it: half way up the terrain material's own
 *  waterline ramp (shallow_water_code in terrain_splat_water.py). Below it the ground looks dry. */
ACBRIDGE_API bool IsPaintedWaterVisible(float WaterShare, float RoadWeight);
/** Issue #1102: block box -> ownership texture UV. The textures carry a WaterOwnershipGutter
 *  neighbour gutter G (side M = GridSide + 2G), so the block maps to the padded interior
 *  [G/M, 1 - G/M]; both the terrain cut and the dedicated surface must use this exact mapping. */
ACBRIDGE_API void ComputeWaterOwnershipUv(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	FLinearColor& OutScale, FLinearColor& OutOffset);
}
