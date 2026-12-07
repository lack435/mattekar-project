#pragma once

#include "AcOlthoiWideRoomGeneratorPatch.h"

/**
 * ue/Tools/lod_budget.py's surface measure and swap rule, and the ACOF v1 level encoding of
 * tools/world_art/olthoi_wide_room_cache.py, for the wide Olthoi room generator (#4432).
 */
namespace AcOlthoiWideRoomGenerator
{
	/** One triangle's corners in centimetres. */
	struct FTriangle
	{
		FVector A{ForceInit};
		FVector B{ForceInit};
		FVector C{ForceInit};
	};

	/** lod_budget.surface_move: the p95 distance between two levels' surfaces, both ways. False on an empty level. */
	bool SurfaceMove(TConstArrayView<FTriangle> Fine, TConstArrayView<FTriangle> Coarse, double& OutMove,
		int32 Samples = 1500, uint64 Seed = 3931);
	/** dungeon_lod_budget.swap_distances with the dungeon floors (2500, 6000, 15000 cm). */
	TArray<double> SwapDistances(TConstArrayView<double> Moves);
	/** olthoi_wide_room_cache.lod_plan: the swap distances of four fitted levels. */
	bool LodPlan(TConstArrayView<FMesh> Levels, TArray<double>& OutSwaps);
	/** olthoi_wide_room_cache.encode_levels: four levels as <II counts, nine float32 per vertex, uint32 indices. */
	bool EncodeLevels(TConstArrayView<FMesh> Levels, TArray<uint8>& OutBytes);
}
