#pragma once

#include "Engine/DataAsset.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "UObject/ObjectPtr.h"
#include "AcOlthoiHiveStyle.generated.h"

class UStaticMesh;
class UMaterialInterface;

USTRUCT()
struct FAcOlthoiHivePiece
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FName Name = NAME_None;
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Mesh = nullptr;
	UPROPERTY(EditAnywhere) FTransform Transform = FTransform::Identity;
	UPROPERTY(EditAnywhere) bool bArchitecture = true;
	UPROPERTY(EditAnywhere) TMap<FName, float> Scalars;
	UPROPERTY(EditAnywhere) TMap<FName, FLinearColor> Vectors;
};

USTRUCT()
struct FAcOlthoiHiveLight
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) int32 Piece = INDEX_NONE;
	UPROPERTY(EditAnywhere) FVector Position = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) FVector Target = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) bool bSpot = false;
	UPROPERTY(EditAnywhere) FLinearColor Colour = FLinearColor::White;
	UPROPERTY(EditAnywhere) float Radius = 600.0f;
	UPROPERTY(EditAnywhere) float Strength = 1.0f;
	UPROPERTY(EditAnywhere) float Glow = 0.0f;
	UPROPERTY(EditAnywhere) int32 MotionIndex = INDEX_NONE;
	UPROPERTY(EditAnywhere) FVector Centre = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) FVector DonorCentre = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) FVector DriverOffset = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) float Scale = 1.0f;
};

USTRUCT()
struct FAcOlthoiHiveGroup
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FName Name = NAME_None;
	UPROPERTY(EditAnywhere) TArray<FAcOlthoiHivePiece> Pieces;
	UPROPERTY(EditAnywhere) TArray<FAcOlthoiHiveLight> Lights;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> NativeFloor = nullptr;
};

/** Saved original profile/finish data shared with the editor importer. No location selectors. */
UCLASS()
class ACBRIDGE_API UAcOlthoiHiveStyle final : public UDataAsset
{
	GENERATED_BODY()
public:
	const FAcOlthoiHiveGroup* FindGroup(FName Name) const;
	UMaterialInterface* FindHidden() const { return Hidden; }
	bool IsComplete() const;
private:
	friend class FAcOlthoiHiveImporter;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcOlthoiHiveSavedTest;
#endif
	UPROPERTY(EditAnywhere) TArray<FAcOlthoiHiveGroup> Groups;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> Hidden = nullptr;
};
