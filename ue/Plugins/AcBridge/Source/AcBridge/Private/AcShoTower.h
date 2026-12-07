#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcShoTower
{
inline constexpr uint32 ExteriorId = 0x01000D15;
inline constexpr uint32 PagodaExteriorId = 0x01002E64;
inline constexpr uint32 InnerStairId = 0x020002F7;
inline constexpr uint32 EntryStairId = 0x020002F8;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Tower/");
inline constexpr const TCHAR* PagodaAssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Pagoda/");
bool IsExterior(uint32 Identity);
bool IsPagodaRoom(uint32 Shape);
bool IsRoom(uint32 Shape);
bool IsStair(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths();
TArray<FSoftObjectPath> InteriorAssetPaths();
TArray<FSoftObjectPath> PagodaInteriorAssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape, const FTransform& UnshrunkFrame);
void ReposePagodaRoom(UStaticMeshComponent& Source, const FTransform& UnshrunkFrame);
}
