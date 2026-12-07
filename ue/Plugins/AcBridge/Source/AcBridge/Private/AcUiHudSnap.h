#pragma once

#include "AcUiHudZoneOptions.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Box2D.h"
#include "Math/Vector2D.h"
#include "UObject/NameTypes.h"

/** What one axis of a snapped Edit HUD drag lined up with (AcUiHudSnap::Snap). */
enum class EAcUiHudSnapTarget : uint8
{
	/**
	 * Not snapped: the bypass modifier was held, the frame is not a HUD element in Edit HUD, or (#2316) no edge
	 * was within the threshold with the grid off.
	 */
	None,
	/** The grid (8 units unless the player chose another size): no edge was within the threshold. */
	Grid,
	/** A viewport margin (the zones' margin, 24 units in from each edge). */
	Margin,
	/** Another shown HUD element's edge or centre. */
	Neighbour,
	/** The element's own home zone, on both axes at once. */
	Home,
};

/** A snapped frame's top-left (canvas layout units) and what each axis lined up with. */
struct FAcUiHudSnapResult
{
	FVector2D TopLeft = FVector2D::ZeroVector;
	EAcUiHudSnapTarget X = EAcUiHudSnapTarget::None;
	EAcUiHudSnapTarget Y = EAcUiHudSnapTarget::None;

	bool IsHome() const { return X == EAcUiHudSnapTarget::Home && Y == EAcUiHudSnapTarget::Home; }
};

/** One shown HUD element's frame in canvas layout units, by its panel id. */
struct FAcUiHudSnapFrame
{
	FName Id;
	FBox2D Rect = FBox2D(ForceInit);
};

/**
 * ADR 0046 section 5 (P5-2, #2304; the user's Q4(a) and Q5(a)): Edit HUD's snapping and overlap rules. Pure and
 * stateless, in layout units: the panel's drag (UAcHudPanel::ResolveLayoutDragTopLeft), the ac_ui drag plan and
 * UAcEditHudDomain's overlap pass all ask it.
 *
 * Snap: within the threshold of the element's home zone on both axes, the frame goes home (the place its zone
 * gives it, AcUiHudZones::FindReservedRect aligned by the zone's slot). Otherwise each axis takes the nearest edge
 * within the threshold, a viewport margin before a neighbour on a tie: the frame's near edge to the near margin
 * and its far edge to the far one; its either edge to a neighbour's either edge (aligned or abutting) and its centre
 * to the neighbour's centre. With no edge in reach, its top-left takes the 8-unit grid, so an edge always beats
 * the grid. The result stays inside the canvas. The bypass modifier (Alt) skips all of it.
 *
 * #2316: the grid's size is the player's machine setting (UAcEditHudDomain::GetGridSize: Off, 4, 8, 16 or 32, 8 by
 * default). Off, an axis with no edge in reach stays where the pointer put it; the margins, neighbours and home
 * still pull. The threshold stays 8 at every size: a coarse grid does not make edges reach further.
 *
 * Overlap: two frames overlap when they share more than a unit on both axes; an element and the zone it sits in
 * by design (the link status dot in the radar's corner, AcUiHudZones::GetHostId) never count. A soft warning
 * only: nothing is blocked or moved, and a saved overlap (#2245) is flagged, never rewritten (Q12(a)).
 */
namespace AcUiHudSnap
{
	/** The grid a frame's top-left snaps to by default, in layout units (#2316: the player may choose another). */
	inline constexpr double GDefaultGrid = 8.0;
	/** The grid sizes the player may choose, in layout units; 0 is Off. */
	inline constexpr int32 GGridSizes[] = {0, 4, 8, 16, 32};
	/** How near an edge, a centre or the home place pulls the frame, in layout units. */
	inline constexpr double GThreshold = 8.0;
	/** How much two frames must share on both axes to overlap (abutting frames do not). */
	inline constexpr double GOverlapTolerance = 1.0;

	/**
	 * Where a frame of Size that the pointer would put at DesiredTopLeft goes, for the element Id on a canvas of
	 * CanvasSize. Neighbours are the other shown HUD elements (Id's own entry, if any, is ignored). With bBypass
	 * the frame is only kept inside the canvas. Grid is the grid's size in layout units; 0 (or less) is Off.
	 */
	FAcUiHudSnapResult Snap(FName Id, const FVector2D& DesiredTopLeft, const FVector2D& Size, const FVector2D& CanvasSize,
		TConstArrayView<FAcUiHudSnapFrame> Neighbours, bool bBypass, double Grid = GDefaultGrid,
		const FAcUiHudZoneOptions& ZoneOptions = FAcUiHudZoneOptions());

	/** Size is one of GGridSizes. */
	bool IsGridSize(int32 Size);

	/**
	 * The top-left Id's home zone gives a frame of Size on a canvas of CanvasSize, for the HUD's ZoneOptions (#2402);
	 * false for an id with no zone.
	 */
	bool FindHomeTopLeft(FName Id, const FVector2D& Size, const FVector2D& CanvasSize, FVector2D& OutTopLeft,
		const FAcUiHudZoneOptions& ZoneOptions = FAcUiHudZoneOptions());

	/** The two frames overlap (see above). */
	bool AreOverlapping(const FAcUiHudSnapFrame& First, const FAcUiHudSnapFrame& Second);

	/** The ids of every frame that overlaps another, in Frames' order. */
	TArray<FName> FindOverlapping(TConstArrayView<FAcUiHudSnapFrame> Frames);

	/** The target's name for tooling (ac_ui drag's snap field): none, grid, margin, neighbour or home. */
	const TCHAR* GetTargetName(EAcUiHudSnapTarget Target);
}
