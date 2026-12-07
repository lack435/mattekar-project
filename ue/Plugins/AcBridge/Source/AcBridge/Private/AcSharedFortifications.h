#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcSharedFortifications
{
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/SharedFortifications/");
inline constexpr uint32 MovingGateSetupId = 0x02000281;
bool IsSupported(uint32 ModelOrShape);
bool IsDetail(uint32 ModelOrShape);
TArray<FSoftObjectPath> AssetPaths(bool bDetails);
void Attach(UStaticMeshComponent& Source, uint32 ModelOrShape);
}
