#pragma once

#include "Engine/DataAsset.h"
#include "AcRegionalSceneryData.generated.h"

class UStaticMesh;
class UMaterialInterface;
class UMaterialInstanceDynamic;

USTRUCT(BlueprintType)
struct FAcRegionalGrassMask
{
	GENERATED_BODY()
	// One byte per 1.5 m texel, west to east and south to north.
	UPROPERTY(EditAnywhere) TArray<uint8> Exclusion;
};

USTRUCT(BlueprintType)
struct FAcRegionalMeshGroup
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Mesh = nullptr;
	UPROPERTY(EditAnywhere) TArray<TObjectPtr<UMaterialInterface>> Materials;
	UPROPERTY(EditAnywhere) TArray<FTransform> Instances;
	UPROPERTY(EditAnywhere) int32 CullDistanceCm = 0;
	bool bCastShadow = true;
	bool bCastContactShadow = true;
	bool bRootedWind = false;
	bool bGrassFiber = false;
	bool bLowGroundCover = false;
	bool bPinnedToGround = false;
};

USTRUCT(BlueprintType)
struct FAcRegionalSceneryCell
{
	GENERATED_BODY()
	// Instance translations are relative to this absolute UE origin.
	UPROPERTY(EditAnywhere) FVector OriginCm = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) TArray<int32> Landblocks;
	UPROPERTY(EditAnywhere) TArray<FAcRegionalMeshGroup> Groups;
	// The material feathers the grade inside this cell's resident landscape.
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> LandscapeGrade = nullptr;
};

/** Baked regional dressing and the matching variants of the native terrain material. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcRegionalSceneryData final : public UDataAsset
{
	GENERATED_BODY()
	friend class UAcRegionalScenerySubsystem;
	friend class FAcCanyonStream;
	friend class FAcTundraStream;
	friend class FAcObsidianStream;
	friend class FAcWetlandStream;
	friend class FAcDesertCoastStream;
	friend class FAcBarrenMountainStream;
	friend class FAcGroundTestBlock;
	friend class FAcQuietGroundOwnerTest;
	friend class FAcRetiredGroundTexturesTest;
	UPROPERTY(Transient) TObjectPtr<class UTexture2D> MountainContext = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UTexture2D> MountainSurface = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UTexture2D>> CoastFields;
	UPROPERTY(Transient) TObjectPtr<class UTexture2D> WetlandBank = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UTexture2D> WetlandFloor = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UTexture2D> WetlandFlood = nullptr;
	FLinearColor WetlandPage = FLinearColor::Black;
	FLinearColor WetlandChartOrigin = FLinearColor::Black;
	UPROPERTY(Transient) TObjectPtr<class UTexture2D> TundraContactMask = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UTexture2D> TundraSlatePaint = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UTexture2D>> CanyonFields;
	FLinearColor CanyonFieldBounds = FLinearColor::Black;
	TSharedPtr<class FAcCanyonRelief> CanyonRelief;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> CanyonPlateMaterial = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> CanyonCliffMaterial = nullptr;
	UPROPERTY(EditAnywhere) TArray<FAcRegionalSceneryCell> Cells;
	UPROPERTY(EditAnywhere) TMap<int32, FAcRegionalGrassMask> GrassMasks;
	/** 64x64 interior alpha of MountainContext (BarrenMountains ground coverage, 3 m/texel). */
	UPROPERTY(Transient) TMap<int32, FAcRegionalGrassMask> MountainGroundMasks;
	UPROPERTY(EditAnywhere) TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInterface>> TerrainVariants;
	UPROPERTY(EditAnywhere) TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInterface>> TundraTerrainVariants;
	UPROPERTY(EditAnywhere) TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInterface>> MountainTerrainVariants;
	UPROPERTY(EditAnywhere) FVector MaterialOriginCm = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> DetailFrameMaterials;
};
