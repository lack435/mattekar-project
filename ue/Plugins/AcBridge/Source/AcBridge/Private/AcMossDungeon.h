#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

struct FAcEnvCell;
struct FProcMeshSection;

namespace AcMossDungeon
{

inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/MossGarden/");
/** The floor's ferns are the biome fern clump, placed as their own meshes so they sway like the
 *  world's ferns (#4298 follow-up), not merged into the cell's growth as the GroundFern module was. */
inline constexpr const TCHAR* FernMeshPath = TEXT(
	"/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-v2/StaticMeshes/forest-fern-clump-v2.forest-fern-clump-v2");
/** AssetPaths(): eight donor modules, four masters, then the fern. */
inline constexpr int32 FernAssetIndex = 12;
using FModuleLods = TArray<TArray<TArray<FProcMeshSection>>>;

uint32 StyledSlots(const FAcEnvCell& Cell);
bool FindEarthBoundaries(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, uint16& OutBoundaries);
uint64 CacheKey(const FAcEnvCell& Cell, uint16 Boundaries = 0);
TArray<FSoftObjectPath> AssetPaths();
bool Build(const FAcEnvCell& Cell, uint32 Mask, const FModuleLods& Modules, int32 Lod,
	TArray<FProcMeshSection>& OutSections, uint16 Boundaries = 0);
/** The fern placements on the cell's styled floors, in the cell's (UE) frame: one per fern tile the
 *  GroundFern module filled, with that tile's turn, scale and jitter, clear of walls and earth collars. */
TArray<FTransform> FernPlacements(const FAcEnvCell& Cell, uint32 Mask, uint16 Boundaries = 0);

}
