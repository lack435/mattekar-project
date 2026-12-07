#pragma once

#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/SecureHash.h"

struct FAcEnvCell;

/**
 * A dungeon shape's architectural features, derived at run time from the install-extracted planar
 * patches and portal boxes the snapshot already carries (ADR 0055, #4449 phase 2, #3398 step 1): floor
 * regions, wall-base runs and wall tops with their corners and jambs, openings, and the ceiling type.
 * Generic operators (an edge sweep, a region fill) read these instead of a family fitting its own.
 *
 * Everything is in the cell's own frame, AC metres, right-handed Z-up, so every cell of a shape shares
 * one extraction. Runs go counter-clockwise round the space: the room is on the left of A -> B (the
 * retired install sweep's convention). docs/dungeon-generation.md "Features".
 */
namespace AcDungeonFeatures
{
	/** One coplanar, connected floor area of one surface slot: the convex patches it is drawn with. */
	struct FFloorRegion
	{
		uint16 Slot = 0;
		/** Upward unit normal and plane distance (Normal . P = Distance). */
		FVector Normal{FVector::UpVector};
		double Distance = 0.0;
		double Area = 0.0;
		FBox Bounds{ForceInit};
		/** Each piece's corners, counter-clockwise seen from above. */
		TArray<TArray<FVector>> Pieces;

		bool IsLevel() const { return Normal.Z > .999; }
	};

	enum class EEnd : uint8
	{
		Free,          // nothing meets this end
		InsideCorner,  // another run turns toward the room (a room's corner, or a wall meeting another's face at a T)
		OutsideCorner, // another run turns away from the room (a pier, the reflex corner of an L)
		Jamb,          // the run stops at an opening's side
	};

	struct FRunEnd
	{
		EEnd Kind = EEnd::Free;
		/** The run a corner meets (same list), or the opening a jamb meets; INDEX_NONE when free. */
		int32 Other = INDEX_NONE;
	};

	/** A wall's horizontal bottom (on a floor) or top edge, merged across the patches of one slot and plane. */
	struct FWallRun
	{
		uint16 Slot = 0;
		FVector A{ForceInit};
		FVector B{ForceInit};
		/** The wall's horizontal inward direction (unit), to the left of A -> B. */
		FVector2D Inward{FVector2D::ZeroVector};
		/** How far the wall moves toward the room per metre of height (a vault springing from the floor). */
		double Lean = 0.0;
		FRunEnd StartEnd;
		FRunEnd EndEnd;
		/** Wall tops only: a ceiling face meets the top edge (a cornice line), not a free top. */
		bool bUnderCeiling = false;

		double Length() const { return FVector::Dist(A, B); }
	};

	struct FCorner
	{
		FVector Position{ForceInit};
		bool bInside = true;
		/** A base run with an end at the corner. */
		int32 Ending = INDEX_NONE;
		/** The base run it meets there: ending there too, or passing through (a T, bTee). */
		int32 Meeting = INDEX_NONE;
		bool bTee = false;
	};

	enum class EOpening : uint8 { Side, Up, Down };

	/** One portal polygon of the shape, from its cell-local box. */
	struct FOpening
	{
		uint16 PolygonId = 0;
		EOpening Kind = EOpening::Side;
		FVector Min{ForceInit};
		FVector Max{ForceInit};
		/**
		 * Side openings: the jambs' feet at the sill, ordered like runs (the room on the left of
		 * JambA -> JambB), and the wall's inward direction. A portal with a plane (ACEP v6) has one
		 * footprint, on that plane. Without one, a diagonal box has two candidate footprints: a wall in
		 * the opening's plane settles it, else side walls ending at its corners (a corridor's open end);
		 * bResolved is false when neither did.
		 */
		FVector JambA{ForceInit};
		FVector JambB{ForceInit};
		FVector2D Inward{FVector2D::ZeroVector};
		bool bResolved = false;

		double Sill() const { return Min.Z; }
		double Head() const { return Max.Z; }
		double Width() const { return FVector::Dist2D(JambA, JambB); }
	};

	enum class ECeiling : uint8
	{
		None,     // no ceiling face above the main floor and no opening up
		Open,     // no ceiling face, but an opening up (an upper storey or a shaft)
		Flat,     // level ceiling faces at one height
		Stepped,  // level ceiling faces at more than one height
		Vaulted,  // any sloped ceiling face
	};

	struct FShapeFeatures
	{
		uint32 ShapeKey = 0;
		/**
		 * False when the cell carried no patches (an older install, or no supported faces). The openings
		 * and the open or absent ceiling still come from the portal boxes, side openings unresolved.
		 */
		bool bHasGeometry = false;
		FBox Bounds{ForceInit};
		/** The surface slots the patches draw. A slot with any curved or non-convex face is dropped at install. */
		TArray<uint16> Slots;
		TArray<FFloorRegion> Floors;
		/** The lowest level floor's height: the main floor that bases, corners and the ceiling are read against. */
		double MainFloor = 0.0;
		TArray<FWallRun> Bases;
		TArray<FWallRun> Tops;
		TArray<FCorner> Corners;
		TArray<FOpening> Openings;
		ECeiling Ceiling = ECeiling::None;
		/** The lowest and highest ceiling face points (cell-local z); zero without a ceiling face. */
		double CeilingLow = 0.0;
		double CeilingHigh = 0.0;
	};

	/** The features of Cell's shape. Pure and thread-safe; costs a few hundred microseconds for a room. */
	FShapeFeatures Extract(const FAcEnvCell& Cell);

	/** The native inputs Extract reads: the shape and the polygons its cell opens. Cells with equal keys share features. */
	FSHAHash Key(const FAcEnvCell& Cell);

	/**
	 * Join collinear runs facing the same way, with the same lean, slot and height, that touch or overlap (the
	 * install sweep's merge), then orient them counter-clockwise. Merging the runs of every cell of a tile
	 * placement (they share its frame) joins walls split between cells and drops the ones two cells both draw.
	 */
	TArray<FWallRun> MergeRuns(TArray<FWallRun> Runs);

	/** Classify each run's ends against the others (corner, T), else against side Openings (jamb), else free. */
	void ClassifyEnds(TArray<FWallRun>& Runs, const TArray<FOpening>* Openings);
}
