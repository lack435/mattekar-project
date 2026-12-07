#pragma once

#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "Templates/Function.h"

class AActor;
class UAcPrefabLightSlotComponent;
struct FAcEnvCell;

namespace AcDungeonChandelierFit
{
	// Opt a fitted ceiling slot into replacing a placed chandelier in its open room.
	void Bind(UAcPrefabLightSlotComponent& Slot, const FVector& PlateAcPos, uint32 Setup,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
	void RegisterRetail(AActor& Actor, uint32 CellId, int32 StaticIndex);
	void SetReady(UAcPrefabLightSlotComponent& Slot, bool bReady);
	void Release(UAcPrefabLightSlotComponent& Slot);
}
