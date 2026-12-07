#pragma once

#include <cstdint>

namespace AcCore
{
	// A land coordinate is one 24 m cell. The world map uses ten cells to a unit.
	constexpr double LandCoordinateToMap(int32_t LandCoordinate)
	{
		return (LandCoordinate - 1024) * 0.1 + 0.5;
	}

	// Convert the outdoor cell itself, without using the position within it.
	constexpr bool FindLandCellCoordinates(uint32_t CellId, double& OutEastWest, double& OutNorthSouth)
	{
		const uint32_t Cell = CellId & 0xFFFFu;
		const uint32_t LandblockX = CellId >> 24;
		const uint32_t LandblockY = (CellId >> 16) & 0xFFu;
		if (Cell < 1u || Cell > 64u || LandblockX == 255u || LandblockY == 255u)
		{
			return false;
		}
		OutEastWest = LandCoordinateToMap(static_cast<int32_t>(LandblockX * 8u + (Cell - 1u) / 8u));
		OutNorthSouth = LandCoordinateToMap(static_cast<int32_t>(LandblockY * 8u + (Cell - 1u) % 8u));
		return true;
	}
}
