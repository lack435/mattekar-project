#pragma once

// File-local pieces AcDrudgeHall.cpp and AcDrudgeHallDoorways.cpp share.

#include "AcWorldStreamerTypes.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"

namespace AcDrudgeHallPrivate
{
inline constexpr uint32 LowerHallWall = 0x08000115;
inline constexpr uint32 LowerHallFloor = 0x08000114;
inline constexpr uint32 UpperHallWall = 0x0800018E;
inline constexpr uint32 LandingWall = 0x08000116;
inline constexpr uint32 UpperHallCeiling = 0x0800011F;

/** The opening the doorway donor is built round (art-lab hall_doorway.py), metres, and how near a
 *  doorway must come to it. */
inline constexpr double DoorwayWidth = 3.3333;
inline constexpr double DoorwayHeight = 3.0;
inline constexpr double DoorwayTolerance = 0.03;
/** How far under a doorway's foot its quoins are bedded. The donor's sill lies wholly below that: a
 *  doorway standing on a floor is cut off there, and only one raised in its wall keeps the sill. */
inline constexpr double DoorwayBedding = 0.022;
/** Height just below the timber lintel's underside and wrapped iron straps (274.2 cm in hall_doorway.mesh.bin),
 *  plus the lintel's jamb bearing (54 cm), proudness (19 cm), and flush setback into the wall (11.8 cm).
 *  Sliding a hanging-obstructed doorway's lintel back by DoorwayLintelSetBack puts the oak face flush with the
 *  hall stone (~8.1 cm vs 7.55 cm stone peaks) so retail hangings hang free in front while the beam still covers
 *  the adjacent passage's ceiling plank ends and corner timbers (#10303). */
inline constexpr double DoorwayLintelUnderside = 2.74;
inline constexpr double DoorwayLintelBearing = 0.54;
inline constexpr double DoorwayLintelProud = 0.19;
inline constexpr double DoorwayLintelSetBackCm = 11.8;

/** A doorway in a wall: a patch of that wall's plane, the opening's middle along it and its sill (metres),
 *  and whether it is raised in the wall (the upper hall's, over the lower wall) or stands on a floor. */
struct FHallDoorway
{
	int32 Patch = INDEX_NONE;
	double Middle = 0.0;
	double Sill = 0.0;
	bool bRaised = false;
};

/** Whether a patch is one of the hall walls the donor panel covers. */
bool IsHallWall(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch);
/** The cell's quarter turn about the vertical (0 to 3), or INDEX_NONE when it stands otherwise. */
int32 QuarterTurn(const FAcEnvCell& Cell);
/** A cell's place on the world's ten-metre grid. */
FIntPoint GridPlace(const FAcEnvCell& Cell);
TArray<FHallDoorway> FindDoorways(const FAcEnvCell& Cell, uint32 Mask);
/** Whether a retail wall hanging or mount crosses this doorway's lintel band (#10303). */
bool IsDoorwayLintelBlocked(const FAcEnvCell& Cell, const FHallDoorway& Doorway);
}
