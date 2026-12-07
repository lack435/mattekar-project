#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;
struct FAcEnvCell;

namespace AcOlthoiTunnel
{
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/");
inline const FName BendTag(TEXT("MattekarOlthoiTunnelBend"));
inline const FName JunctionTag(TEXT("MattekarOlthoiTunnelJunction"));
inline const FName SingleArmYTag(TEXT("MattekarOlthoiTunnelSingleArmY"));
bool IsStyled(const FAcEnvCell& Cell);
TArray<FSoftObjectPath> AssetPaths();
bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
