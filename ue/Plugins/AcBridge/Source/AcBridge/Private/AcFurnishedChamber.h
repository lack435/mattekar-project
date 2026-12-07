#pragma once

#include "AcDungeonSpaces.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

struct FAcEnvCell;
class UStaticMeshComponent;

/**
 * The Academy set: the Training Academy's plaster room
 * finish, dressed from each cell's edges rather than its shape. Every plaster room cell takes
 * per-side foundation modules (an opening and the two end treatments, art-lab
 * academy-junction-v1) and the floor, so open multi-cell halls continue across their cells.
 * A room under a ceiling cap takes the closed ceiling and corner posts. A double-height room's
 * upper storey takes the plaster, an oak plate on the storey line and the ceiling under its own
 * top, and the room below it a braced post running up through both storeys (academy-junction-v1).
 */
namespace AcFurnishedChamber
{
inline constexpr uint32 HearthId = 0x0200034D;
inline constexpr uint32 DoorSetupId = 0x020005DA;
inline constexpr uint32 MetalDoorSetupId = 0x020005F1;
inline constexpr uint32 MembraneDoorSetupId = 0x020005F2;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/");
/** Shell tag of a room that took the kit; its door and hearth look for it. */
inline const FName RoomTag = TEXT("FurnishedChamberRoom");

/**
 * What one cell takes: a module per walled side (foundation sides in a room, oak plates in an
 * upper storey), the floor, the ceiling and, in a room, posts at its inside corners.
 */
struct FRoomPlan
{
	struct FSide
	{
		FName Module;          // e.g. SideArchCC: opening, then the L and R end treatments
		float YawDegrees = 0;  // turns the module's canonical -X wall onto this side (UE local)
	};
	TArray<FSide> Sides;
	/**
	 * A room's inside corners, each the canonical (-480, -480) corner turned by this yaw; they take
	 * CornerModule. Empty in an upper storey, whose corners the room below's posts run up through.
	 */
	TArray<float> CornerYawDegrees;
	/** CornerPost under a closed ceiling, TallCornerPost under an upper storey; none otherwise. */
	FName CornerModule;
	bool bClosedCeiling = false;
	/** ACEP v3 gives the actual cap its own ceiling owner; older installs keep the fitted ceiling. */
	bool bRegionCeiling = false;
	/** The room height the ceiling sits under: 6 m rooms, 4 m upper storeys. */
	float CeilingHeightCm = 600.0f;
	bool bFloor = true;
	/** An upper storey over a dressed room: its plaster takes no bedding band. */
	bool bUpperStorey = false;
};

/** The academy plaster room finish, by actual surface: plaster walls over slate, not a corridor. */
bool IsPlasterRoom(const TArray<uint32>& Surfaces);
/** The upper storey over a double-height room (rough walls under its own ceiling). */
bool IsUpperStorey(const TArray<uint32>& Surfaces);
/** A cell that only draws the ceiling over the room below it. */
bool IsCeilingCap(const FAcEnvCell& Cell);
/**
 * Plan a cell from its portals and its neighbours (FindCell resolves a cell index in the same
 * landblock). Supported cell plans:
 * - An Academy hall ceiling cap: boards and beams at its origin, selected by the room beneath.
 * - A plaster room: foundation sides, the floor, and the closed ceiling with corner posts under a
 *   cap, or full-height posts under an upper storey. A room with a floor link stays native.
 * - An upper storey whose floor link opens onto a plaster room: oak plates on its solid walls and
 *   the ceiling at its top; no floor or posts, and any opening keeps it native.
 * False, leaving the cell native, for any other finish, an unclassified cell or an opening the
 * modules do not cover.
 */
bool Plan(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FRoomPlan& OutPlan);
/** Everything a dressed room may draw (the streamer's load set), its fixtures included. */
TArray<FSoftObjectPath> AssetPaths();
/** The academy course strips generated dungeon dressing lays (art-lab academy-junction-v1). */
TArray<FSoftObjectPath> StripPaths();
/** The hearth pieces, in the native fixture's frame; the last one is the flame. */
TArray<FSoftObjectPath> HearthAssetPaths();
/** The door pieces, each with the native door part (Part0N) it rides on. */
TArray<TPair<FSoftObjectPath, FName>> DoorPieces(uint32 SetupId = DoorSetupId);
/** Dress a planned room's shell; false (native kept) when the kit is incomplete. */
bool AttachRoom(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const FRoomPlan& Plan,
	const TMap<FName, int32>& Slots);
/**
 * Lift a flat native floor decoration (a mosaic or inlay laid on the native floor of a dressed room)
 * onto the kit's floor, which stands about a centimetre higher; otherwise it shows only through the
 * flagstone joints. FloorZ is the cell's floor height in world space. False for any other static.
 */
bool AttachFloorDecoration(UStaticMeshComponent& Static, double FloorZ, double LiftCm = 1.0);
}
