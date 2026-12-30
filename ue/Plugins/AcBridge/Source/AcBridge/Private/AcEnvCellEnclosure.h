#pragma once

#include "Containers/Map.h"
#include "HAL/Platform.h"

struct FAcEnvCell;

/**
 * Whether an enclosed EnvCell (no SeenOutside) is a dungeon or a closed room of a surface building: a cottage
 * basement, a shop's back room. Retail flags only the rooms the landscape is seen from, so a basement is
 * enclosed exactly as a dungeon is. A building's closed rooms are a few cells that open onto its SeenOutside
 * rooms; a dungeon entered from a building (a crypt under a house, 1A73) opens onto it too, but runs to
 * hundreds of cells. In the retail world the enclosed regions that open onto a surface room run 1 to 12
 * cells for houses, shops and basements, and from about 15 up (most past 100) for dungeons.
 */
namespace AcEnvCellEnclosure
{
	/** The most cells of enclosed rooms, joined by their portals, that still belong to the building they open onto. */
	inline constexpr int32 MaxBuildingRoomCells = 12;

	/** True when FullCellId is an enclosed cell in a region of at most MaxBuildingRoomCells enclosed cells that
	 *  opens onto a SeenOutside cell. A cell that is SeenOutside, unknown, or without portals is false. The walk
	 *  stops once the region outgrows a building, so it reads at most MaxBuildingRoomCells + 1 cells. */
	bool IsBuildingRoom(const TMap<uint32, FAcEnvCell>& Cells, uint32 FullCellId);

	/** True when no sky can show to a player in FullCellId: neither it, nor a cell it lists as visible, nor a cell one
	 *  of those lists, is SeenOutside. The second step is for the follow camera, which stands a cell or so back from the
	 *  player and sees what that cell sees. False when any of these is missing or unclassified. */
	bool IsSkyOutOfSight(const TMap<uint32, FAcEnvCell>& Cells, uint32 FullCellId);
}
