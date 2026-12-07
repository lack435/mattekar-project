#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "UObject/SoftObjectPtr.h"

#include "AcBiomeProfileAsset.generated.h"

class UMaterialInterface;
class UStaticMesh;

/** One exact project-authored species binding inside a multi-family Remastered profile. */
USTRUCT(BlueprintType)
struct FAcBiomeAuthoredSpeciesAssetBinding
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Biome")
	FString SpeciesKey;

	UPROPERTY(EditAnywhere, Category = "Biome")
	bool bMeso = false;

	UPROPERTY(EditAnywhere, Category = "Biome")
	TSoftObjectPtr<UStaticMesh> Mesh;

	UPROPERTY(EditAnywhere, Category = "Biome")
	TSoftObjectPtr<UMaterialInterface> Material;
};

/**
 * Project-authored profile metadata for one resolver-authorized ADR 0030 biome slice.
 * Placement bytes remain Local-owned; this Base asset binds their stable species keys to
 * the exact cooked mesh/material objects admitted by the rendition bundle.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcBiomeProfileAsset final : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Biome")
	FString ProfileKey;

	UPROPERTY(EditAnywhere, Category = "Biome|Micro")
	TArray<FString> MicroSpeciesKeys;

	UPROPERTY(EditAnywhere, Category = "Biome|Micro")
	TSoftObjectPtr<UStaticMesh> MicroMesh;

	UPROPERTY(EditAnywhere, Category = "Biome|Micro")
	TSoftObjectPtr<UMaterialInterface> MicroMaterial;

	UPROPERTY(EditAnywhere, Category = "Biome|Meso")
	TArray<FString> MesoSpeciesKeys;

	UPROPERTY(EditAnywhere, Category = "Biome|Meso")
	TSoftObjectPtr<UStaticMesh> MesoMesh;

	UPROPERTY(EditAnywhere, Category = "Biome|Meso")
	TSoftObjectPtr<UMaterialInterface> MesoMaterial;

	/**
	 * Exhaustive species bindings for authored multi-family providers. Every species resolved
	 * by the provider must have one exact binding; the layer-wide fields remain compatibility
	 * anchors for the original temperate assets and are validated separately.
	 */
	UPROPERTY(EditAnywhere, Category = "Biome")
	TArray<FAcBiomeAuthoredSpeciesAssetBinding> AuthoredSpeciesBindings;

	UPROPERTY(EditAnywhere, Category = "Biome")
	FString LodPolicy = TEXT("p2-shipping");

	UPROPERTY(EditAnywhere, Category = "Biome")
	bool bCastShadow = false;
};
