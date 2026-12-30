#pragma once

#include "AcChandelierChain.h"
#include "AcDrudgeCitadel.h"
#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UStaticMesh;
struct FAcEnvCell;
struct FAcEnvCellPortal;
struct FProcMeshSection;

/** The Drudge hall walls, floor and ceiling: one tileable panel of stone blockwork laid over the
 *  flat walls of the original hall finishes, one of flagstones over its level floor and one of oak
 *  boards under its level ceiling, generated per cell shape on a worker. The native wall stays drawn
 *  half a centimetre behind its panel, the native floor under its own and the native ceiling over
 *  its own, so this is shallow dressing and never replaces the shell. A doorway of the halls' common
 *  size in a hall wall, lower or upper, takes a surround of quoins under a lintel, where the wall
 *  panel is cut. */
namespace AcDrudgeHall
{
inline constexpr const TCHAR* AssetRoot = AcDrudgeCitadel::AssetRoot;
/** One square of a donor panel as a single section whose box is set, so a wall clips only the
 *  squares it reaches and not the whole panel for every piece of wall. */
using FDonorBin = TArray<FProcMeshSection>;
/** A donor's reduced LODs, each cut into its squares. */
using FDonorLods = TArray<TArray<FDonorBin>>;

/** Slots the hall dresses: the lower or upper hall wall finish beside its floor or ceiling, with
 *  every patch of the slot vertical, and the lower hall's floor finish or the upper hall's ceiling
 *  finish beside its wall or across a full open bay, in a cell turned by quarter turns.
 *  One unsupported patch leaves its whole slot native. */
uint32 StyledSlots(const FAcEnvCell& Cell);
/** Unclaimed shells drawing only the citadel finish set can take the kit's three panel donors. */
struct FCitadelPanels
{
	uint32 Slots = 0;
	uint32 Flagstones = 0;
	uint32 Timber = 0;
};
FCitadelPanels CitadelPanels(const FAcEnvCell& Cell);
/** Whether the cell is a stone-and-timber hall's floor cell (its lower hall floor finish). */
bool IsLowerHallFloor(const FAcEnvCell& Cell);
bool IsOpenRoomFloor(const FAcEnvCell& Cell, const FAcEnvCell& Above, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool IsArcadeWall(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool IsDiagonalTorchBay(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
const FAcEnvCell* ShortChandelierCap(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool AdjoinsRaisedHallBay(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool IsRaisedHallBridge(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
const FAcEnvCell* FloorNeighbour(const FAcEnvCell& Cell, const FVector& Step, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool IsTriangularRoof(const FAcEnvCell& Cell);
bool MatchesTriangularBay(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool IsOverMarbleRoom(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
const FAcEnvCell* HallNeighbour(const FAcEnvCell& Cell, const FVector& Step, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool IsOpenRoomCeiling(const FAcEnvCell& Cell, const FAcEnvCell& Below, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** The centre bay of a ring-hall bend, with diagonal bays opening onto straight halls at both ends. */
bool IsRingHallBend(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** Match open bays, landing caps and upper masonry to their adjoining storeys. */
bool MatchesSurroundings(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** The styled slots that wear the upper hall wall, whose panel continues the lower hall's courses. */
uint32 UpperSlots(const FAcEnvCell& Cell);
/** The six-metre upper wall samples a taller portion of the donor than a Hideout upper wall. */
bool UsesTallUpperPanel(const FAcEnvCell& Cell);
/** The styled slots that are floor. */
uint32 FloorSlots(const FAcEnvCell& Cell);
/** Which edge of the world-aligned paving beds this mouth's outer sill, or INDEX_NONE.
 * MouthSide counts quarter turns in AC from north through west, south and east. */
int32 ThresholdFacing(const FAcEnvCell& Mouth, int32 MouthSide, const FAcEnvCellPortal& Opening, const FAcEnvCell& Hall);
/** Whether the wall actually has a dressed jamb at this AC landblock-space sill centre. */
bool HasFloorDoorwayAt(const FAcEnvCell& Cell, const FVector& Foot);
/** The styled slots that are ceiling. */
uint32 CeilingSlots(const FAcEnvCell& Cell);
/**
 * How a cell stands on the world's ten-metre grid: its quarter turn and where its origin lies in the
 * floor panel's repeat, packed. The floor and ceiling panels are laid along the world's axes, so a
 * hall whose cells are turned copies of one another is paved and boarded straight across; cells of
 * one shape that stand alike share a generated mesh. Zero for a cell that is not turned by quarter
 * turns.
 */
int32 FloorPlacement(const FAcEnvCell& Cell);
/** The donor panels, in the Drudge kit's folder. */
FSoftObjectPath DonorPath();
FSoftObjectPath FloorDonorPath();
FSoftObjectPath CeilingDonorPath();
FSoftObjectPath DoorwayDonorPath();
/** How many doorways of the surround's size the cell's masked hall walls have. */
int32 DoorwayCount(const FAcEnvCell& Cell, uint32 Mask);
/** Bitmask of doorway indices (matching FindDoorways order) whose lintel is crossed by a retail wall hanging (#10303). */
uint32 BlockedDoorwayMask(const FAcEnvCell& Cell, uint32 Mask);
/**
 * The tunable part of the hall's torch rule (a recipe's lighting, docs/dungeon-lighting-rules.md); the hall's own
 * geometry (its storeys, finishes and grid) is not. Metres. The defaults are the rule the Hideout was reviewed with.
 */
struct FTorchRule
{
	/** The torch's height over the wall's foot, unless a nearby retail row sets it. */
	double Height = 2.5;
	/** Whole wall the torch needs to either side of its mount. */
	double Clearance = 1.5;
	/** How far off the native wall it stands (on the blocks' faces). */
	double StandOff = 0.045;
	/** 2: every other cell of the hall's floor by its place on the grid; 1: every cell. */
	int32 Spacing = 2;
	/** A cell at the hall's edge whose walls are all broken hands its torch to a neighbour (Spacing 2 only). */
	bool bHandOff = true;
	/** How far a row of retail torches on the same walking level sets the height, and how near one already lights the spot. */
	double RowSearch = 15.0;
	double RowCovers = 3.5;
	/** A torch beside each floor doorway in a lower hall wall, this far from its middle; 0 places none. */
	double DoorwayFlank = 0.0;
};
/** The tunable part of the hall's hanging-fixture rule. Metres. */
struct FHangingRule
{
	EAcChandelierChain Chain = EAcChandelierChain::Long;
	/** Room the fixture needs to either side of its axis, and standing room under it. */
	double ClearRadius = 2.0;
	double Standing = 2.75;
	/** How far it may move from the meeting to find that room. */
	double Travel = 3.0;
	/** Where four cells of one hall meet; and over each whole open ceiling bay down a diagonal hall. */
	bool bMeetings = true;
	bool bOpenBays = true;
	/** Minimum horizontal spacing (metres) between rule chandeliers and retail chandeliers in one connected hall; 0 disables. */
	double MinSpacing = 8.0;
};
/** The tunable part of the tall-bay rule: a hall floor open several storeys up takes a fixture hung from the ceiling far
 *  above. Metres. */
struct FTallBayRule
{
	/** The least height from the floor to the ceiling over it. */
	double MinHeight = 10.0;
	EAcChandelierChain Chain = EAcChandelierChain::ExtraLong;
	/** 2: every other cell by its place on the grid; 1: every cell. */
	int32 Spacing = 1;
};
/**
 * Where a hall's chandelier hangs from this cell, in the cell's frame (UE centimetres), if one does. A
 * hall is lit by rule, not by a table room: its cells come in a couple of hundred shapes and no two
 * halls are laid out alike. Halls stand on the world's ten-metre grid, and a chandelier hangs on its
 * long chain wherever four cells of one hall meet. The cell that owns such a meeting is the one it
 * lies to the world's south-west of: a cell under the hall's ceiling, four metres over its own floor,
 * with no wall on its west or south side, whose west and south neighbours are such cells too and
 * share a third to the south-west. (An open side alone is not a neighbour: a hall can open on a great
 * archway.) A raised platform or ramp can shift the ring over the lower floor. If the fixture and a
 * player do not clear the nearby floor and walls anywhere around the meeting, it stays unlit.
 * Where a diagonal hall runs between opposite half-cell walls, each whole open ceiling bay
 * owns a centred long chain over its matching floor. FindCell looks up cells in this landblock.
 */
bool ChandelierMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FHangingRule& Rule,
	FVector& OutLocation, const FAcEnvCell* CentredCap = nullptr);
/**
 * Where a tall bay's chandelier hangs from this cell, in the cell's frame (UE centimetres), if one does: a whole ten-metre
 * hall floor, square to the grid and under no ceiling of its own, whose bay rises through open storeys to a hall ceiling
 * at least Rule.MinHeight over it. It hangs over the cell's middle on Rule.Chain, where Hanging's clearances allow.
 */
bool TallBayMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FHangingRule& Hanging,
	const FTallBayRule& Rule, FVector& OutLocation, EAcChandelierChain& OutChain);
/**
 * Where a hall's wall torch is mounted in this cell, in the cell's frame (UE centimetres, the torch
 * looking along its +Y), if one is. By rule, as the chandeliers are: every other cell of the hall's
 * floor (by the parity of its place on the world's ten-metre grid) lights one torch where the wall
 * stands whole at its mount. A nearby row of retail torches on the same walking level sets its
 * height, with a 2.5 metre default. A retail torch close to the candidate already lights that spot.
 * A corner cell has two walls to choose from; which it tries first turns with its place on the grid,
 * so the torches of a hall do not all take the same side. A cell at the hall's edge whose walls are all
 * broken by openings hands its torch on: to the first of its west, east, south and north neighbours in
 * the hall that has a whole wall. That gives a twenty-metre hall two torches and a thirty-by-twenty
 * three. A skipped cell with no neighbour on its level that could light a wall (a landing over open bays) lights its own,
 * and OutMore, when given, takes a torch for each of its other whole walls. FindCell gives a cell of the same landblock by
 * its index, or null.
 */
/** A torch beside each of the cell's floor doorways in its lower hall walls (Rule.DoorwayFlank), on the side farther from
 *  the hall's other torches, in the cell's frame as
 *  TorchMount's are: at the row's height, on wall that stands there, none where a retail torch already lights the spot. */
void DoorwayTorchMounts(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FTorchRule& Rule,
	TArray<FTransform>& OutMounts, bool bBridgeDeck = false);
bool TorchMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FTorchRule& Rule,
	FTransform& OutMount, TArray<FTransform>* OutMore = nullptr);
/** Game thread: read a donor's reduced LODs and cut each into squares. */
bool ReadDonor(const UStaticMesh& Mesh, FDonorLods& OutLods);
/** Any thread. Tile the wall donor along each styled wall patch, the floor donor over each styled
 *  floor patch and the ceiling donor under each styled ceiling patch, clipped to the patch outline.
 *  A styled floor needs FloorDonor and a styled ceiling CeilingDonor. DoorwayDonor, when it has the
 *  level, is stood whole at each doorway DoorwayCount counts; without it they keep the cut panel.
 *  The donor's sill is kept only under the upper hall's doorways, which are raised in the wall. */
bool Build(const FAcEnvCell& Cell, uint32 Mask, uint32 Upper, const FDonorLods& Donor, const FDonorLods& FloorDonor,
	const FDonorLods& CeilingDonor, const FDonorLods& DoorwayDonor, int32 Lod, FProcMeshSection& OutSection);
}
