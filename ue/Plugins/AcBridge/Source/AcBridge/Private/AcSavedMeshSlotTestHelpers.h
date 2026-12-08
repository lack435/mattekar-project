#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

// Puts Material in one slot of a saved static mesh, the way a test blanks a saved finish to show
// an incomplete bundle stays native and then puts the finish back. It writes the slot directly:
// UStaticMesh::SetMaterial is an editor edit (an undo transaction, PostEditChange and a full
// render-data and distance-field rebuild of the saved mesh), which cost several seconds per call
// in the headless suite and left the saved package dirty (#7469). The bundle checks read the slot,
// not the rebuilt render data, so they see the same mesh either way.
inline void SetSavedMeshSlot(UStaticMesh& Mesh, int32 Slot, UMaterialInterface* Material)
{
	TArray<FStaticMaterial>& Slots = Mesh.GetStaticMaterials();
	if (Slots.IsValidIndex(Slot))
	{
		Slots[Slot].MaterialInterface = Material;
	}
}
#endif
