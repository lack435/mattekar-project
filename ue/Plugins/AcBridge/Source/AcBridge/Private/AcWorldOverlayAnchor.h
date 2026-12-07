#pragma once

#include "Math/Vector.h"

class AActor;

/**
 * Where a world overlay (floating combat text, #2341; nameplates, #2340) anchors on a mirrored
 * actor. One helper so every overlay that rides above a creature agrees on where its head is.
 */
namespace AcWorldOverlayAnchor
{
	/**
	 * The top centre of the actor's primary mesh, as an offset from the actor's location (UE
	 * centimetres, world axes). The primary mesh is the skeletal leader (its asset's reference
	 * bounds from before runtime culling-bound growth) or the static mesh; never every component, so a
	 * raised weapon, a follower armour piece or a spell effect cannot lift it. An actor with no
	 * measurable mesh gets a human head height. The offset follows the component transform without
	 * depending on which animation clips the shared mesh has already admitted.
	 */
	FVector HeadOffset(const AActor& Actor);

	/** HeadOffset's answer when the actor has no measurable mesh: about a human's head height. */
	constexpr double FallbackHeadHeightCm = 180.0;

	/**
	 * #2409: the actor's legs, a quarter of the way up its primary mesh from its bottom (the same bounds as
	 * HeadOffset), as an offset from its location; a quarter of FallbackHeadHeightCm with no measurable mesh.
	 * Numbers on the player start here and fall (the user's review 25: "from their legs/feet area").
	 */
	FVector LegsOffset(const AActor& Actor);

	/** How far up the mesh LegsOffset sits, as a share of its height. */
	constexpr double LegsShareOfHeight = 0.25;
}
