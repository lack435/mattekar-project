#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcSandEntrance
{
inline constexpr uint32 ExteriorId = 0x01002BEF;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/SandEntrance/");
bool IsEntrance(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths();
bool Attach(UStaticMeshComponent& Source, uint32 Identity, const TArray<uint32>* Surfaces = nullptr);
}
