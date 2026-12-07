#pragma once

#include "AcWorldStreamerTypes.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Box2D.h"
#include "Math/Vector2D.h"

/** A floor face of a dungeon map in landblock-local AC metres (x east, y north), convex. */
struct FAcDungeonMapFloor
{
	TArray<FVector2f> Points;
	float MinZ = 0.0f;
	float MaxZ = 0.0f;
	uint16 Cell = 0;
	/** A ramp or other sloped floor: joins the nearest level rather than making one. */
	bool bSloped = false;
	/**
	 * A sloped floor one walks up to another floor: its high edge meets level floor (MarkRamps). Drawn hatched, as a
	 * stair run. A slope whose high edge meets nothing (a cave tunnel's sloping side) is drawn as plain floor.
	 */
	bool bRamp = false;
	/** For a sloped floor: the middle of its highest points, landblock metres. */
	FVector2f Top{FVector2f::ZeroVector};
	/** Index into FAcDungeonMapArea::LevelHeights. */
	int32 Level = 0;
};

/** A wall face seen from above: its footprint segment, with the face's height range. */
struct FAcDungeonMapWall
{
	FVector2f A{FVector2f::ZeroVector};
	FVector2f B{FVector2f::ZeroVector};
	float MinZ = 0.0f;
	float MaxZ = 0.0f;
	uint16 Cell = 0;
	/** Index into FAcDungeonMapArea::LevelHeights. */
	int32 Level = 0;
};

/** An upright opening between two of an area's cells, seen from above: its footprint A-B in landblock metres. */
struct FAcDungeonMapOpening
{
	FVector2f A{FVector2f::ZeroVector};
	FVector2f B{FVector2f::ZeroVector};
	float MinZ = 0.0f;
	float MaxZ = 0.0f;
};

/**
 * A pit or shaft (ADR 0058 section 6's cues): an opening in a floor between two of an area's cells, its footprint in
 * landblock metres at height Z (the upper floor's; the lower cell's ceiling).
 */
struct FAcDungeonMapShaft
{
	TArray<FVector2f> Points;
	float Z = 0.0f;
	uint16 Cell = 0;
	uint16 OtherCell = 0;
	/** The cell above the opening (the higher of the two). */
	uint16 UpperCell = 0;
	/**
	 * A drop: the cell above has no floor at the opening's height while a cell beside it does, so the opening is a hole
	 * a character standing on that floor could fall through (a pit, a shaft's mouth, a balcony's edge over a hall). An
	 * opening between two parts of one tall room, with no floor beside it, is not one.
	 */
	bool bDrop = false;
	/** Index into FAcDungeonMapArea::LevelHeights: the level the hole is in. */
	int32 Level = 0;
};

/** A line to draw, in whatever space its caller works in. */
struct FAcDungeonMapSegment
{
	FVector2f A{FVector2f::ZeroVector};
	FVector2f B{FVector2f::ZeroVector};
};

/**
 * One enclosed area's map (ADR 0058 section 1): the non-SeenOutside cells of a landblock joined
 * through such cells, and their floor and wall faces in landblock metres. Immutable once built,
 * so readers on the game thread share it while the next one builds on a worker.
 */
struct FAcDungeonMapArea
{
	uint32 Landblock = 0;
	uint16 StartCell = 0;
	/** Some cell of the landblock can see the overworld (a building room): the fallback title is "Underground". */
	bool bLandblockHasBuildings = false;
	TSet<uint16> Cells;
	/** Each cell's neighbours in this area, through cell-to-cell portals. */
	TMap<uint16, TArray<uint16>> Neighbours;
	TArray<FAcDungeonMapFloor> Floors;
	TArray<FAcDungeonMapWall> Walls;
	/** The upright cell-to-cell openings (each once), which a seen door's bar spans (ADR 0058 section 6). */
	TArray<FAcDungeonMapOpening> Openings;
	/** The pits and shafts: openings through a floor (each once). */
	TArray<FAcDungeonMapShaft> Shafts;
	/**
	 * The area's levels, highest first ("Level 1" is index 0): one per 6 m band that holds a large level
	 * floor, at that band's largest floor height. Every floor and wall belongs to the nearest one; stair
	 * steps, daises, mezzanines and ramps join a level, never make one.
	 */
	TArray<float> LevelHeights;
	/** Each level's 6 m band from the main floor, and the main floor's height (the band grid's anchor). */
	TArray<int32> LevelBands;
	float LevelAnchor = 0.0f;
	FBox2f Bounds{ForceInit};

	bool Contains(uint32 InLandblock, uint16 Cell) const
	{
		return InLandblock == Landblock && Cells.Contains(Cell);
	}
};

/** Pure, thread-safe dungeon map building and radar projection (ADR 0058). */
namespace AcDungeonMap
{
	inline constexpr uint16 OutsideCell = 0xFFFF;
	/** A face is a floor at or above this normal Z, a wall within this of level (AcDungeonFeatures). */
	inline constexpr float FloorNormalZ = 0.5f;
	inline constexpr float WallNormalZ = 0.3f;
	/** Level floors at one height make a level once they cover this much floor (a corridor cell is ~30 m2). */
	inline constexpr float LevelMinimumArea = 20.0f;
	/**
	 * Dungeon cells stand on a 6 m vertical grid: a level is the 6 m band around the main floor's height (the
	 * height with the most level floor), so a mezzanine half a step up joins a level instead of making one.
	 */
	inline constexpr float LevelSpacingMetres = 6.0f;
	/** A floor is level, not a ramp, at or above this normal Z. */
	inline constexpr float LevelNormalZ = 0.995f;
	/** How far above and below the player's feet a floor still belongs to the player's level. */
	inline constexpr float FloorSliceMetres = 1.5f;

