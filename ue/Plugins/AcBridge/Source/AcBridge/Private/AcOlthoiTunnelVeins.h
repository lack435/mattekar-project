#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"

struct FAcEnvCell;

namespace AcOlthoiTunnel
{
struct FWall;
struct FVeinField
{
	TArray<double> Bounds;
	TArray<float> Gestures;
};
bool MakeVeinField(const FAcEnvCell& Cell, const FWall& Wall, const FVector2D& Range, double MeshLength, const FVector& AbsoluteOffset,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FVeinField& OutField);
}
