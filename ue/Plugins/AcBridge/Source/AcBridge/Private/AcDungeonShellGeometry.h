#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "Math/Plane.h"
#include "Templates/Function.h"

class UStaticMesh;
struct FAcEnvCellPatch;

namespace AcDungeonShellGeometry
{
// Verify the decoded native shell's envelope and drawable face coverage.
// Opening planes have zero expected area; internal or missing faces reject it.
bool Matches(const UStaticMesh& Mesh, const TArray<FVector>& Points,
	TFunctionRef<double(const FPlane&, double)> DrawableArea);
bool Matches(const TArray<FAcEnvCellPatch>& Patches, const TArray<FVector>& Points,
	TFunctionRef<double(const FPlane&, double)> DrawableArea);
}
