#pragma once

#include "Containers/Array.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;
class UWorld;

namespace AcShoGate
{
inline constexpr uint32 Identity = 0x01000E77;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Gates/");
TArray<FSoftObjectPath> AssetPaths();
void Attach(UStaticMeshComponent& Source, uint32 Model);
/** Visit every saved bell presented in World (Index 0 is the lower-hung bell_0, 1 is bell_1), for the bell
 *  audio (#3452). A bell drops out once its gate unloads. */
void ForEachBell(const UWorld& World, TFunctionRef<void(UStaticMeshComponent& Bell, int32 Index)> Visit);
}
