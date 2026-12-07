#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;
struct FAcScenePlacement;

namespace AcShoSmith
{
inline constexpr uint32 ExteriorId = 0x01000D14;
inline constexpr uint32 CornerId = 0x010009D3;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Smith/");
inline constexpr const TCHAR* InteriorRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/SmithInterior/");
bool IsDoor(uint32 Identity);
bool IsRoom(uint32 Shape);
FString DoorAsset(uint32 Identity);
bool IsReady();
bool MatchesCorner(const FVector& Position);
bool IsSmithCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements);
TArray<FSoftObjectPath> AssetPaths();
TArray<FSoftObjectPath> InteriorAssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}
