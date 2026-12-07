#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcLogCottage
{

inline constexpr uint32 ExteriorId = 0x010017FE;
inline constexpr uint32 FirstRoomId = 0x04370000;
inline constexpr uint32 LastRoomId = 0x04370004;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/LytelthorpeLogCottage/");

bool IsSupported(uint32 ModelOrShape);
TArray<FSoftObjectPath> AssetPaths();
void Attach(UStaticMeshComponent& Source, uint32 ModelOrShape);

}
