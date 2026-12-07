#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;
struct FAcEnvCell;
namespace AcOlthoiTunnel { struct FProfile; }

namespace AcOlthoiTunnelTransitions
{
const AcOlthoiTunnel::FProfile* FindProfile(const FAcEnvCell& Cell);
TArray<FSoftObjectPath> AssetPaths();
bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
