#pragma once

#include "AcBiomeAuthoredMotion.h"
#include "AcBiomeDressingCustomData.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSeasonCollisionGuard.h"
#include "Components/PrimitiveComponent.h"
#include "Math/UnrealMathUtility.h"
#include "Materials/MaterialInstanceDynamic.h"

inline void ConfigureBiomeGrassSurface(UPrimitiveComponent& Component, const FString& Species)
{
	const bool bGrass = FAcBiomeAuthoredMotion::ForSpecies(Species).bShortGrass ||
		Species.EndsWith(TEXT("-grass"));
	// M_BiomeFoliage owns primitive float 0. Per-component selection keeps grass
	// separate from herbs/sedges that share the same weather MID and motion bucket.
	Component.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::BiomeGrassSurface, bGrass ? 1.0f : 0.0f);
}

/** How a dressing species responds to winter (ADR 0062, #7915); see EAcBiomeWinterRole. */
inline EAcBiomeWinterRole ResolveBiomeWinterRole(const FString& Species)
{
	if (Species.EndsWith(TEXT("-creeping-weed")) || Species.EndsWith(TEXT("-clover")))
	{
		return EAcBiomeWinterRole::CreepingHerb;
	}
	if (Species.EndsWith(TEXT("-litter")))
	{
		return EAcBiomeWinterRole::Litter;
	}
	if (Species.Contains(TEXT("flower")))
	{
		return EAcBiomeWinterRole::Flower;
	}
	if (FAcBiomeAuthoredMotion::ForSpecies(Species).bShortGrass || Species.Contains(TEXT("grass")) ||
		Species.Contains(TEXT("reed")) || Species.Contains(TEXT("sedge")) || Species.EndsWith(TEXT("dry-tuft")))
	{
		return EAcBiomeWinterRole::Grass;
	}
	for (const TCHAR* Herbaceous : {TEXT("fern"), TEXT("herb-"), TEXT("weed")})
	{
		if (Species.Contains(Herbaceous))
		{
			return EAcBiomeWinterRole::Herb;
		}
	}
	for (const TCHAR* Woody : {TEXT("scrub"), TEXT("shrub"), TEXT("saltbush"), TEXT("rosette"), TEXT("willow"),
		TEXT("juniper")})
	{
		if (Species.Contains(Woody))
		{
			return EAcBiomeWinterRole::DormantLeaf;
		}
	}
	return EAcBiomeWinterRole::None;
}

// The forest grass kit includes the pasture's tall, broad blades. The
// material keeps their low growth green. Fine lawns and reeds stay out.
inline bool IsAutumnPasturePlant(const FString& Species)
{
	return Species.StartsWith(TEXT("species/short-grass")) || Species == TEXT("species/holtburg-dry-grass") ||
		Species.Contains(TEXT("fern")) || Species.StartsWith(TEXT("species/herb-"));
}

// The grass shader uses load above one solely for Winter burial, fully
// pressing the surviving tufts at 1.22. Never raise the site's cover fraction.
inline float BiomePathWinterLoad(EAcBiomeWinterRole Role, float Load, float FieldWear)
{
	if (Role != EAcBiomeWinterRole::Grass || Load < 1.0f || FieldWear <= 0.0f)
	{
		return Load;
	}
	return FMath::Max(Load, 1.0f + 0.22f * FMath::SmoothStep(0.24f, 0.58f, FieldWear));
}

/**
 * Select the component's winter response (M_BiomeFoliage custom primitive float 1). Generated dressing has no
 * collision, so a season may retire it whole (AcSeasonCollisionGuard).
 */
inline EAcBiomeWinterRole ConfigureBiomeWinterRole(UPrimitiveComponent& Component, const FString& Species)
{
	const EAcBiomeWinterRole Role = ResolveBiomeWinterRole(Species);
	Component.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::BiomeWinterRole, static_cast<float>(Role));
	AcSeasonCollisionGuard::BindVanishPermission(Component, /*bMayVanish=*/true);
	return Role;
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
