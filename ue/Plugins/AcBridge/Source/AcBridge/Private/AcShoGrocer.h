#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcShoGrocer
{
inline constexpr uint32 ExteriorId = 0x01000DDA;
inline constexpr uint32 ShingledExteriorId = 0x01002297;
inline constexpr uint32 StairId = 0x0200030C;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Grocer/");
bool IsRoom(uint32 Shape);
bool IsShingledRoom(uint32 Shape);
bool IsExterior(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths(bool bShingled = false);
TArray<FSoftObjectPath> InteriorAssetPaths(bool bShingled = false);
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}
