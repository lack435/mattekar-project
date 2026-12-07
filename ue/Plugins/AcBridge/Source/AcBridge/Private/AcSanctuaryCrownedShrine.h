#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcSanctuaryCrownedShrine
{
bool IsSupported(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths();
TArray<UStaticMeshComponent*> Attach(UMeshComponent& Source, uint32 Identity, const TArray<uint32>* CellSurfaces);
}
