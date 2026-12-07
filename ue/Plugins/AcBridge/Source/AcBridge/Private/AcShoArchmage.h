#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;
struct FAcScenePlacement;

namespace AcShoArchmage
{
inline constexpr uint32 ExteriorId = 0x010009D4;
inline constexpr uint32 CornerId = 0x010009D3;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Archmage/");
bool IsRoom(uint32 Shape);
bool IsReady();
	uint32 GetExteriorGeneration();
bool MatchesCorner(const FVector& Position);
bool FindDoorMount(const FVector& Position, FTransform& OutMount);
bool IsArchmageCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements);
TArray<FSoftObjectPath> AssetPaths();
TArray<FSoftObjectPath> InteriorAssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}
