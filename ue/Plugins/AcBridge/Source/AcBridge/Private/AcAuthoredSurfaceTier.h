#pragma once

#include "Containers/Set.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcAssetLibrary;
class UMaterialInterface;
class UObject;
class UStaticMeshComponent;

/** Keeps the authored materials an owner shows on its own static mesh components at the player's
 *  surface shader tier (issue #2761). The owner checks BeginRefresh from its tick; it reports a tier
 *  change once, and RefreshMesh then rebinds only slots still wearing the mesh's authored material
 *  or a tier material this helper applied, never another owner's (a weather wrapper, a fade). */
class FAcAuthoredSurfaceTier
{
public:
	/** The asset library when the tier changed since the last call (or after Invalidate), else null. */
	UAcAssetLibrary* BeginRefresh(const UObject& WorldContext);
	/** The next BeginRefresh reports a change: call after adding components or slots. */
	void Invalidate() { Generation = 0; }
	void RefreshMesh(UStaticMeshComponent& Mesh, UAcAssetLibrary& Assets);
	/** Material is Authored, or a tier material this helper applied in place of an authored one. */
	bool IsOwn(const UMaterialInterface* Material, const UMaterialInterface* Authored) const;
	void Remember(const UMaterialInterface* Applied) { AppliedMaterials.Add(Applied); }

private:
	uint64 Generation = 0;
	/** The world's asset library, found once: every owner asks every tick (#4568). */
	TWeakObjectPtr<UAcAssetLibrary> Library;
	TSet<TWeakObjectPtr<const UMaterialInterface>> AppliedMaterials;
};
