#pragma once

#include "AcOlthoiWideRoomGeneratorBridgeFork.h"
#include "Math/IntVector.h"

/**
 * tools/world_art/olthoi_bridge_hall.py: recognition of the timber-bridge halls of one block (halls,
 * connected, match) and their fit (owners_for): the three forks, the hall's spine network and the
 * platform growth. The bake claims only the cells whose owner packs pieces or lights.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** One olthoi_bridge_hall.halls match. */
	struct FBridgeHall
	{
		/** connected()'s order. */
		TArray<uint32> Room;
		/** match()'s grid: (x, y, h) metres from the seed in the deck frame -> cell. */
		TMap<FIntVector, uint32> Grid;
		/** The deck frame ((x, y), (-y, x)). */
		int32 Axes[2][2] = {{1, 0}, {0, 1}};
		/** grid[X, Y, H], or 0 when the grid has no such bay. */
		uint32 At(int32 X, int32 Y, int32 H) const;
	};

	/** olthoi_bridge_hall.halls for one block. */
	TArray<FBridgeHall> FindBridgeHalls(const FBlockSnapshot& Block);

	/**
	 * olthoi_bridge_hall.owners_for: Rows are the hall's measured rows (survey.measured_rows(room, room)).
	 * OutOwners are every owner of the hall in the bake's order; false where Python raises.
	 */
	bool FitBridgeHall(TConstArrayView<FRow> Rows, const FBridgeHall& Hall, const FFitInputs& Inputs, FOwners& OutOwners, FString& OutError);
}
