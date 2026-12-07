#pragma once

#include "AcAuthoredPropPolicy.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

class UMeshComponent;

/**
 * Where each authored prop role's art lives: the parts its kit draws and each part's asset path.
 * UAcAuthoredPropComponent loads and places them; a new prop batch adds its roles here.
 */
namespace AcAuthoredPropCatalog
{
/** The kit's part names for Role, in draw order. RoomShell (may be null) is the env cell shell holding
 *  the source, for a fixture whose cut follows its room (the Olthoi ceiling fan). */
TArray<FString> PropParts(AcAuthoredProp::ERole Role, const UMeshComponent* RoomShell, const UMeshComponent& Source);
/** Stable farmed crown and fit selection across world-origin rebasing. */
uint32 FarmedPineVariation(const UMeshComponent& Source);
/** The static mesh object path for one of Role's parts. */
FString PropAsset(AcAuthoredProp::ERole Role, const FString& Part);
/** The road arrow sign's per-destination material for its weenie class. */
FString RoadSignMaterialPath(uint32 WeenieClassId);
}
