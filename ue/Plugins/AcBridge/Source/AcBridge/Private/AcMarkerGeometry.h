#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"

struct FAcMarkerGeometry
{
	TArray<FVector> Positions;
	TArray<int32> Triangles;
};

// Local-space CPU geometry used for the Decal marker shapes.
const FAcMarkerGeometry& GetAcMarkerGeometry(uint32 Shape);
