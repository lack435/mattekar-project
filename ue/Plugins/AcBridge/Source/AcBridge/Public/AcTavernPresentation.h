#pragma once

#include "Engine/DataAsset.h"
#include "Math/Transform.h"
#include "UObject/ObjectPtr.h"
#include "AcTavernPresentation.generated.h"

class UMaterialInterface;
class UStaticMesh;

USTRUCT(BlueprintType)
struct FAcTavernSurface
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) int32 Slot = 0;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> Material = nullptr;
};

USTRUCT(BlueprintType)
struct FAcTavernPiece
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Mesh = nullptr;
	UPROPERTY(EditAnywhere) TArray<FTransform> Transforms;
	UPROPERTY(EditAnywhere) bool bCameraCollision = true;
	UPROPERTY(EditAnywhere) bool bCastShadow = true;
};

/** One source component owns its authored surfaces and additions. */
USTRUCT(BlueprintType)
struct FAcTavernPart
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) bool bExterior = false;
	// Interior bounds in the approved comparison frame, relative to the prefab.
	UPROPERTY(EditAnywhere) FVector Center = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) TArray<FAcTavernSurface> Surfaces;
	UPROPERTY(EditAnywhere) TArray<FAcTavernPiece> Pieces;
	// Local positions of the wall torches' light sources.
	UPROPERTY(EditAnywhere) TArray<FVector> TorchLocations;
};

/** Saved authored payload only; no source retail meshes or private paths. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcTavernPresentation final : public UDataAsset
{
	GENERATED_BODY()
public:
	const FAcTavernPart* FindPart(bool bExterior, const FVector& Center) const;
private:
	UPROPERTY(EditAnywhere) TArray<FAcTavernPart> Parts;
};
