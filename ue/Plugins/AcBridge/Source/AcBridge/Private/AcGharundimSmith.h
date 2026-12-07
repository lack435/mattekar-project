#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcGharundimSmith
{
inline constexpr uint32 ExteriorId = 0x01000E40;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/");
bool IsRoom(uint32 Shape);
bool Matches(uint32 Shape, const TArray<uint32>& Surfaces);
TArray<FSoftObjectPath> AssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
}
