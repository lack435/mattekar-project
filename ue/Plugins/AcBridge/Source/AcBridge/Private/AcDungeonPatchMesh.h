#pragma once

#include "Containers/Array.h"
#include "Math/Vector2D.h"
#include "Math/Transform.h"

struct FAcEnvCellPatch;
struct FProcMeshSection;

namespace AcDungeonPatchMesh
{
/** Clip UE(u,-v,depth) donor triangles to a convex install-local patch. */
void Clip(const TArray<FProcMeshSection>& Source, const FAcEnvCellPatch& Patch,
	const FVector2D& Offset, FProcMeshSection& Out, bool bMotionPlane = false,
	const FTransform& Transform = FTransform::Identity);
}
