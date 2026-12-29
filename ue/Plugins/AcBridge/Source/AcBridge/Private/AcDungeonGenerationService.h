#pragma once

#include "AcDungeonGeneratedCache.h"
#include "AcDungeonGenerationFamily.h"
#include "AcHoltburgDetailMesh.h"
#include "Containers/Map.h"
#include "HAL/PlatformTime.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "Util/AcPresentationAssetLoad.h"
#include "Containers/Set.h"
#include "Tasks/Task.h"

#include "AcDungeonGenerationService.generated.h"

namespace AcEnvCellBlock { struct FSource; }
class UAcWorldStreamer;
class UStaticMesh;
class UStaticMeshComponent;
struct FAcEnvCell;

/**
 * One parsed landblock, shared by the families that ask about it together: each parsed its own copy, 71 ms in the
 * frame a new landblock's first cell was dressed (#9650). Game thread; the workers only read what Take returned.
 */
class FAcDungeonBlockSource
{
public:
	/**
	 * Start reading the landblock on a worker, so that Take finds it read. The rooms are loaded some frames before the
	 * first is dressed; read only then, Al-Arqas held that frame up for 16 to 24 ms (#9328).
	 */
	void Prepare(const UAcWorldStreamer& Streamer, uint32 Word);
	/** Drop a prepared landblock. A worker still reading it finishes into nothing. */
	void Forget(uint32 Word) { Prepared.Remove(Word); Taken.Remove(Word); }
	void ForgetAll() { Prepared.Reset(); Taken.Reset(); }
	/**
	 * The landblock's cells, or null without a bin-backed export of it. A prepared landblock still being read is waited
	 * for, so its dressing never starts later than if it had been read here.
	 */
	TSharedPtr<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe> Take(const UAcWorldStreamer& Streamer, uint32 Word);
	/**
	 * Let go of the landblocks taken; jobs still reading one keep it alive. One stays while a family that has
	 * not started on it may still ask: one waits for its inputs, or for the family before it to finish the block.
	 */
	void Release(TFunctionRef<bool(uint32 Word)> HaveFamiliesStarted);
	/** Release, and forget the shape features. */
	void Reset();

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcDungeonBlockSourceTest;
#endif
	using FBlock = TSharedPtr<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>;
	/** What a server changed since the export. */
	struct FServerChanges
	{
		FServerChanges(const UAcWorldStreamer& Streamer, uint32 Word);
		TMap<uint32, TOptional<FAcEnvCell>> Rooms;
		TSet<uint32> Environments;
	};
	/**
	 * Any thread: read the landblock, with the rooms a server changed as they are now, and index it; null when the
	 * file does not read. A room whose Environment changed is left out: its exported shape is not the one drawn.
	 */
	static FBlock Read(const AcEnvCellBlock::FSource& Source, FServerChanges&& Changes,
		const TSharedRef<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe>& Features);

	/** The landblocks read or being read. */
	TMap<uint32, UE::Tasks::TTask<FBlock>> Prepared;
	/** Those a family has asked for. */
	TSet<uint32> Taken;
	/** Shape features for the family jobs, extracted once per shape and session (AcDungeonFeatures). */
	TSharedRef<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe> Features =
		MakeShared<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe>();
};

/** One built record's meshes, in its pieces' order; empty when it failed and the shell stays native. */
USTRUCT()
struct FAcDungeonBuiltRecord
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> Meshes;
};

/**
 * Run-time dungeon generation for one family (ADR 0055, #4449), owned by UAcDungeonDressing. A block
 * generates on a worker the first time it is asked for; its records' assets load
 * (asset admission), then each owner record's pieces build into meshes off the game thread and attach
 * to the cells that bind it. The portal hold waits for a block within a budget; a cell built while its
 * block still generates stays native and is dressed again once the block is ready (Defer / Redress).
 * A block no streamed cell has used for ReleaseDelaySeconds is released with its meshes (ReleaseUnused, #8590);
 * a later visit generates it again under the portal hold, as the first one did.
 * docs/dungeon-generation.md describes the service.
 */
UCLASS()
class UAcDungeonGenerationService final : public UObject
{
	GENERATED_BODY()

public:
	/** InBlocks is the dressing's, shared by all its families; without one this parses its own landblocks. */
	void Initialize(const UAcWorldStreamer& InStreamer, TUniquePtr<IAcDungeonGenerationFamily> InFamily,
		TSharedPtr<FAcDungeonBlockSource> InBlocks = nullptr);
	void Reset();
	/**
	 * Forget everything generated, and the fits it was generated from: another content slot's rooms go by the same
	 * numbers (#10210). Work in flight lands in the old epoch and is dropped.
	 */
	void ForgetGenerated();
	/**
	 * Authoring preview: ForgetGenerated, and reload the family's inputs. The caller rebuilds the streamed cells so
	 * they are dressed afresh.
	 */
	void Regenerate();
	/** The family's log name (its recipe's name, for a recipe family). */
	const TCHAR* GetFamilyName() const { return Family ? Family->GetLogName() : TEXT(""); }

