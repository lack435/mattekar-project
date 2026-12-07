#pragma once

#include "Math/Vector.h"
#include "Math/Vector2D.h"

/**
 * The plan footprint of an object resting outdoors (placement Resting: dropped items, resting
 * props), published by UAcObjectMirror each frame so ground cover can bend around it (#2827).
 * An oriented box about the vertical axis, in absolute UE centimetres (world plus the rebase
 * origin), so a world-origin rebase does not move it.
 */
struct FAcRestingFootprintV1
{
	uint32 ObjectId = 0;
	FVector CenterAbsoluteCm{FVector::ZeroVector};
	float YawRadians = 0.0f;
	FVector2f HalfExtentCm{FVector2f::ZeroVector};
};
