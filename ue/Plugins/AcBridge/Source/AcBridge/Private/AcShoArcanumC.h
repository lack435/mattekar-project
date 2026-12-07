#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Transform.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcShoArcanumC
{
inline constexpr uint32 ExteriorId = 0x010022EF;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/ArcanumC/");
bool IsRoom(uint32 Shape);
TArray<FSoftObjectPath> AssetPaths();
TArray<FSoftObjectPath> InteriorAssetPaths();
void AttachExterior(UStaticMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape, const TMap<FName, int32>& Slots,
	const TArray<uint32>& Surfaces, const FTransform& UnshrunkFrame);
/** Return a bound room's authored joins to UnshrunkFrame after the shell's depth nudge moved
 *  it. The caller has made the shell's parts Movable (ReapplyEnvCellDepthNudge). */
void ReposeRoom(UStaticMeshComponent& Source, const FTransform& UnshrunkFrame);
}
