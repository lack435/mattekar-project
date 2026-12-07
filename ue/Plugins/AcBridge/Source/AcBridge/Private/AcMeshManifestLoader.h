#pragma once

#include "CoreMinimal.h"

// Mesh/geometry manifest parsers (extracted from UAcAssetLibrary). Pure data: each fills only its
// out-map parameters and reads no library runtime state, so they live as free helpers the library's
// thin Load* wrappers call once. Kept out of the god-class where the resolvers, the async mesh
// caches, and the world-streamer subscribers stay.
//
// The imported Classic payload parsers that used to live here (setup_meshes.json,
// setup_placements.json, gfx_meshes.json, landblock_meshes.json, envcell_meshes.json) are gone:
// DAT-derived Classic world art is runtime-only for every session kind, so nothing loads them.
namespace AcAssetLibraryPrivate
{
	// Parse envcell_shapes.json into the per-shape { material slot name -> representative surface index }
	// slot map used to retexture spawned cell meshes by name.
	void LoadEnvCellShapeSlotManifest(TMap<uint32, TMap<FName, int32>>& OutEnvCellShapeSlots,
		TMap<uint32, TSet<int32>>& OutWrappedSlots);
}