	/**
	 * The enclosed area holding Start: cells of Landblock that are not SeenOutside, joined by
	 * cell-to-cell portals that pass only through such cells. Empty when Start is missing or
	 * SeenOutside. Cells is keyed by full cell id ((Landblock << 16) | index).
	 */
	TSet<uint16> FindEnclosedArea(uint32 Landblock, const TMap<uint32, FAcEnvCell>& Cells, uint16 Start);

	/** The map of the enclosed area holding Start; an area with no cells when there is none. */
	FAcDungeonMapArea Build(uint32 Landblock, const TMap<uint32, FAcEnvCell>& Cells, uint16 Start);

	/**
	 * ADR 0058 section 4: the cells one portal from a visited cell that are not visited themselves,
	 * drawn as faint outlines so doorways and side rooms show without giving the layout away.
	 */
	TSet<uint16> FindGlimpsed(const FAcDungeonMapArea& Area, const TSet<uint16>& Visited);

	/** Fills Area.Openings (upright) and Area.Shafts (through a floor) from the cells' portals (Build calls it). */
	void FindOpenings(FAcDungeonMapArea& Area, const TMap<uint32, FAcEnvCell>& Cells);
	/** A compass angle (degrees clockwise from north) as a landblock direction (x east, y north). */
	FVector2f CompassDirection(float AngleDegrees);
	/** The compass angle of a frame's local x axis: the width of a door standing in that frame. */
	float WidthAngleDegrees(const FQuat& Rotation);
	/**
	 * The span a door's bar is drawn across, landblock metres: the opening it stands in (one within 0.6 m of the door,
	 * along its width), else DefaultDoorMetres centred on the door along its width.
	 */
	FAcDungeonMapSegment FindDoorSpan(const FAcDungeonMapArea& Area, const FVector& Position, float AngleDegrees);
	/**
	 * Whether a seen door is drawn: its cell, or a cell next to it, is known (visited or glimpsed). A door often stands
	 * in the cell past a doorway's mouth, at the edge of what the character can see.
	 */
	bool IsDoorInKnownRoom(const FAcDungeonMapArea& Area, uint16 Cell, const TSet<uint16>* Visited, const TSet<uint16>* Glimpsed,
		bool bRevealAll);
	inline constexpr float DefaultDoorMetres = 2.0f;

	/** Marks which sloped floors are ramps: those whose high edge meets level floor (Build calls it). */
	void MarkRamps(FAcDungeonMapArea& Area);
	/** How far from a slope's high edge, and from its height, level floor still meets it. */
	inline constexpr float RampMeetMetres = 0.75f;

	/** Marks which of Area.Shafts are drops, and their levels (Build calls it, after AssignLevels). */
	void MarkDrops(FAcDungeonMapArea& Area);
	/** How far from an opening's height a floor still counts as at it. */
	inline constexpr float DropFloorMetres = 0.75f;
	/** HatchConvex with the strokes across Along rather than across the polygon's longest side (cross-hatching). */
	void HatchConvexAcross(TArrayView<const FVector2f> Convex, float Spacing, const FVector2f& Along,
		TArray<FAcDungeonMapSegment>& OutSegments);

	/** Groups the area's floors and walls into levels (Build calls it). */
	void AssignLevels(FAcDungeonMapArea& Area);
	/** The 6 m band Z falls in from Anchor: half a step or less joins the band toward the anchor. */
	int32 FindBand(float Z, float Anchor);
	/** The level of Z's band, else the level whose height is nearest Z; 0 when the area has none. */
	int32 FindLevel(const FAcDungeonMapArea& Area, float Z);
	/** The index in Area.Floors of the floor of Level under Point (a level floor before a slope), else INDEX_NONE. */
	int32 FindFloorAt(const FAcDungeonMapArea& Area, const FVector2f& Point, int32 Level);

	/** Whether a face belongs to the level of a player standing at FootZ (the radar's slice). */
	bool IsFloorInSlice(const FAcDungeonMapFloor& Floor, float FootZ);
	bool IsWallInSlice(const FAcDungeonMapWall& Wall, float FootZ);

	/**
	 * A landblock point as a heading-up radar offset in metres: +X right of the player, +Y down
	 * the screen (behind the player). HeadingDegrees is the radar's compass heading, clockwise from
	 * north, the same angle its cardinal letters turn by.
	 */
	FVector2f ToRadar(const FVector2f& Point, const FVector2f& Player, float HeadingDegrees);

	/** A convex polygon clipped to the circle (as a regular polygon of Segments sides). */
	TArray<FVector2f> ClipConvexToCircle(TArrayView<const FVector2f> Convex, const FVector2f& Center,
		float Radius, int32 Segments = 48);

	/** Clips the segment to the circle; false when no part of it lies inside. */
	bool ClipSegmentToCircle(FVector2f& InOutA, FVector2f& InOutB, const FVector2f& Center, float Radius);

	/** The most strokes one ramp's hatching draws (a far-zoomed ramp would otherwise draw hundreds). */
	inline constexpr int32 MaximumHatchStrokes = 64;
	/**
	 * A ramp's ink hatching: strokes across the run (perpendicular to the polygon's longest side), Spacing
	 * apart and centred along it, clipped to the convex polygon.
	 */
	void HatchConvex(TArrayView<const FVector2f> Convex, float Spacing, TArray<FAcDungeonMapSegment>& OutSegments);
	/** The most dashes one line draws (a far-zoomed wall would otherwise draw thousands). */
	inline constexpr int32 MaximumDashes = 256;
	/** A dashed line from A to B: dashes Dash long with Gap between, starting with a dash at A; at most MaximumDashes. */
	void DashSegment(const FVector2f& A, const FVector2f& B, float Dash, float Gap, TArray<FAcDungeonMapSegment>& OutSegments);
}
