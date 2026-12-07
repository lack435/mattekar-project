#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcShoBlackSwan
{
inline constexpr uint32 ExteriorId = 0x01000D6B;
inline constexpr uint32 StairId = 0x02000303;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/BlackSwan/");
bool IsRoom(uint32 Shape);
TArray<FSoftObjectPath> AssetPaths();
TArray<FSoftObjectPath> InteriorAssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}
