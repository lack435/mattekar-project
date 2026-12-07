#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcRiverBridge
{
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/RiverBridge/");
bool IsSupported(uint32 ModelId);
TArray<FSoftObjectPath> AssetPaths();
void Attach(UStaticMeshComponent& Source, uint32 ModelId);
}
