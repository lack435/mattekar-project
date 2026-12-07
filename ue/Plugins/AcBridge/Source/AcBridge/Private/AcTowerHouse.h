#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"

class UStaticMeshComponent;

namespace AcTowerHouse
{
inline constexpr uint32 ExteriorId = 0x01002232;
inline bool IsRoom(uint32 Shape) { return Shape >= 0x04C70000 && Shape <= 0x04C70006; }
/** Weather identity of the authored exterior parts in the streamer's wrapper cache. */
inline constexpr const TCHAR* ExteriorWeather = TEXT("TowerHouseExterior");
TArray<const TCHAR*> ExteriorParts();
/** Attach the authored exterior; OutParts, when given, receives the parts added now. */
bool AttachExterior(UStaticMeshComponent& Source, uint32 Model, TArray<UStaticMeshComponent*>* OutParts = nullptr);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
}
