#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;
struct FAcEnvCell;

namespace AcDungeonArch
{
bool IsStyled(const FAcEnvCell& Cell);
TArray<FSoftObjectPath> AssetPaths();
/** Complete saved kit or native drawing, owned by the existing presentation component. */
bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots);
}
