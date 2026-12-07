#pragma once

#include "AcBiomeP2AssetGenShared.h"
#include "AcBiomeProfileAsset.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

inline bool AddHoltburgHillBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material, const TCHAR* AssetRoot)
	{
		const TCHAR* Keys[] = {TEXT("species/holtburg-hill-grass"), TEXT("species/holtburg-hill-fern")};
		// The hill fern is the biome fern clump, authored World Art with the forest fern's surface and wind.
		const FString MeshPaths[] = {
			FString::Printf(TEXT("%s/SM_HoltburgFineGrass.SM_HoltburgFineGrass"), AssetRoot),
			AcBiomeP2AssetGenPrivate::FernClumpMeshPath};
		UMaterialInterface* FernMaterial = LoadObject<UMaterialInterface>(nullptr,
			AcBiomeP2AssetGenPrivate::FernClumpMaterialPath);
		UMaterialInterface* Materials[] = {Material, FernMaterial};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Keys); ++Index)
		{
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *MeshPaths[Index]);
			if (!Mesh || !Materials[Index]) { return false; }
			const FString Key(Keys[Index]);
			Profile.MicroSpeciesKeys.AddUnique(Key);
			Profile.AuthoredSpeciesBindings.RemoveAll([&Key](const FAcBiomeAuthoredSpeciesAssetBinding& Row)
			{ return Row.SpeciesKey == Key; });
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = Key;
			Binding.Mesh = Mesh;
			Binding.Material = Materials[Index];
			Binding.bMeso = false;
		}
		return true;
	}
