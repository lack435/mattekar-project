#pragma once

#include "AcAuthoredPropPolicy.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Transform.h"

class UMaterialInterface;
class UMeshComponent;
class UWorld;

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
/** Six stable choices across world-origin rebasing. Used by pine mounts, steps and slate wear. */
uint32 PlacementVariation(const UMeshComponent& Source);
/** The static mesh object path for one of Role's parts. */
FString PropAsset(AcAuthoredProp::ERole Role, const FString& Part);
/** Apply the kit's local orientation for one part to its mount. */
FTransform OrientPart(AcAuthoredProp::ERole Role, const FString& Part, const FTransform& Mount);
/** Optional slot-0 material override for a colour-variant role that reuses another role's mesh; empty otherwise. */
FString RoleMaterialOverridePath(AcAuthoredProp::ERole Role);
/** Shared creature payload material for a posed static corpse that reuses the living creature's master and maps,
 *  with optional corpse-only base-colour and normal overrides so living creatures remain untouched. */
struct FCreaturePayloadMaterialSpec
{
	const TCHAR* Directory = nullptr;
	bool bDarkenEyes = false;
	FLinearColor EyeRect1 = FLinearColor(0.f, 0.f, 1.f, 1.f);
	FLinearColor EyeRect2 = FLinearColor(0.f, 0.f, 1.f, 1.f);
	const TCHAR* BaseColorOverridePath = nullptr;
	const TCHAR* NormalMapOverridePath = nullptr;
};
FCreaturePayloadMaterialSpec CreaturePayloadMaterial(AcAuthoredProp::ERole Role);
/** Cached per-world dynamic material for a creature-backed prop role, or null if not a creature-backed role / unavailable. */
UMaterialInterface* ResolveCreaturePropMaterial(UWorld* World, AcAuthoredProp::ERole Role);
/** The light profile of a lamp whose own housing shades its light (#10201), or empty. */
FString LightProfilePath(AcAuthoredProp::ERole Role);
/** The road arrow sign's per-destination material for its weenie class. */
FString RoadSignMaterialPath(uint32 WeenieClassId);
}
