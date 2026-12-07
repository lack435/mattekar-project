#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcSanctuarySpire
{
TArray<FSoftObjectPath> AssetPaths();
bool IsRoomPalette(uint32 Identity, const TArray<uint32>& Surfaces);
TArray<UStaticMeshComponent*> Attach(UMeshComponent& Source, uint32 Identity, const TArray<uint32>* CellSurfaces);
}
