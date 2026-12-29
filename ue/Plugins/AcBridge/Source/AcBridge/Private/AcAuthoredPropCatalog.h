#pragma once

#include "AcAuthoredPropPolicy.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Transform.h"

class UMeshComponent;

/**
 * Where each authored prop role's art lives: the parts its kit draws and each part's asset path.
 * UAcAuthoredPropComponent loads and places them; a new prop batch adds its roles here.
 */
namespace AcAuthoredPropCatalog
{
/** Whether this role draws a timber bridge kit. */
bool IsTimberBridge(AcAuthoredProp::ERole Role);
/** The kit's part names for this placement, in draw order. RoomShell (may be null) is the env cell shell holding
 *  the source, for a fixture whose cut follows its room (the Olthoi ceiling fan). */
TArray<FString> PropParts(uint32 Identity, const UMeshComponent* RoomShell, const UMeshComponent& Source);
/** Stable farmed crown and fit selection across world-origin rebasing. */
uint32 FarmedPineVariation(const UMeshComponent& Source);
/** The static mesh object path for one of Role's parts. */
FString PropAsset(AcAuthoredProp::ERole Role, const FString& Part);
/** Apply the kit's local orientation for one part to its mount. */
FTransform OrientPart(AcAuthoredProp::ERole Role, const FString& Part, const FTransform& Mount);
/** Optional slot-0 material override for a colour-variant role that reuses another role's mesh; empty otherwise. */
FString RoleMaterialOverridePath(AcAuthoredProp::ERole Role);
/** The light profile of a lamp whose own housing shades its light (#10201), or empty. */
FString LightProfilePath(AcAuthoredProp::ERole Role);
/** The road arrow sign's per-destination material for its weenie class. */
FString RoadSignMaterialPath(uint32 WeenieClassId);
}
