#pragma once

#include "Engine/DataAsset.h"
#include "AcTombRoomKit.generated.h"

class UMaterialInterface;
class UMaterialParameterCollection;
class UNiagaraSystem;
class UStaticMesh;
class UStaticMeshComponent;
class UAcAssetLibrary;
class UAcEffectsDomain;
struct FAcEnvCell;

USTRUCT()
struct FAcTombWallBorders
{
	GENERATED_BODY()

	// Authored vertical cut sections: header <BbbBfI>, rows <7f4B4b>.
	UPROPERTY(EditAnywhere) TArray<uint8> Samples;
};

USTRUCT(BlueprintType)
struct FAcTombPiece
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Mesh = nullptr;
	// Continues the entry-wall cut of an adjoining quarter-turned copy of this corner.
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> CornerContinuation = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> Finish = nullptr;
	UPROPERTY(EditAnywhere) TArray<FVector> DustSites;
	UPROPERTY(EditAnywhere) bool bRoomFrame = false;
	// Offset in the cell frame, before the reveal turns to its portal.
	UPROPERTY(EditAnywhere) FTransform CellOffset = FTransform::Identity;
};

USTRUCT(BlueprintType)
struct FAcTombPassageRecipe
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) TArray<TObjectPtr<UMaterialInterface>> Finishes;
	UPROPERTY(EditAnywhere) TArray<FAcTombPiece> Pieces;
	UPROPERTY(EditAnywhere) FTransform ArtFrame = FTransform::Identity;
	UPROPERTY(EditAnywhere) TArray<FTransform> OilLamps;
};

USTRUCT(BlueprintType)
struct FAcTombCell
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) uint32 Shape = 0;
	UPROPERTY(EditAnywhere) TArray<uint32> Surfaces;
	UPROPERTY(EditAnywhere) TArray<TObjectPtr<UMaterialInterface>> Finishes;
	UPROPERTY(EditAnywhere) TArray<FAcTombPiece> Pieces;
	UPROPERTY(EditAnywhere) TArray<FTransform> TorchMounts;
	UPROPERTY(EditAnywhere) bool bEntryChandelier = false;
};

/** The surveyed fits in the two Tomb bookmarks. Hard references bring a complete kit in with one async request. */
UCLASS(BlueprintType)
class UAcTombRoomKit final : public UDataAsset
{
	GENERATED_BODY()

public:
	enum class EAttachResult : uint8
	{
		Unmatched,
		PendingMesh,
		Attached,
	};

	static constexpr uint32 SurveyLandblock = 0x01F3;
	static bool MayHaveStoryFit(const FAcEnvCell& Cell);
	static FSoftObjectPath AssetPath();
	static FSoftObjectPath PassagePath();
	static EAttachResult Attach(UStaticMeshComponent& Shell, uint32 CellId, const FAcEnvCell& Cell,
		const TMap<FName, int32>& Slots, UAcAssetLibrary* Assets, UAcEffectsDomain* Effects,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TFunctionRef<const FAcEnvCell*(uint16)> FindSurveyCell,
		FName PassageRole = NAME_None);
private:
	const FAcTombCell* FindStoryFit(const FAcEnvCell& Cell,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TFunctionRef<const FAcEnvCell*(uint16)> FindSurveyCell,
		const FAcEnvCell*& OutSource,
		bool* bOutHalfTurn = nullptr) const;
	UPROPERTY(EditAnywhere) TMap<int32, FAcTombCell> Cells;
	UPROPERTY(EditAnywhere) TMap<int64, FAcTombCell> LocalVariants;
	UPROPERTY(EditAnywhere) TMap<FName, FAcTombPassageRecipe> Passages;
	UPROPERTY(EditAnywhere) TMap<FName, FAcTombWallBorders> WallBorders;
	UPROPERTY(EditAnywhere) TObjectPtr<UNiagaraSystem> Dust = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> DustHaze = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> HazeSphere = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialParameterCollection> Weather = nullptr;
	// Hard references admit both lamp parts with the fitted room.
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> OilLamp = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> OilWicks = nullptr;
	UPROPERTY(EditAnywhere) TObjectPtr<UMaterialInterface> Hidden = nullptr;
};
