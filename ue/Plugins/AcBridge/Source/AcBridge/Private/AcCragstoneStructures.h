#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;

namespace AcCragstoneStructures
{
enum class EFamily : uint8 { None, Tent, Windmill, Hilltop, Shelter, Tower, Coastal, Watchtower, Lighthouse, Guardian, FloatingLighthouse, FloatingDisc, FloatingBridge, FloatingPost, LowShrine, Spire, Fort, Earthen, FloatingTower, LeaningTower, DropWatchtower, SteppedFortress, CrownedShrine, SummitTower, TornTower, AscendingTowers, InlandFortress, CourtyardPaving };
EFamily FamilyFor(uint32 Identity);
bool IsExterior(uint32 Identity);
bool HasWeather(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths(EFamily Family);
// Complete bundles only; native collision, setup poses and cell ownership remain authoritative.
TArray<UStaticMeshComponent*> Attach(UMeshComponent& Source, uint32 Identity, const TArray<uint32>* CellSurfaces = nullptr);
/** The wall torches Attach mounts on a source, in its frame. The interior light system counts their
 *  flames as lights the room already has (#3640); interior_light_recipe.json kit_torches mirrors them. */
TArray<FTransform> TorchMounts(uint32 Identity);
/** TorchMounts where Attach shows them: none while the source's parts or the torch are missing. */
TArray<FTransform> ShownTorchMounts(uint32 Identity);
}
