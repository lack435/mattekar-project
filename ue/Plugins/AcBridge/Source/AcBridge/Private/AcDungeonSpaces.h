#pragma once

#include "AcWorldStreamerTypes.h"
#include "Containers/StaticArray.h"
#include "Templates/Function.h"

/**
 * What surrounds a dungeon room cell, read from its portals (#3398). Most dungeon rooms share one
 * 10 x 10 x 6 m envelope whose shapes differ only in their openings, so each cell-local side
 * (+X, -X, +Y, -Y at 5 m) is a solid wall, an opening of some size, or open to its neighbour across
 * the whole side, and the ceiling links up to a cap or an upper storey. Classification only reads
 * geometry; deciding what a neighbour IS (its finish) belongs to the kit that dresses the room.
 */
namespace AcDungeonSpaces
{
enum class ESide : uint8 { PlusX, MinusX, PlusY, MinusY, Count };

enum class EEdge : uint8
{
	Solid,    // no portal on this side
	Opening,  // a doorway or archway narrower or lower than the side
	Open,     // the whole side links to the neighbouring cell
};

struct FSideEdge
{
	EEdge Kind = EEdge::Solid;
	float WidthMeters = 0.0f;
	float HeightMeters = 0.0f;
	/** The opening's sill above the cell floor. */
	float BottomMeters = 0.0f;
	/** The opening's centre along the wall (cell-local Y for an X side, X for a Y side). */
	float CenterMeters = 0.0f;
	uint16 OtherCell = 0;
};

struct FCellEdges
{
	TStaticArray<FSideEdge, static_cast<int32>(ESide::Count)> Sides;
	/** The cell above the ceiling portal, or 0 when the ceiling has none. */
	uint16 CeilingCell = 0;
	bool bFloorLink = false;
	/** The cell below the floor portal (an upper storey's room), when bFloorLink. */
	uint16 FloorCell = 0;
	/** A portal off the envelope (a non-room shape, or no bounds): the sides are not trustworthy. */
	bool bUnclassified = false;

	const FSideEdge& Side(ESide Which) const { return Sides[static_cast<int32>(Which)]; }
};

/** The cell's edges in its own frame; a cell without portal data is all solid and unclassified. */
FCellEdges Classify(const FAcEnvCell& Cell);

/** The landblock-frame direction a cell-local side faces (cells turn in quarter turns about Z). */
ESide ToLandblock(const FAcEnvCell& Cell, ESide Local);
/** The cell-local side that faces a landblock-frame direction. */
ESide ToLocal(const FAcEnvCell& Cell, ESide Landblock);

/** How a wall's end meets what lies beyond it. */
enum class EWallEnd : uint8
{
	Corner,    // the perpendicular wall of the same cell: an inside corner
	Continue,  // the wall carries straight on into the next cell of the space
	Outside,   // the space turns round the wall's end: an outside corner
};

/**
 * The end of Cell's Wall toward its Toward side. FindCell resolves a neighbour by cell index;
 * InSpace says whether a neighbour belongs to the same space (for example, the same finish).
 */
EWallEnd WallEnd(const FAcEnvCell& Cell, const FCellEdges& Edges, ESide Wall, ESide Toward,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TFunctionRef<bool(const FAcEnvCell&)> InSpace);
}
