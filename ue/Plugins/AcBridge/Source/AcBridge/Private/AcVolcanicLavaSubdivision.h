#pragma once

#include "AcWorldStreamerTerrainMeshRep.h"
#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

namespace AcVolcanicLavaSubdivision
{
	/**
	 * Subdivide cooling-lava (TerrainType 25) cells on volcanic landblocks into a ~0.60 m grid
	 * so M_AcTerrainSplat's vertex-shader heightmap WPO can recess glowing magma fissures below
	 * real 3D basalt crust walls. Handles both standard 9x9 heightmesh landblocks and
	 * building-clipped landblocks, checking both retail terrain words and baked control texels.
	 */
	bool Build(
		int32 LbX, int32 LbY, int32 VertexDim, const TArray<uint16>& TerrainWords,
		const TArray<uint8>& ControlIdx, int32 ControlRes, int32 ControlPadding, int32 BytesPerTexel,
		const AcTerrainMeshRep::FTerrainLandblockGeometry& BaseGeometry,
		TArray<FVector>& OutPositions, TArray<FVector>& OutNormals,
		TArray<FVector2D>& OutUVs, TArray<FLinearColor>& OutColors, TArray<int32>& OutTriangles);
}
