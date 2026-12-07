#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

class UStaticMesh;

/**
 * Issue #3419: UE's automatic reducer can delete every triangle of a small material section, and a
 * reduced LOD that keeps a stale section map draws its survivors in the wrong material (the Gharu'ndim
 * terrace arch turned pale at LOD3; issue #3424 found the same in the temperate fern-stones, whose LOD3
 * lost its fern). A saved mesh's reduced LODs must draw LOD0's materials in LOD0's section order,
 * neighbouring sections of one material counted once. The one exemption is a last-LOD far proxy drawn only by
 * GH_Distant_* or SHO_Distant_* slots: the single-section capture bake of a Gharu'ndim or Sho building (distant_bake.py).
 *
 * Issue #3548: a mesh whose every LOD is authored with its own surface atlas (the cloud scenery plants,
 * import_cloud_scenery.py) declares it in package metadata, SurfacesKey=PerLodAtlas. Its LODs instead
 * each draw one slot that no other LOD draws.
 */
namespace AcReducedLodSections
{
	inline const FName SurfacesKey{TEXT("MattekarLodSurfaces")};
	inline const TCHAR* const PerLodAtlas = TEXT("PerLodAtlas");

	/** Empty when each LOD's ordered section slots (LodSlots[Lod]) obey the rule; otherwise why not.
	 * bPerLodAtlases applies the per-LOD atlas rule instead. */
	FString Check(const FString& MeshName, TConstArrayView<TArray<int32>> LodSlots, TConstArrayView<FName> SlotNames,
		bool bPerLodAtlases = false);
	/** The rule over a saved mesh's render sections. */
	FString Check(const UStaticMesh& Mesh);
}
