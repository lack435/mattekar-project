#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcGharundimTowerHouse
{
inline constexpr uint32 ExteriorId = 0x010025E6;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TowerHouse25E6/");
bool IsRoom(uint32 Shape);
TArray<FSoftObjectPath> AssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
}
