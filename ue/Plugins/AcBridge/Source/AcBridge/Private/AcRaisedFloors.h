#pragma once

#include "AcTerrainGroundCoverage.h"
#include "Containers/StaticArray.h"

struct FAcEnvCell;

/** Where a building's floor stands just above terrain that is still drawn: whatever grows there comes up
 *  through the floor (#9369). The terrain cut takes only the floors level with the ground. */
namespace AcRaisedFloors
{
	/** Ordinary grasses stand up to about 0.85 m, so under a higher floor they hardly show. The window sills of
	 *  some 2,500 cottages are faces 0.85 to 1.1 m up in the wall: a limit that reaches them would clear the
	 *  grass outside. */
	inline constexpr double MaximumAboveCm = 80.0;

	/** A block's 9x9 terrain heights in AC cm, index X * 9 + Y. */
	using FHeights = TStaticArray<float, 81>;

	/** Append the plan outlines (landblock-local AC cm, convex) of the parts of a room's floors that stand 0 to
	 *  MaximumAboveCm over the block's terrain. An opening onto the landscape is no floor. */
	void Append(uint32 LandblockWord, const FHeights& Heights, const FAcEnvCell& Room,
		TArray<FAcTerrainGroundCoverage::FPolygon>& OutFloors);
}
