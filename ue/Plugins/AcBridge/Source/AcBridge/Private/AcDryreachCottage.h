#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcDryreachCottage
{

inline constexpr uint32 ExteriorId = 0x01001050;
inline constexpr uint32 FirstRoomId = 0x03DE0000;
inline constexpr uint32 LastRoomId = 0x03DE0004;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/DryreachCottage/");

bool IsSupported(uint32 ModelOrShape);
TArray<FSoftObjectPath> AssetPaths();
/** The oven's coal bed, in the oven cell's frame: its fire places it (UAcFireplaceFireComponent). */
FSoftObjectPath CoalBedPath();
void Attach(UStaticMeshComponent& Source, uint32 ModelOrShape);

}
