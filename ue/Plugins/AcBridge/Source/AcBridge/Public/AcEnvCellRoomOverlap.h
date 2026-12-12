#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Box.h"
#include "Math/Transform.h"

class AActor;
struct FAcEnvCell;

/**
 * The rooms of the built surface cells, to keep another building's interior out of the one the
 * player stands in (#7837). Retail places two hilltop sanctuaries at 0xCE94 whose lower halls
 * overlap; retail draws another building's rooms only through its own openings, so from inside one
 * the other's never show, but streaming every surface cell in range would draw them through it.
 * A room is its shell mesh's box in the shell's own frame, origin-independent; it is kept after its
 * cell retires, so the overlap is still known when the cell would stream again.
 */
class FAcEnvCellRoomOverlap
{
public:
	/** Measure a built cell's room: a surface cell whose shell is a static mesh with a recorded frame. */
	void Record(uint32 CellId, const FAcEnvCell& Cell, const AActor* Shell, const FTransform* AbsoluteFrame);
	void Record(uint32 CellId, const FTransform& AbsoluteFrame, const FBox& LocalBounds);
	void Forget(uint32 CellId) { Rooms.Remove(CellId); }
	void Reset() { Rooms.Reset(); }
	/** Of Candidates, the cells outside Interior whose rooms run into one of Interior's. */
	TArray<uint32> FindOverlapping(const TSet<uint32>& Interior, const TArray<uint32>& Candidates) const;
	/** With the player in PlayerCell (its cell record, when known, gives the rest of its building by
	 *  its visible cells), take the other buildings' rooms that run into it out of the desired sets. */
	void Prune(uint32 PlayerCell, const FAcEnvCell* Cell, TSet<uint32>& InOutDesired, TSet<uint32>& InOutPortalRequired) const;

private:
	struct FRoom
	{
		FTransform AbsoluteFrame = FTransform::Identity;
		FBox LocalBounds{ForceInit};
	};
	TMap<uint32, FRoom> Rooms;
};
