#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"

/**
 * The ground kept free of plants at a place behind character select and create (#9987): under the figure and from it
 * toward the camera, thinning out at the sides so that no edge shows. Only a character scene has one: the world's own
 * ground cover, and the data it comes from, stay as they are.
 * In the world the same shape without its soft sides is the footprint of an object a server placed since the ground
 * cover was baked, where it reaches into a landblock that keeps its cover (#10013).
 */
struct FAcCharacterSceneClearing
{
	/** The figure's feet from the landblock's south-west corner, in Unreal centimetres (its Y grows to the south). */
	FVector2D Figure = FVector2D::ZeroVector;
	/** The way the camera looks, and how far before the figure the clearing reaches. */
	FVector2D Ahead = FVector2D(1.0, 0.0);
	double Reach = 0.0;
	/** Set for a footprint: half its size along Ahead and across it, around Figure. */
	FVector2D HalfSize = FVector2D::ZeroVector;

	/** The share of plants rooted at Point, from the same corner, that stays: 0 in the middle, 1 outside. */
	float FindShare(const FVector2D& Point) const;
	/** Whether a footprint comes within a landblock's square. */
	bool TouchesLandblock() const;
	bool operator==(const FAcCharacterSceneClearing& Other) const = default;
};

namespace AcCharacterSceneClearing
{
	/** The clearings of the places now streamed (AcGroundWindow::SetScene) that reach into Landblock; none in the world. */
	TArray<FAcCharacterSceneClearing> FindIn(uint32 Landblock);
	/** Whether a plant at Point stays. Chance, 0 to 255 and its own for good, decides at the sides. */
	bool IsKept(const TArray<FAcCharacterSceneClearing>& Clearings, const FVector2D& Point, uint8 Chance);
}
