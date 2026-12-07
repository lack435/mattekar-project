#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;

namespace AcGharundimTerrace
{
inline constexpr uint32 ExteriorId = 0x01000E11;
inline constexpr uint32 VigaId = 0x01000BEB;
inline constexpr uint32 DoorId = 0x0200037E;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Terrace/");
TArray<FSoftObjectPath> AssetPaths();
bool IsReady();
void Attach(UMeshComponent& Source, uint32 Identity);
}
