#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;
struct FAcScenePlacement;

namespace AcShoJeweler
{
inline constexpr uint32 ExteriorId = 0x01000C87;
inline constexpr uint32 StairId = 0x02000291;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Jeweler/");
bool IsRoom(uint32 Shape);
bool IsReady();
bool MatchesCorner(const FVector& Position);
bool IsJewelerCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements);
TArray<FSoftObjectPath> AssetPaths();
TArray<FSoftObjectPath> InteriorAssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}
