#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcCandethMarket
{
bool Supports(uint32 Landblock, uint32 Identity);
TArray<FSoftObjectPath> AssetPaths();
void Attach(UStaticMeshComponent& Source, uint32 Identity);
}
