#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcShoScribe
{
inline constexpr uint32 ExteriorId = 0x01000D67;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Scribe/");
bool IsRoom(uint32 Shape);
TArray<FSoftObjectPath> AssetPaths();
TArray<FSoftObjectPath> InteriorAssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}
