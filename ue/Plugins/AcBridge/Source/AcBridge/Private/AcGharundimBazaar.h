#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;

namespace AcGharundimBazaar
{
inline constexpr uint32 ExteriorId = 0x01000E3B;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/");
bool IsSupported(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths();
// Exact native identities own their fitted detail, transforms and streaming lifetime.
void Attach(UMeshComponent& Source, uint32 Identity);
}
