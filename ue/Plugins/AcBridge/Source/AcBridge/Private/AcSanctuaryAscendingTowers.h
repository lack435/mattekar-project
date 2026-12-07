#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcSanctuaryAscendingTowers
{
bool IsSupported(uint32 Identity);
bool IsRoomPalette(uint32 Identity, const TArray<uint32>& Surfaces);
TArray<FSoftObjectPath> AssetPaths();
TArray<UStaticMeshComponent*> Attach(UMeshComponent& Source, uint32 Identity, const TArray<uint32>* CellSurfaces);
}
