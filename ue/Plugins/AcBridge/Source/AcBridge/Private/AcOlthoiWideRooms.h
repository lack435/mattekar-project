#pragma once

#include "AcDungeonGenerationFamily.h"
#include "AcOlthoiWideRoomGenerator.h"
#include "AcOlthoiWideRoomRecipe.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"

/**
 * The wide Olthoi hive rooms (ADR 0055, #4432), the first family of the shared dungeon generation service
 * (UAcDungeonGenerationService). Generation is AcOlthoiWideRoomGenerator over the ACOR recipe payload;
 * dressing gives an existing hive module precedence over a general gallery fit, and dresses a gallery's
 * route records only where the hive kit did not already carry a connected network.
 */
class FAcOlthoiWideRoomFamily final : public IAcDungeonGenerationFamily
{
public:
	/** Reads the recipe payload; without it every block stays native. */
	FAcOlthoiWideRoomFamily();

	const TCHAR* GetLogName() const override { return TEXT("OlthoiWideRoom"); }
	/** The recipe payload is read in the constructor. */
	bool HasSettled() override { return true; }
	bool OwnsCell() const override { return true; }
	FJob MakeJob(const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>& Block) override;
	void Dress(UAcDungeonGenerationService& Service, UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId,
		int32 Record, const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell) override;
	FName GetPieceTag() const override;
	FName GetBindingTag(const FJsonObject& Record, int32 Index) const override;
	void OnAttached(UStaticMeshComponent& Shell, const FJsonObject& Record, const TArray<UStaticMeshComponent*>& Pieces) override;
	void Reset() override;
	void Reload() override;

private:
	/** Read the recipe payload and start an empty session. */
	void Load();
	bool NeedsRoutes(const FJsonObject& Record, uint32 FullCellId, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);

	TSharedPtr<FAcOlthoiWideRoomRecipe, ESPMode::ThreadSafe> Recipe;
	TSharedPtr<AcOlthoiWideRoomGenerator::FGenerationCache, ESPMode::ThreadSafe> Session;
	/** By room (the first route host's full id): whether its gallery needs the route dressing. */
	TMap<uint32, bool> RoomsNeedingRoutes;
};
