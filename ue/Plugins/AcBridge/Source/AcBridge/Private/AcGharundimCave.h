#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcGharundimCave
{
inline constexpr uint32 ExteriorId = 0x010011A9;
inline constexpr uint32 BoulderId = 0x020005C9;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9/");
bool IsRoom(uint32 Identity);
bool IsSupported(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths();
bool Attach(UStaticMeshComponent& Source, uint32 Identity);
}
