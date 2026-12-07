#pragma once

#include "Engine/DataAsset.h"
#include "Math/Transform.h"
#include "UObject/ObjectPtr.h"
#include "AcSandEntranceKit.generated.h"

class UMaterialInterface;
class UStaticMesh;

USTRUCT(BlueprintType)
struct FAcSandEntranceRequest
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FVector Position = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) float Yaw = 0;
	UPROPERTY(EditAnywhere) float Size = 0;
	UPROPERTY(EditAnywhere) float Height = 0;
};

USTRUCT(BlueprintType)
struct FAcSandEntranceScatter
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Mesh = nullptr;
	UPROPERTY(EditAnywhere) TArray<FTransform> AuthoredPlacements;
	UPROPERTY(EditAnywhere) TArray<FAcSandEntranceRequest> NativeCandidates;
	UPROPERTY(EditAnywhere) float SupportWidth = 0;
	UPROPERTY(EditAnywhere) float SupportLength = 0;
	UPROPERTY(EditAnywhere) bool bRelief = false;
};

/** Original sand artwork and independent candidates; native fits remain runtime-only.
 * BlueprintType enables editor Python authoring; this asset exposes no gameplay methods. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcSandEntranceKit final : public UDataAsset
{
	GENERATED_BODY()
	friend class FAcSandEntrance;
	friend class FAcSandEntrancePresentationTest;
private:
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Bank = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> BankDetail = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> Rim = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> Sand = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> Ramp = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> Corridor = nullptr;
	UPROPERTY(EditAnywhere) TArray<FAcSandEntranceScatter> Scatter;
};
