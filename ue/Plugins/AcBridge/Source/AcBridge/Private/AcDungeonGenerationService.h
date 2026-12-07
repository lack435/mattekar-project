#pragma once

#include "AcDungeonGeneratedCache.h"
#include "AcDungeonGenerationFamily.h"
#include "AcHoltburgDetailMesh.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcDungeonGenerationService.generated.h"

class UAcWorldStreamer;
class UStaticMesh;
class UStaticMeshComponent;
struct FAcEnvCell;

/**
 * Run-time dungeon generation for one family (ADR 0055, #4449), owned by UAcDungeonDressing. A block
 * generates on a worker the first time it is asked for, once per session; its records' assets load
 * (asset admission), then each owner record's pieces build into meshes off the game thread and attach
 * to the cells that bind it. The portal hold waits for a block within a budget; a cell built while its
 * block still generates stays native and is dressed again once the block is ready (Defer / Redress).
 * docs/dungeon-generation.md describes the service.
 */
UCLASS()
class UAcDungeonGenerationService final : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(const UAcWorldStreamer& InStreamer, TUniquePtr<IAcDungeonGenerationFamily> InFamily);
	void Reset();
	/**
	 * Authoring preview: forget everything generated and reload the family's inputs. Work in flight lands in
	 * the old epoch and is dropped; the caller rebuilds the streamed cells so they are dressed afresh.
	 */
	void Regenerate();
	/** The family's log name (its recipe's name, for a recipe family). */
	const TCHAR* GetFamilyName() const { return Family ? Family->GetLogName() : TEXT(""); }

	/** Whether a generated record binds the cell. */
	bool HasFit(uint32 FullCellId) const;
	/** Whether a cell this family dresses is all its own (IAcDungeonGenerationFamily::OwnsCell). */
	bool OwnsCell() const { return !Family || Family->OwnsCell(); }
	/** Game thread: dress a cell HasFit claims, through the family's rules. */
	void Dress(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId, const TMap<FName, int32>& Slots,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
	/** Game thread, each streamer tick: start the mesh builds whose assets have loaded. */
	void Maintain();
	/** Game thread, idempotent: start generating the block and building its records. */
	void Prefetch(uint32 Word);
	/**
	 * Whether the block's records are generated and built. The portal hold asks every frame; after
	 * MaxReadyWaitSeconds of asking it answers true so the reveal goes ahead and the cells dress late.
	 */
	bool IsReady(uint32 Word);
#if WITH_EDITOR
	/**
	 * Whether the block's dressing is final: generated, its records built, no cell built while it generated
	 * still waiting to be dressed again, and no built cell waiting on a record still building (an extra). Unlike IsReady it has no hold budget: past the budget IsReady answers true
	 * while deferred cells still draw native, and ac.DungeonCoverage reported those as settled native rows (#4757).
	 */
	bool IsSettled(uint32 Word) const;
#endif
	/** Whether the cell's block is still generating (starting it if it never was). */
	bool IsAwaiting(uint32 FullCellId);
	/**
	 * A cell built while its block generates stays native: keep its shell and dress it through Redress
	 * once the block is ready. False when the block is ready (dress it now).
	 */
	bool Defer(UStaticMeshComponent& Shell, uint32 FullCellId, const TMap<FName, int32>& Slots);
	using FRedress = TFunction<void(UStaticMeshComponent& Shell, uint32 FullCellId, const TMap<FName, int32>& Slots)>;
	void SetRedress(FRedress InRedress) { Redress = MoveTemp(InRedress); }

	/** For the family's Dress: a generated record, or null. */
	const FJsonObject* FindRecord(int32 Record) const;
	/** For the family's Dress: the records dressed beside the cell's own. */
	TArray<int32> ExtraRecords(uint32 FullCellId) const;
	/** For the family's Dress: attach the record's pieces to Shell, now if built, else once they are. */
	void Request(UStaticMeshComponent& Shell, int32 Record);

private:
	friend class FAcDungeonSettledPastBudgetTest;
	struct FDeferred
	{
		TWeakObjectPtr<UStaticMeshComponent> Shell;
		uint32 FullCellId = 0;
		TMap<FName, int32> Slots;
	};
	struct FPending
	{
		TArray<TWeakObjectPtr<UStaticMeshComponent>> Shells;
		bool bStarted = false;
	};
	/**
	 * The hold's budget for the dressing. The bridge's load-complete fail-safe (30 s,
	 * bridge/src/loadcomplete_hook.cpp FAILSAFE_MS) runs from the client's ack, which never precedes
	 * the hold, so the hold lasts at least 30 s; this leaves the fixed cosmetic exit (~2 s) its time.
	 */
	static constexpr double MaxReadyWaitSeconds = 25.0;
	bool IsBuilt(uint32 Word) const;
	/** Generate one block on a worker through the family's job, once per block and session. */
	void Generate(uint32 Word);
	void FinishGeneration(uint32 Word, AcDungeonGeneration::FGeneratedBlock&& Block, uint32 Epoch);
	/** Dress the block's deferred cells once it is ready, whether or not it generated anything. */
	void RedressDeferred(uint32 Word);
	/** Log each generated block whose owners have all finished building, once. */
	void AnnounceReady();
	void Begin(int32 Record);
	void Finish(int32 Record, TArray<AcHoltburgDetailMesh::FRenderData>&& Data, uint32 Epoch);
	void Attach(UStaticMeshComponent& Shell, int32 Record);

	TUniquePtr<IAcDungeonGenerationFamily> Family;
	/** Thread-safe reads of levels; shared with the mesh workers so Reset never frees what they read. */
	TSharedPtr<FAcDungeonGeneratedCache, ESPMode::ThreadSafe> Cache;
	/** Shape features for the family jobs, extracted once per shape and session (AcDungeonFeatures). */
	TSharedPtr<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe> FeatureCache;
	TMap<int32, FPending> Pending;
	TMap<int32, TArray<int32>> Built;
	TSet<uint32> Generating;
	/** Blocks asked for before the family's inputs settled; Maintain starts them. */
	TSet<uint32> AwaitingFamily;
	/** Generated blocks with owner records whose readiness is not logged yet. */
	TSet<uint32> Unannounced;
	/** When the hold first asked IsReady of a block not yet built; negative once its budget ran out. */
	TMap<uint32, double> ReadyWaits;
	TMap<uint32, TArray<FDeferred>> Deferred;
	/** Asset requests of the generated blocks; owners build once they complete. */
	TArray<TUniquePtr<FAcPresentationAssetLoad>> GeneratedLoads;
	FRedress Redress;
	TWeakObjectPtr<const UAcWorldStreamer> Streamer;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMesh>> Meshes;
	uint32 Generation = 0;
};
