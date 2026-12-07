#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;
class UAcStaticParticleComponent;
struct FAcScenePlacement;

namespace AcGharundimF38
{
inline constexpr uint32 ExteriorId = 0x01000F38;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/BuildingF38/");
bool IsRoom(uint32 Shape);
TArray<FSoftObjectPath> AssetPaths();
void AttachExterior(UMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
void AttachProp(UStaticMeshComponent& Source, uint32 Shape, uint32 Model);
void AttachFixture(UAcStaticParticleComponent& Program, const UMeshComponent& Anchor);
void AttachRoofBench(UStaticMeshComponent& Source, const FAcScenePlacement& Prop,
	const TArray<FAcScenePlacement>& Placements);
}
