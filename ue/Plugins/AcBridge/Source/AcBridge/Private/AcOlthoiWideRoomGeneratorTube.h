#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/** The plated tube the spine, climb and ramp fitters sweep: ring layout, side faces and end caps. */
namespace AcOlthoiWideRoomGenerator
{
	/** Sides per ring at each level: (18, 14, 10, 8). */
	inline constexpr int32 TubeSides[4] = {18, 14, 10, 8};

	/** The last ring of a swept chunk, in the vertex order the next sweep continues from. */
	struct FRing
	{
		TArray<FVector> Vertices;
		TArray<FVector2D> Uvs;
		TArray<FVector4> Colors;
	};

	/** [start, *range(start + step, end, step), end] with step (1, 2, 4, 8)[Level]. */
	TArray<int32> RingIndices(int32 Start, int32 End, int32 Level);
	/** The quads between consecutive rings: (a, c, b, a, d, c), clockwise outward in UE. */
	void AppendTubeFaces(FMesh& Mesh, int32 Offset, int32 RingCount, int32 Sides);
	/** The two end caps: a centre vertex (the compensated mean of its ring) fanned to the ring. */
	void AppendTubeCaps(FMesh& Mesh, int32 Offset, int32 RingCount, int32 Sides, TFunctionRef<FVector2D(int32 Ring)> CapUv);
}
