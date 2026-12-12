#pragma once

#include "AcWorldStreamerTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Vector.h"

namespace AcWorldStreamerWaterFlow
{
	/**
	 * Pack global vertex lattice coordinate (Gx, Gy) in [0..2048] into a single key.
	 * Gx = LbX * Cells + Vx, Gy = LbY * Cells + Vy.
	 */
	constexpr uint32 PackGlobalVertexKey(int32 Gx, int32 Gy)
	{
		return (static_cast<uint32>(Gx) << 12) | (static_cast<uint32>(Gy) & 0xFFFu);
	}

	/**
	 * Issue #7727: Solve the global downstream river flow field across all running-water
	 * vertices (0x10 WaterRunning / 0x16 FauxWaterRunning) in WorldTerrain.
	 *
	 * Because ~99% of Dereth's running-water vertices are flat (dh == 0 across multi-kilometre
	 * stretches), a local 3x3 gradient cannot determine downstream direction. Solving a global
	 * Poisson potential (nabla^2 Phi = -1, Phi = 0 at sea / lowest outlets, zero-flux banks)
	 * per connected river network yields smooth downstream streamlines that converge tributaries,
	 * follow meanders, split/rejoin around islands, slow near banks, and accelerate over sloped
	 * rapids.
	 *
	 * Each entry in OutFlowByVertex stores FVector3f(UeDirX, UeDirY, Speed01), where
	 * (UeDirX, UeDirY) is a unit 2D vector in UE world axes (+AC_X, -AC_Y) and Speed01 in [0, 1]
	 * encodes bank drag and slope/rapids acceleration.
	 */
	void BuildRiverFlowField(
		const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
		const TArray<float>& HeightTable,
		int32 VertexDim,
		TMap<uint32, FVector3f>& OutFlowByVertex);

	/**
	 * Rasterize the global river flow field onto one landblock's 3x3-padded ownership texture
	 * grid (PaddedSide x PaddedSide) as 8-bit channels matching ComputeWaterOwnershipUv:
	 *   OutDirX  : UeDirX in [-1, 1] -> [0..255] (128 = 0)
	 *   OutDirY  : UeDirY in [-1, 1] -> [0..255] (128 = 0)
	 *   OutSpeed : Speed01 in [0, 1] -> [0..255] (0 = no flow)
	 *
	 * Extrapolates river directions 2 lattice steps onto adjacent bank vertices so shallow
	 * riverbank water on M_AcTerrainSplat samples the exact same bank-tangent flow vector as
	 * M_AcWaterSurface with zero seam across the coverage cut or landblock borders.
	 */
	void SampleFlowPlanes(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		int32 PaddedSide,
		int32 VertexDim,
		float CellCm,
		int32 GutterTexels,
		const TMap<uint32, FVector3f>& FlowByVertex,
		TArray<uint8>& OutDirX,
		TArray<uint8>& OutDirY,
		TArray<uint8>& OutSpeed);

	/**
	 * Issue #7768: True iff every terrain vertex in the landblock has a water type in 0x10..0x14,
	 * matching AC's bWholeBlockWet impassable-water collision rule (AcTransitionGeometry.cpp).
	 */
	bool IsWholeLandblockImpassableWater(
		const FAcLandblockTerrain* Terrain,
		int32 VertexDim);

	/**
	 * Issue #7768: Rasterize a world-continuous signed distance ramp to the nearest impassable
	 * all-water landblock boundary onto a landblock's padded ownership grid (packed into
	 * WaterShoreDistance.A):
	 *   0   = >= 900 cm inside passable water
	 *   128 = exact bWholeBlockWet physics collision boundary
	 *   255 = >= 900 cm inside an impassable all-water landblock
	 */
	void SampleImpassableWaterDropOffPlane(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		int32 PaddedSide,
		int32 VertexDim,
		float CellCm,
		int32 GutterTexels,
		const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
		TArray<uint8>& OutDropOff);
}
