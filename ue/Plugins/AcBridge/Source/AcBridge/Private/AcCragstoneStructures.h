#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "UObject/SoftObjectPath.h"

class UMeshComponent;
class UStaticMeshComponent;
struct FAcScenePlacement;

namespace AcCragstoneStructures
{
enum class EFamily : uint8 { None, Tent, Windmill, Hilltop, Shelter, Tower, Coastal, Watchtower, Lighthouse, Guardian, FloatingLighthouse, FloatingDisc, FloatingBridge, FloatingPost, LowShrine, Spire, Fort, Earthen, FloatingTower, LeaningTower, DropWatchtower, SteppedFortress, CrownedShrine, SummitTower, TornTower, AscendingTowers, InlandFortress, CourtyardPaving };
EFamily FamilyFor(uint32 Identity);
/** The trial replaces one wall slot without claiming the room's paving. */
bool UsesFloatingPartition(uint32 Identity);
bool IsExterior(uint32 Identity);
bool HasWeather(uint32 Identity);
/** Overlapping placements draw only the steps above the preceding landing. */
void MarkStairOverlap(UMeshComponent& Source, const FAcScenePlacement& Flight, TConstArrayView<FAcScenePlacement> Neighbours);
TArray<FSoftObjectPath> AssetPaths(EFamily Family);
constexpr uint32 FloatingTowerExterior = 0x01001776;
/** The floating tower's room that holds its rear scroll, on the tower's own origin. */
constexpr uint32 FloatingTowerChamber = 0x04230001;
// Complete bundles only; native collision, setup poses and cell ownership remain authoritative.
// FullCellId is the room being dressed, or 0: one hilltop hall has a mural on its end wall and no relief there.
// Furniture: where the chamber's own statics stand, in the source's frame. The floating tower leaves
// its rear scroll out where one stands in the scroll's place (#9132).
TArray<UStaticMeshComponent*> Attach(UMeshComponent& Source, uint32 Identity, const TArray<uint32>* CellSurfaces = nullptr,
	uint32 FullCellId = 0, TConstArrayView<FVector> Furniture = {});
/** The wall torches Attach mounts on a source, in its frame. The interior light system counts their
 *  flames as lights the room already has (#3640); interior_light_recipe.json kit_torches mirrors them. */
TArray<FTransform> TorchMounts(uint32 Identity);
/** TorchMounts where Attach shows them: none while the source's parts or the torch are missing. */
TArray<FTransform> ShownTorchMounts(uint32 Identity);
}
