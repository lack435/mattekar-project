#pragma once

#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

/**
 * Original View's world-to-screen mapping for its 3D view box (the SmartBox, #7145). The scene renders into the box with
 * the viewport's vertical field of view and a horizontal one derived from the box's aspect (AcOriginalView::FScene), so
 * anything drawn over the world projects the same way: centred on the box, scaled by its height (#7206).
 */
namespace AcOriginalViewProjection
{
	/**
	 * Pixels per unit of camera-space right and up at depth 1, from the viewport projection's [0][0] and [1][1] terms. A
	 * box filling the viewport keeps the viewport's own horizontal term.
	 */
	FVector2D GetPixelScale(double ProjectionXX, double ProjectionYY, const FIntPoint& Viewport, const FIntRect& ViewBox);

	/**
	 * Where a camera-space point lands, in the box's own pixels (its top-left is 0, 0), with the scene's half-pixel shift;
	 * unset when it is not in front.
	 */
	TOptional<FVector2D> ProjectToBox(double Right, double Up, double Forward, const FVector2D& PixelScale,
		const FIntRect& ViewBox);

	/** The box's centre as a fraction of the viewport: where a locked cursor aims. */
	FVector2D GetBoxCenterFraction(const FIntPoint& Viewport, const FIntRect& ViewBox);
}
