#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Transform.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UStaticMesh;
class UStaticMeshComponent;
struct FAcEnvCell;
struct FAcEnvCellPortal;

namespace AcEarthTunnel
{
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/");bool IsStyled(const FAcEnvCell& Cell);
bool HasMossBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal, const FAcEnvCell& Other);
bool HasMossOpening(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal, const FAcEnvCell& Other);
bool HasPlasterBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool HasEarthOutletBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool HasEarthAlcoveBoundary(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool HasMatchingEarthOpening(const FAcEnvCell& Cell, const FAcEnvCellPortal& Portal, const FAcEnvCell& Other);
/**
 * Add the shared stone collar (PlasterTransition/SM_Collar) where an earth passage meets a plaster
 * room, at Placement in Shell's frame. Null if the addition could not be made. Only a crossing
 * mouth also carries a closed variant a door can claim (#4252); the other collars stay drawn.
 */
UStaticMeshComponent* AddPlasterCollar(UStaticMeshComponent& Shell, UStaticMesh& Collar, const FTransform& Placement);
TArray<FSoftObjectPath> AssetPaths();
bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
