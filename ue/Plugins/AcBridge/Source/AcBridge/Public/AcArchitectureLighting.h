#pragma once

#include "Containers/UnrealString.h"

class UStaticMesh;

/** Admission rules shared by architecture presentation and editor asset validation. */
namespace AcArchitectureLighting
{
	/** Empty when the mesh supplies signed distance fields and architectural Lumen cards.
	 *  Editor admission also checks the authored LOD winding and waits for cold derived data. */
	ACBRIDGE_API FString Check(UStaticMesh& Mesh);

#if WITH_EDITOR
	/** One-sided saved dungeon meshes, including future kits, receive save-time winding checks. */
	ACBRIDGE_API bool ShouldValidateWinding(const UStaticMesh& Mesh);
	/** Diagnose mirrored/degenerate authored geometry without flipping valid assets or their normals. */
	ACBRIDGE_API FString CheckWinding(const UStaticMesh& Mesh);
#endif
}
