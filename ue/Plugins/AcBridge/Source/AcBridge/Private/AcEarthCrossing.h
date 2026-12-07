#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UStaticMesh;
class UStaticMeshComponent;
struct FAcEnvCell;

namespace AcEarthCrossing
{
int32 Recognize(const UStaticMesh& Mesh);
bool IsSupportedLayout(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
TArray<FSoftObjectPath> AssetPaths();
bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