	/** Whether the block's generation has started or finished, so its landblock is not read again. */
	bool HasStarted(uint32 Word) const { return !Cache || Cache->HasBlock(Word) || Generating.Contains(Word); }
	/** Whether a generated record binds the cell. */
	bool HasFit(uint32 FullCellId) const;
	/** Whether a cell this family dresses is all its own (IAcDungeonGenerationFamily::OwnsCell). */
	bool OwnsCell() const { return !Family || Family->OwnsCell(); }
	/** Game thread: dress a cell HasFit claims, through the family's rules. */
	void Dress(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId, const TMap<FName, int32>& Slots,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
	/** Game thread, each streamer tick: start the mesh builds whose assets have loaded. */
	void Maintain();
	/**
	 * Game thread, once or more a frame: turn built records into meshes on their cells, those nearest PlayerLocation
	 * first, for a few milliseconds a frame shared by every family. Under Al-Arqas 344 owners finished together and the
	 * arrival stuttered for 2.8 s (#9613). bCovered: a loading hold hides the world and waits for them.
	 */
	void FinishBuilt(const FVector& PlayerLocation, bool bCovered);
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

	/**
	 * Game thread: release each generated block none of StreamedBlocks (landblock words with a cell built, building
	 * or wanted) has held for ReleaseDelaySeconds: its records, their meshes and its asset requests. A block whose
	 * records are still building waits, and nothing is released while any block generates. Returns how many
	 * meshes were released.
	 */
	int32 ReleaseUnused(const TSet<uint32>& StreamedBlocks, double Now);
	static constexpr double ReleaseDelaySeconds = 10.0;

	/** For the family's Dress: a generated record, or null. */
	const FJsonObject* FindRecord(int32 Record) const;
	/** For the family's Dress: the records dressed beside the cell's own. */
	TArray<int32> ExtraRecords(uint32 FullCellId) const;
	/** For the family's Dress: attach the record's pieces to Shell, now if built, else once they are. */
	void Request(UStaticMeshComponent& Shell, int32 Record);

private:
	friend class FAcDungeonSettledPastBudgetTest;
	friend class FAcDungeonReleaseUnusedTest;
	friend class FAcDungeonFinishNearestTest;
	friend class FAcDungeonTestLandblock;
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
	/** A record whose workers are done, waiting for its turn on the game thread. */
	struct FFinished
	{
		int32 Record = INDEX_NONE;
		TArray<AcHoltburgDetailMesh::FRenderData> Data;
		double QueuedSeconds = FPlatformTime::Seconds();
	};
	/**
	 * The hold's budget for the dressing. The bridge's load-complete fail-safe (30 s,
	 * bridge/src/loadcomplete_hook.cpp FAILSAFE_MS) runs from the client's ack, which never precedes
	 * the hold, so the hold lasts at least 30 s; this leaves the fixed cosmetic exit (~2 s) its time.
	 */
	static constexpr double MaxReadyWaitSeconds = 25.0;
	bool IsBuilt(uint32 Word) const;
	/** Generate one block on a worker through the family's job, once per block until it is released. */
	void Generate(uint32 Word);
	void FinishGeneration(uint32 Word, AcDungeonGeneration::FGeneratedBlock&& Block, uint32 Epoch);
	/** Dress the block's deferred cells once it is ready, whether or not it generated anything. */
	void RedressDeferred(uint32 Word);
	/** Log each generated block whose owners have all finished building, once. */
	void AnnounceReady();
	void Begin(int32 Record);
	/** How far the nearest shell waiting for the record is from the player, squared; the largest number when none waits. */
	double GetDistanceSquared(int32 Record) const;
	/** Finish the nearest record, and more until the deadline (FPlatformTime::Seconds) passes. */
	void FinishUntil(double Deadline);
	void Finish(int32 Record, TArray<AcHoltburgDetailMesh::FRenderData>&& Data);
	void Attach(UStaticMeshComponent& Shell, int32 Record);

	TUniquePtr<IAcDungeonGenerationFamily> Family;
	/** Thread-safe reads of levels; shared with the mesh workers so Reset never frees what they read. */
	TSharedPtr<FAcDungeonGeneratedCache, ESPMode::ThreadSafe> Cache;
	TSharedPtr<FAcDungeonBlockSource> Blocks;
	TMap<int32, FPending> Pending;
	TArray<FFinished> Finished;
	/** Where the player was when the streamer last asked (FinishBuilt). */
	FVector Player{FVector::ZeroVector};
	TSet<uint32> Generating;
	/** Blocks asked for before the family's inputs settled; Maintain starts them. */
	TSet<uint32> AwaitingFamily;
	/** Generated blocks with owner records whose readiness is not logged yet. */
	TSet<uint32> Unannounced;
	/** When the hold first asked IsReady of a block not yet built; negative once its budget ran out. */
	TMap<uint32, double> ReadyWaits;
	TMap<uint32, TArray<FDeferred>> Deferred;
	/** Asset requests of the generated blocks, by block; owners build once they complete. */
	TMap<uint32, TUniquePtr<FAcPresentationAssetLoad>> GeneratedLoads;
	/** Generated blocks with records, by when a streamed cell (or the portal hold) last used them. */
	TMap<uint32, double> LastUsed;
	FRedress Redress;
	TWeakObjectPtr<const UAcWorldStreamer> Streamer;
	/** Built (or failed) records, by record index. */
	UPROPERTY(Transient) TMap<int32, FAcDungeonBuiltRecord> Built;
	uint32 Generation = 0;
};
