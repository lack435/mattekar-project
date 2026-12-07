#pragma once

#include "CoreMinimal.h"

class UObject;
class UPackage;

DECLARE_LOG_CATEGORY_EXTERN(LogAcBiomeP2AssetGen, Log, All);

namespace AcBiomeP2AssetGenPrivate
{
	inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/Biome/P2");
	// The fern clumps (species/fern-clump, -b and the Holtburg hill fern) are authored World Art imported
	// by ue/Tools/import_forest_fern_clumps.py, wearing the forest tall fern's material; bind, never rebuild.
	inline constexpr const TCHAR* FernClumpMeshPath = TEXT(
		"/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-v2/StaticMeshes/forest-fern-clump-v2.forest-fern-clump-v2");
	inline constexpr const TCHAR* FernClumpVariantMeshPath = TEXT(
		"/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-b-v2/StaticMeshes/forest-fern-clump-b-v2.forest-fern-clump-b-v2");
	inline constexpr const TCHAR* FernClumpMaterialPath =
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/M_ForestTallFern.M_ForestTallFern");

	bool SaveAsset(UPackage& Package, UObject& Asset);
}
