#pragma once

#include "AcBiomeAuthoredMotion.h"
#include "Components/PrimitiveComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

inline void ConfigureBiomeGrassSurface(UPrimitiveComponent& Component, const FString& Species)
{
	const bool bGrass = FAcBiomeAuthoredMotion::ForSpecies(Species).bShortGrass ||
		Species.EndsWith(TEXT("-grass"));
	// M_BiomeFoliage owns primitive float 0. Per-component selection keeps grass
	// separate from herbs/sedges that share the same weather MID and motion bucket.
	Component.SetCustomPrimitiveDataFloat(0, bGrass ? 1.0f : 0.0f);
}

inline void ApplyBiomeDressingMaterial(UMaterialInstanceDynamic& Material,
    const FAcBiomeAuthoredMotion& Motion, const FString& Species)
{
    if (Species == TEXT("species/holtburg-dry-grass"))
    {
        Material.SetVectorParameterValue(TEXT("BiomeColorTint"), FLinearColor(1.55f*.74f, 1.30f*.80f, 0.82f*.86f));
        Material.SetScalarParameterValue(TEXT("SurfaceResponseStrength"), 0.10f);
    }
    else if (Species == TEXT("species/holtburg-creeping-weed"))
    {
        Material.SetScalarParameterValue(TEXT("SurfaceResponseStrength"), 0.16f);
    }
    else if (Species == TEXT("species/holtburg-fine-grass"))
    {
        Material.SetVectorParameterValue(TEXT("BiomeColorTint"), FLinearColor(.71f,.76f,.46f));
    }
    else if (Species == TEXT("species/holtburg-hill-grass"))
    {
        Material.SetVectorParameterValue(TEXT("BiomeColorTint"), FLinearColor(.53f,.63f,.36f));
    }
    else if (Species == TEXT("species/holtburg-white-flowers"))
    {
        Material.SetVectorParameterValue(TEXT("BiomeColorTint"), FLinearColor::White);
        Material.SetScalarParameterValue(TEXT("SurfaceResponseStrength"), .16f);
    }
    else if (Species == TEXT("species/holtburg-hillside-scrub"))
    {
        Material.SetVectorParameterValue(TEXT("BiomeColorTint"), FLinearColor(.72f,.78f,.55f));
    }
    else if (Species == TEXT("species/holtburg-hill-fern"))
    {
        Material.SetVectorParameterValue(TEXT("BiomeColorTint"), FLinearColor(.64f,.69f,.40f));
    }
    // Apply absorption after the static weather binding so its snow/projection
    // policy is retained. Both species already own distinct motion-cache buckets.
    Material.SetScalarParameterValue(TEXT("BiomeShortGrass"), Motion.bShortGrass ? 1.0f : 0.0f);
    // Each category has a distinct quantized strength in the MID cache key.
    // Mattekar.Biome.AuthoredMotion checks all shared-bucket parameters agree.
    Material.SetScalarParameterValue(TEXT("BiomeRooted"), Motion.Strength > 0.0f ? 1.0f : 0.0f);
    Material.SetScalarParameterValue(TEXT("BiomeRootHeightCm"), Motion.RootHeightCm);
    Material.SetScalarParameterValue(TEXT("BiomeMaximumOffsetCm"), Motion.MaximumOffsetCm);
}
