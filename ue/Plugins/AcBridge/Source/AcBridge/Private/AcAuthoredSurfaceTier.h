#pragma once

#include "Containers/Map.h"
#include "Materials/MaterialInterface.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcAssetLibrary;
class UObject;
class UStaticMeshComponent;

/** Keeps the authored materials an owner shows on its own static mesh components at the player's
 *  surface shader tier (issue #2761). The owner checks BeginRefresh from its tick; it reports a tier
 *  change once, and RefreshMesh then rebinds only slots still wearing the mesh's authored material
 *  or a tier material this helper applied (to that material's own tier), never another owner's
 *  (a weather wrapper, a fade). */
class FAcAuthoredSurfaceTier
{
public:
	/** The asset library when the tier changed since the last call (or after Invalidate), else null. */
	UAcAssetLibrary* BeginRefresh(const UObject& WorldContext);
	/** The next BeginRefresh reports a change: call after adding components or slots. */
	void Invalidate() { Generation = 0; }
	/** Records a mesh's authored materials. An owner that assigns one mesh's finish to another calls this for
	 *  all its meshes before refreshing any, so that a finish is known whichever of them comes first. */
	void RememberAuthored(const UStaticMeshComponent& Mesh);
	void RefreshMesh(UStaticMeshComponent& Mesh, UAcAssetLibrary& Assets, UMaterialInterface* FirstSlotFinish = nullptr);
	/** Material is Authored, or a tier material this helper applied for that same finish. */
	bool IsOwn(const UMaterialInterface* Material, const UMaterialInterface* Authored) const;
	void Remember(const UMaterialInterface* Applied, UMaterialInterface* Authored) { AppliedMaterials.Add(Applied, Authored); }

private:
	uint64 Generation = 0;
	/** The world's asset library, found once: every owner asks every tick (#4568). */
	TWeakObjectPtr<UAcAssetLibrary> Library;
	/** Each authored and tier material this owner has shown, and the authored material it stands for. */
	TMap<TWeakObjectPtr<const UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>> AppliedMaterials;
};
