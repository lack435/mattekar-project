#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcShoFences
{
inline constexpr uint32 Straight = 0x01000E61;
inline constexpr uint32 Diagonal = 0x01000E62;
inline constexpr uint32 Panel = 0x01000E64;
inline constexpr uint32 Gateway = 0x01000E65;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Fences/");
bool IsSupported(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths(uint32 Identity);
void Attach(UStaticMeshComponent& Source, uint32 Identity);
}
