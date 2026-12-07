#pragma once

#include "Containers/Array.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;
class UMaterialInterface;
struct FAcEnvCell;

namespace AcOlthoiGallery
{
TArray<FSoftObjectPath> AssetPaths();
bool AreAssetsReady();
bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, FName Group, TArray<UStaticMeshComponent*>& OutAdded);
FName CeilingGroup(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
UMaterialInterface* CeilingMaterial();
}
