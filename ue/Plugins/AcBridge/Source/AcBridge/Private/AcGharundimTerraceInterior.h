#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcGharundimTerraceInterior
{
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior/");
bool IsRoom(uint32 Shape);
bool Matches(uint32 Shape, const TArray<uint32>& Surfaces);
TArray<FSoftObjectPath> AssetPaths();
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
void AttachProp(UStaticMeshComponent& Source, uint32 Shape,
	uint32 Model, const TArray<uint32>& Surfaces);
}
