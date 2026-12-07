#include "AcAuthoredSurfaceTier.h"
#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

UAcAssetLibrary* FAcAuthoredSurfaceTier::BeginRefresh(const UObject& WorldContext)
{
	UAcAssetLibrary* Assets = Library.Get();
	if (!Assets)
	{
		const UWorld* World = WorldContext.GetWorld();
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
		Library = Assets;
	}
	if (!Assets || Assets->GetSurfaceShaderGeneration() == Generation) { return nullptr; }
	Generation = Assets->GetSurfaceShaderGeneration();
	return Assets;
}

void FAcAuthoredSurfaceTier::RefreshMesh(UStaticMeshComponent& Mesh, UAcAssetLibrary& Assets)
{
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	if (!Asset) { return; }
	for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* Authored = Asset->GetMaterial(Slot);
		UMaterialInterface* Current = Mesh.GetMaterial(Slot);
		if (!Authored || !IsOwn(Current, Authored)) { continue; }
		UMaterialInterface* Desired = Assets.ResolveSurfaceShaderMaterial(Authored);
		Remember(Desired);
		if (Desired != Current) { Mesh.SetMaterial(Slot, Desired); }
	}
}

bool FAcAuthoredSurfaceTier::IsOwn(const UMaterialInterface* Material, const UMaterialInterface* Authored) const
{
	return Material && (Material == Authored || AppliedMaterials.Contains(Material));
}
