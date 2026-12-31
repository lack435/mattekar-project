#pragma once

#include "AcBiomeProfileAsset.h"
#include "Engine/StaticMesh.h"

class UMaterialInterface;

namespace AcBiomeP2AssetGenPrivate
{
	void AddGroundcoverBindings(UAcBiomeProfileAsset& Profile, UStaticMesh* SpreadingMesh, UStaticMesh* BentMesh, UMaterialInterface* Material);
	bool AddHoltburgGroundCoverBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material);
	bool AddSnowCornerBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material);
	bool AddDesertCornerBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material);
	bool AddDesertBroadStrokesBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material);
	bool AddDesertUnderstoryBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material);
	bool AddDesertGroundBindings(UAcBiomeProfileAsset& Profile);
	bool AddSpellBotanicalBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material);
	bool AddCornerAccentBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material);
	bool AddVolcanicReliefBindings(UAcBiomeProfileAsset& Profile);
	UAcBiomeProfileAsset* BuildProfile(UStaticMesh* MicroMesh, UStaticMesh* MesoMesh, UStaticMesh* MicroVariantMesh, UStaticMesh* MesoVariantMesh, UStaticMesh* ShortGrassMesh, UStaticMesh* SpreadingMesh, UStaticMesh* BentMesh, UStaticMesh* DesertMicroMesh, UStaticMesh* DesertMesoMesh, UStaticMesh* DesertShrubMesh, UStaticMesh* DesertSandstoneMesh, UStaticMesh* DesertStoryMesh, UMaterialInterface* Material);
	UAcBiomeProfileAsset* BuildClassicNone();
}
