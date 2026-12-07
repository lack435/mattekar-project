#pragma once

#include "AcDungeonGeneration.h"
#include "AcDungeonGenerationFamily.h"
#include "AcDungeonRecipe.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtr.h"

class FAcPresentationAssetLoad;
class UStaticMeshComponent;

/** The recipe operators over a block's shape features (#4449 phase 3); thread-safe, no UObjects. */
namespace AcDungeonRecipeGenerator
{
	using FSectionsPtr = TSharedPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>;

	/**
	 * One tile placement's records, one per member cell (in the placement's sorted member order), or null. The
	 * session keeps the records (every copy of the placement binds the same ones, so their meshes build once) but
	 * not their geometry: the block that fitted them carries it to the service, which frees it once built.
	 */
	struct FPlacementFit
	{
		TArray<TSharedPtr<FJsonObject>> MemberRecords;
		TMap<const FJsonObject*, TWeakPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>> Sections;
	};

	/** Placement fits by native-input key, shared by every block of a session. */
	using FSession = AcDungeonGeneration::TSessionCache<FPlacementFit>;

	/** Whether any cell of the block wears a surface the recipe dresses. */
	bool HasSeed(const AcDungeonGeneration::FBlockSnapshot& Block, const FAcDungeonRecipeInputs& Recipe);

	/**
	 * One block's records. Cells sharing a tile placement (environment, position and orientation) are
	 * dressed together, since a wall or floor can span them: their wall bases merge in the placement's
	 * frame, the sweep lays courses along the styled ones, the floor donor is clipped to the styled level
	 * floors, and each generated triangle goes to the member cell whose floor it stands on, so every cell
	 * still streams its own share.
	 */
	AcDungeonGeneration::FGeneratedBlock GenerateBlock(const AcDungeonGeneration::FBlockSnapshot& Block,
		const FAcDungeonRecipeInputs& Recipe, FSession* Session = nullptr);
}

/**
 * A data-driven dungeon family (ADR 0055, #4449 phase 3): a UAcDungeonRecipe asset run through the
 * generic operators. It dresses alongside the existing kits (OwnsCell is false); DressCell drops the
 * older foundation sweep and region floor where it claims a cell.
 */
class FAcDungeonRecipeFamily final : public IAcDungeonGenerationFamily
{
public:
	explicit FAcDungeonRecipeFamily(const FSoftObjectPath& InRecipe);
	~FAcDungeonRecipeFamily() override;

	const TCHAR* GetLogName() const override { return *LogName; }
	bool HasSettled() override;
	bool OwnsCell() const override { return false; }
	FJob MakeJob(const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>& Block) override;
	void Dress(UAcDungeonGenerationService& Service, UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId,
		int32 Record, const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell) override;
	FName GetPieceTag() const override;
	FName GetBindingTag(const FJsonObject& Record, int32 Index) const override;
	void OnAttached(UStaticMeshComponent& Shell, const FJsonObject& Record, const TArray<UStaticMeshComponent*>& Pieces) override;
	void Reset() override;
	void Reload() override;

private:
	/** The record's floor slots (backing_slots) take the recipe's backing finish on Shell. */
	void ApplyBacking(UStaticMeshComponent& Shell, const FJsonObject& Record, const TMap<FName, int32>& Slots) const;

	FSoftObjectPath RecipePath;
	/** The asset's name without its DA_ prefix, for example AcademyCorridors. */
	FString LogName;
	TUniquePtr<FAcPresentationAssetLoad> RecipeLoad;
	TUniquePtr<FAcPresentationAssetLoad> ArtLoad;
	bool bSettled = false;
	TSharedPtr<const FAcDungeonRecipeInputs, ESPMode::ThreadSafe> Inputs;
	TSharedPtr<AcDungeonRecipeGenerator::FSession, ESPMode::ThreadSafe> Session;
	/** Each dressed shell's material slots (slot name -> surface index), for the floor backing once its pieces attach. */
	TMap<TWeakObjectPtr<UStaticMeshComponent>, TMap<FName, int32>> ShellSlots;
};
