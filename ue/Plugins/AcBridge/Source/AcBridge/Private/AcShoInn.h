#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;
struct FAcScenePlacement;

namespace AcShoInn
{
inline constexpr uint32 ExteriorId = 0x01000D36;
inline constexpr uint32 StairId = 0x020002FE;
inline constexpr uint32 CornerId = 0x010009D2;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Inn/");
TArray<FSoftObjectPath> AssetPaths();
TArray<FSoftObjectPath> InteriorAssetPaths();
bool IsRoom(uint32 Shape);
bool IsReady();
bool MatchesCorner(const FVector& Position);
bool IsInnCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements);
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}
