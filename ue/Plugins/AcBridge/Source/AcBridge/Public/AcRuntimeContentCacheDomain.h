#pragma once

#include "AcDomain.h"
#include "Async/Future.h"
#include "Containers/Map.h"
#include "Math/Transform.h"
#include "Templates/Atomic.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectPtr.h"

#include "AcRuntimeContentCacheDomain.generated.h"

class FAcRuntimeContentArchive;
class UAcRuntimeContentCacheProofCommandlet;
namespace AcRuntimeContentCachePrivate { struct FMeshRepPayload; }
class UMaterialInstanceDynamic;
class UStaticMesh;
class UTexture2D;
struct FAcRuntimeStaticMeshCompose;
struct FAcRuntimeMaterialBindingData;
struct FAcRuntimePaletteIndexMap;
struct FAcRuntimeDefaultPalette;

enum class EAcRuntimeContentRequestFailure : uint8
{
	None,
	BudgetPressure,
	Construction,
	Unsupported,
};

USTRUCT()
struct FAcRuntimeContentResidentMesh
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> Mesh = nullptr;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> Textures;

	// A2b-2b: per-section composition inputs (material bindings + palette index maps) parallel to the
	// mesh material slots, so a part-swap follower can be recolored to a live palette. Plain CPU data
	// (not reflected); moves and evicts with the resident. Null on a texture-only entry.
	TSharedPtr<FAcRuntimeStaticMeshCompose> Compose;

	uint64 ChargeBytes = 0;
	uint64 LastUse = 0;
	uint32 PinCount = 0;
	/** Until then a mesh nobody has pinned yet is not evicted for the budget's sake; its requester is on its way. */
	double UnclaimedUntilSeconds = 0.0;
};

struct FAcRuntimeContentCacheStats
{
	uint64 BudgetBytes = 0;
	uint64 ResidentBytes = 0;
	uint64 PreparedBytes = 0;
	uint64 MaximumResidentBytes = 0;
	uint64 MaximumPreparedBytes = 0;
	/** Peak preparation-pool reservation: one full prepared-budget allowance per item while a lane
	 *  prepares it, shrunk to the item's charge until its commit (#4507). Never above
	 *  MaximumConcurrentRequests x budget. A peak of reserved charge, not of every allocation. */
	uint64 MaximumPreparationPressureBytes = 0;
	uint64 Hits = 0;
	uint64 CoalescedRequests = 0;
	uint64 Misses = 0;
	uint64 Evictions = 0;
	uint64 Rejections = 0;
	uint64 RequestErrors = 0;
	uint64 LoadFailures = 0;
	uint64 Cancellations = 0;
	uint64 CancelDrainCount = 0;
	uint64 CommitCount = 0;
	double MaximumCommitMilliseconds = 0.0;
	double MaximumDrainMilliseconds = 0.0;
	int32 ResidentCount = 0;
	int32 QueuedCount = 0;
	int32 ActiveTasks = 0;
	int32 PreparedCount = 0;
	int32 MaximumQueuedCount = 0;
	int32 MaximumActiveTasks = 0;
	int32 MaximumPreparedCount = 0;
	int32 LastDrainRequestCount = 0;
	bool bLastDrainComplete = false;
	// Issue #1181: runtime distance-field / Lumen-card representations are built AFTER the mesh
	// commits and attached when they arrive. Attaches counts every attach (at commit when the
	// build beat the commit, or late onto a live mesh); LateAttaches is the subset that had to
	// recreate render state; Dropped is a build whose mesh was gone (evicted, rejected,
	// cancelled, or the cache reset) or that no longer fit the resident budget by the time it
	// arrived -- the disk cache keeps the work. A cancelled build that produced nothing is
	// not a drop.
	uint64 MeshRepAttaches = 0;
	uint64 MeshRepLateAttaches = 0;
	uint64 MeshRepDropped = 0;
	/** Builds in flight on the representation pool. */
	int32 MeshRepInFlightCount = 0;
	/** Finished builds waiting for their mesh to commit. */
	int32 MeshRepHeldCount = 0;
};

/**
 * How a bound mesh's distance field and Lumen cards are built when the mesh is an open,
 * single-sided sheet the player stands inside of (AcRuntimeContentCacheMeshRep.h). Cm = 0 is
 * the corpus default: the thin as-if-two-sided field and single box cards. An EnvCell shell is a
 * one-sided slab in front of its faces with cards from the reversed winding (the room side); a
 * building exterior, seen from the street and as the room's roof, is a thin centred slab with
 * cards from both windings.
 */
/** One of a building's rooms: an EnvCell shape and its frame in the building shell's mesh space. */
struct FAcShellRoom
{
	uint32 ShapeKey = 0;
	FTransform3f CellToShell = FTransform3f::Identity;
};

struct FAcMeshRepSolidShell
{
	float Cm = 0.0f;
	bool bCentred = false;
	bool bCardsBothSides = false;
	/** With bCardsBothSides: the building's rooms, which decide where its room-side cards are
	 *  seen, and the EnvCell archive their shapes are read from (#4095). */
	TArray<FAcShellRoom> Rooms;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> RoomArchive;
	/** The building's rooms could not be read: card its whole room side. */
	bool bRoomsUnknown = false;
};

struct FAcRuntimeContentFailureRecord
{
	FString Error;
	uint64 Sequence = 0;
	uint64 BudgetGeneration = 0;
	uint64 PinGeneration = 0;
	bool bBudgetFailure = false;
	bool bPinFailure = false;
	EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::Construction;
};

struct FAcRuntimeContentFailureSlot
{
	uint64 Key = 0;
	uint64 Sequence = 0;
};

/**
 * One queued cache request. Bound meshes and standalone textures share the same worker/commit
 * pipeline, LRU/budget accounting, failure ring, and drain; the flag only selects which worker
 * prepare runs and the commit shape (a texture-only entry has a null Mesh and a single Texture).
 */
struct FAcRuntimeContentRequest
{
	uint64 Key = 0;
	bool bTextureOnly = false;
	bool bTextureForUI = true;
};

/**
 * Editorless runtime-content cache. Archive reads and payload decoding happen on bounded
 * worker tasks; transient UObject creation is serialized on the game thread. Resident
 * meshes, MIDs, and textures are owned explicitly through UPROPERTY and evicted by LRU.
 */
UCLASS()
class ACBRIDGE_API UAcRuntimeContentCacheDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	/** Bridge-independent initializer for a game-instance-scoped owner (e.g. the pre-world art
	 *  subsystem) that drives Pump() itself instead of the bridge provider prefix. */
	void InitializeStandalone();

	/** Mount an immutable archive and reset all work/residency. Refuses while entries are pinned. */
	bool ConfigureArchive(const FString& ArchivePath, uint64 InBudgetBytes, FString& OutError,
		bool bInUseFullPrecisionMeshUVs = false);
	/** Mount several archives as one: a key resolves to the earliest archive that carries it. */
	bool ConfigureLayeredArchive(const TArray<FString>& ArchivePaths, uint64 InBudgetBytes, FString& OutError,
		bool bInUseFullPrecisionMeshUVs = false);
	/** Queue one bound static mesh. Duplicate queued/resident requests are coalesced. */
	bool RequestBoundStaticMesh(uint32 SourceId, uint32 Variant = 0);
	/** Cheap archive-index probe (binary search, no payload load): does the corpus carry a static-mesh
	 *  record for this (SourceId, Variant)? Lets the resolver fall back to the canonical Variant-0 mesh
	 *  for a placement a setup does not carry (issue #1515) instead of requesting an absent variant. */
	bool ContainsBoundStaticMesh(uint32 SourceId, uint32 Variant) const;
	/** The mounted archive (null when none). Its reads are thread-safe. */
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> GetArchive() const { return Archive; }
	/** True when the corpus carries an explicit unsupported record for this static mesh whose reason
	 *  is NoDrawableTriangles: the source is empty by design (retail draws nothing), as opposed to
	 *  missing, malformed or failed art. False with no archive mounted. */
	bool IsStaticMeshEmptyByDesign(uint32 SourceId, uint32 Variant) const;
	/**
	 * Find and touch a resident mesh, or return null. The pointer is non-owning and is only
	 * guaranteed through the current game-thread turn. Long-lived consumers must Acquire it.
	 */
	UStaticMesh* FindBoundStaticMesh(uint32 SourceId, uint32 Variant = 0);
	/** A2b-2b: the resident bound mesh's per-section composition inputs (material bindings + palette
	 *  index maps), parallel to the mesh material slots, for recoloring a part-swap follower to a live
	 *  palette. Non-owning, current-turn only; null when not resident or a texture-only entry. */
	const FAcRuntimeStaticMeshCompose* FindBoundStaticMeshCompose(uint32 SourceId, uint32 Variant = 0) const;
	/**
	 * The resident bound mesh's primary (first textured section) texture, or null. Particles render
	 * a mesh through the M_AcParticle MID rather than the bound section materials, so they take the
	 * raw section texture from here and discard the constructed surface MIDs. For the common
	 * single-section particle mesh this is the sole texture; the exact multi-section representative
	 * (the GfxObj's first surface) is a deferred refinement. Non-owning; touches LRU like Find.
	 */
	UTexture2D* FindBoundStaticMeshPrimaryTexture(uint32 SourceId, uint32 Variant = 0);
	/** Copy a resident material slot's authored binding and its exact texture variant. */
	bool FindBoundStaticMeshSurface(uint32 SourceId, int32 Slot,
		FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture, uint32 Variant = 0);
	/**
	 * Return and pin a resident mesh atomically; pair every success with Release before
	 * reconfiguration. Domain teardown invalidates all pins and requires no later Release.
	 */
	UStaticMesh* AcquireBoundStaticMesh(uint32 SourceId, uint32 Variant = 0);
	bool ReleaseBoundStaticMesh(uint32 SourceId, uint32 Variant = 0);
	/**
	 * Queue one standalone runtime texture (a UI icon and the like). Unlike a bound mesh's texture
	 * dependency, this has no ACMB/ACSM closure -- the resident entry holds only the built UTexture2D.
	 * Duplicate queued/resident requests are coalesced exactly like the mesh request.
	 */
	bool RequestRuntimeTexture(uint32 SourceId, uint32 Variant = 0, bool bForUI = true);
	/** A request for this key is queued, building or waiting to commit, so its texture may still land. */
	bool IsRequestPending(uint32 SourceId, uint32 Variant = 0) const;
	/**
	 * Find and touch a resident standalone texture, or return null. Non-owning and only guaranteed
	 * through the current game-thread turn; long-lived consumers must Acquire it.
	 */
	UTexture2D* FindRuntimeTexture(uint32 SourceId, uint32 Variant = 0);
	/**
	 * A2b-2b dyed clothing: the per-pixel palette index map for a texture-map override target
	 * (0x05 new_tex), read + decoded directly from the mounted corpus, or null. Unlike a rig/mesh
	 * section's index map (retained on a resident mesh), this is independent of whether the override
	 * texture UObject is resident -- a dyed section recolors off the OVERRIDE texture's indices, and
	 * the recolor builds its own transient texture, so the raw indices are all that is needed. Decoded
	 * maps are cached (bounded, cleared on reconfiguration). The pointer is non-owning and guaranteed
	 * only through the current game-thread turn. Null when the corpus carries no such record.
	 */
	const FAcRuntimePaletteIndexMap* FindRuntimePaletteIndexMap(uint32 SourceId, uint32 Variant = 0);
	/**
	 * The full default-palette ARGB ramp for a base Palette DID (0x04......), read + decoded directly
	 * from the mounted corpus, or null. Lets a texture-override rebuild a clipmap / inverted-alpha
	 * slot's alpha from the override's PaletteIndex buffer (the override's flat ACTX carries neither).
	 * Like FindRuntimePaletteIndexMap, this is archive-synchronous (no residency), bounded-cached, and
	 * cleared on reconfiguration; the pointer is non-owning and guaranteed only through this turn.
	 */
	const FAcRuntimeDefaultPalette* FindRuntimeDefaultPalette(uint32 BasePaletteId);
	/**
	 * Have a worker read what the two finds above would read for these textures (with each map's own default palette)
	 * and palettes, so a find does not wait for the disk on the game thread (#9434). True once all of them are in;
	 * false while any is still being read: ask again next frame. Zero ids are skipped.
	 */
	bool PreparePaletteRecords(TConstArrayView<uint32> Textures, TConstArrayView<uint32> Palettes = {});
	/**
	 * A3 in-world surface textures: build (once) and return the runtime MID for a bare 0x08 Surface
	 * DID from this domain's mounted corpus -- the ACMB MaterialBinding record plus its ACTX texture,
	 * decoded through FAcRuntimeMaterialBinding::CreateTransient. Lets ResolveSurfaceMIC texture an
	 * envcell wall/floor slot in a zero-cook build where the cooked /Game/AcAssets/Shared/Materials/
	 * surface_* MIC is absent. Like FindRuntimeDefaultPalette this is archive-synchronous (no residency
	 * queue), bounded-cached (the MID roots its own texture), and cleared on reconfiguration; a null
	 * value caches a checked-absent surface so a miss is not re-read. The pointer is non-owning and
	 * guaranteed only through this game-thread turn. Null when the corpus carries no such surface.
	 */
	UMaterialInstanceDynamic* FindRuntimeSurfaceMaterial(uint32 SurfaceId, bool bPreferStandardDetail = false,
		bool bRequireOriginalViewTexture = false);
	/**
	 * Return and pin a resident standalone texture atomically; pair every success with a Release
	 * before reconfiguration. Domain teardown invalidates all pins and requires no later Release.
	 */
	UTexture2D* AcquireRuntimeTexture(uint32 SourceId, uint32 Variant = 0);
	bool ReleaseRuntimeTexture(uint32 SourceId, uint32 Variant = 0);
	/** Return the terminal error for a failed key, if one has completed. */
	bool GetRequestError(uint32 SourceId, uint32 Variant, FString& OutError) const;
	bool GetRequestFailure(
		uint32 SourceId, uint32 Variant,
		EAcRuntimeContentRequestFailure& OutFailure, FString& OutError) const;
	/**
	 * True while a mesh asked for earlier may still arrive; false once its failure is final for now. Asks again
	 * when the request is gone without either: a refusal was lifted, or the mesh was evicted before it was pinned.
	 */
	bool AwaitBoundStaticMesh(
		uint32 SourceId, uint32 Variant,
		EAcRuntimeContentRequestFailure& OutFailure, FString& OutError);
	/** True while an archive is mounted and the cache is not shutting down. Ignores transient
	 *  queue capacity; callers use this only to distinguish a retryable refusal from route loss. */
	bool IsRequestRouteAvailable() const;
	/**
	 * Apply a hard resident budget. Fails without mutation if pinned charges exceed the request;
	 * otherwise evicts unpinned entries as needed and succeeds.
	 */
	bool SetBudgetBytes(uint64 InBudgetBytes);
	/**
	 * Let what is in use (pinned) pass the budget up to this many bytes, for a place that needs more models
	 * than the budget holds. What is not in use is still evicted down to the budget. 0: the budget is the limit.
	 */
	void SetInUseLimitBytes(uint64 InInUseLimitBytes);
	/**
	 * Status-only hibernation (#8437): cancel in-flight work, evict every unpinned resident entry
	 * and clear surface/palette caches while keeping the mounted archive, budget, and building
	 * shell configuration intact so refocus re-streams cleanly from the warm OS page cache.
	 * Returns the number of evicted resident entries.
	 */
	int32 FlushForHibernation();
	/** Drive queued work and bounded game-thread commits. Exposed for commandlet proof. */
	void Pump(float DeltaSeconds = 0.0f);
	FAcRuntimeContentCacheStats GetStats() const;
	/** Solid-shell policy for every mesh this cache builds representations for (the EnvCell shape
	 *  cache sets it); builds already in flight keep the policy they started with. */
	void SetMeshRepSolidShell(const FAcMeshRepSolidShell& Shell) { check(IsInGameThread()); MeshRepSolidShell = Shell; }
	const FAcMeshRepSolidShell& GetMeshRepSolidShell() const { check(IsInGameThread()); return MeshRepSolidShell; }
	/** Mark a landblock building before its first mesh request. Buildings omit retail's untextured
	 *  helper surfaces and use this solid-shell policy; ordinary props keep their solid colours.
	 *  Later marks apply to the next build of that source only. */
	void AddBuildingSource(uint32 SourceId, const FAcMeshRepSolidShell& Shell);
	bool HasBuildingSource(uint32 SourceId) const { check(IsInGameThread()); return BuildingSources.Contains(SourceId); }
	/** Each source's own local lights, in its mesh's space, before the first mesh request (#10022). */
	void SetFixtureLights(TMap<uint32, TArray<FVector3f>>&& Lights) { check(IsInGameThread()); FixtureLights = MoveTemp(Lights); }
	const FString& GetLastError() const { check(IsInGameThread()); return LastError; }
	/** Bumped whenever a Find result could change: a commit, an eviction or release, a reset, and a
	 *  budget change (which un-currents budget/pin failures so a refused request becomes retriable).
	 *  A consumer whose composition came back incomplete waits for this to move before retrying,
	 *  instead of re-requesting every tick (issue #1269). */
	uint64 GetResidentRevision() const { check(IsInGameThread()); return ResidentRevision; }

private:
	bool EnqueueRequest(uint32 SourceId, uint32 Variant, bool bTextureOnly, bool bTextureForUI = true);
	void ResetState();
	void CancelAndWait();
	/** Move queued requests to the preparation lanes and start lanes the pool has room for (#4507). */
	void StartQueuedWork();
	void DrainCompletions();
	/** Issue #1181: attach finished distance fields / Lumen cards to their resident meshes
	 *  (AcRuntimeContentCacheMeshRep.cpp). The two helpers below are its window onto the
	 *  async state, which is private to AcRuntimeContentCacheDomain.cpp. */
	void DrainMeshRepresentations();
	TUniquePtr<AcRuntimeContentCachePrivate::FMeshRepPayload> DequeueCompletedMeshRep();
	void HoldMeshRep(TUniquePtr<AcRuntimeContentCachePrivate::FMeshRepPayload> Payload);
	void RecordFailure(uint64 Key, const FString& Error, bool bBudgetFailure, bool bPinFailure,
		EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::Construction);
	bool IsFailureCurrent(const FAcRuntimeContentFailureRecord& Failure) const;
	bool CanMakeRoom(uint64 RequiredBytes) const;
	bool MakeRoom(uint64 RequiredBytes);
	bool EvictLeastRecentlyUsed(bool bSpareUnclaimed = false);
	uint64 GetLimitBytes() const { return FMath::Max(BudgetBytes, InUseLimitBytes); }
	static uint64 MakeKey(uint32 SourceId, uint32 Variant);

	UPROPERTY(Transient)
	TMap<uint64, FAcRuntimeContentResidentMesh> Resident;

	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive;
	// A2b-2b: decoded override-texture palette index maps, cached to avoid re-reading the ACPI from the
	// archive on every recompose. Keyed like the resident map (SourceId<<32|Variant); a null value marks
	// a checked-absent record. Bounded and cleared wholesale on overflow / reconfiguration.
	TMap<uint64, TSharedPtr<FAcRuntimePaletteIndexMap>> OverrideIndexMapCache;
	// A2b-2b clipmap/inverted-alpha overrides: decoded default-palette ramps, cached like the index
	// maps above. Keyed by base Palette DID (0x04......); a null value marks a checked-absent record.
	TMap<uint32, TSharedPtr<FAcRuntimeDefaultPalette>> DefaultPaletteCache;
	/** A PreparePaletteRecords read, running or not yet taken. Its task owns all it touches, so it can be dropped. */
	struct FPaletteRead;
	TArray<TSharedPtr<FPaletteRead>> PaletteReads;
	void TakeFinishedPaletteReads();
	/** IsStaticMeshEmptyByDesign's answers: a character asks for each removed part whenever it recomposes (#9434). */
	mutable TMap<uint64, bool> EmptyByDesignCache;
	// In-world surface MIDs keyed by the Surface DID and requested detail. The MID
	// roots its own transient texture, so this map is the only owner; a null value marks a
	// checked-absent surface. Bounded and cleared wholesale on overflow / reconfiguration.
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<UMaterialInstanceDynamic>> SurfaceMaterialCache;
	struct FAsyncState;
	TSharedPtr<FAsyncState, ESPMode::ThreadSafe> AsyncState;
	/** One preparation lane (#4507): prepares ready requests back to back on a worker until none is
	 *  ready, the pool cannot hold another, or the cache cancels; then returns. */
	static void RunPreparationLane(TSharedRef<class FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive,
		TSharedRef<FAsyncState, ESPMode::ThreadSafe> State, TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation,
		TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe> PreparedBudget, bool bBuildMeshRepresentations = true);
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation;
	TSharedPtr<TAtomic<uint64>, ESPMode::ThreadSafe> PreparedBudget;
	TArray<TFuture<void>> WorkerTasks;
	TArray<FAcRuntimeContentRequest> RequestQueue;
	TSet<uint64> PendingKeys;
	TMap<uint64, FAcRuntimeContentFailureRecord> FailedRequests;
	TArray<FAcRuntimeContentFailureSlot> FailureRing;
	int32 NextFailureSlot = 0;
	uint64 FailureSequence = 0;
	uint64 BudgetGeneration = 0;
	uint64 PinGeneration = 0;
	uint64 BudgetBytes = 256ull * 1024ull * 1024ull;
	uint64 InUseLimitBytes = 0;
	uint64 ResidentBytes = 0;
	uint64 MaximumResidentBytes = 0;
	uint64 MaximumPreparedBytes = 0;
	uint64 MaximumPreparationPressureBytes = 0;
	uint64 UseSerial = 0;
	uint64 ResidentRevision = 1;
	uint64 Hits = 0;
	uint64 CoalescedRequests = 0;
	uint64 Misses = 0;
	uint64 Evictions = 0;
	uint64 Rejections = 0;
	uint64 RequestErrors = 0;
	uint64 LoadFailures = 0;
	uint64 Cancellations = 0;
	uint64 CancelDrainCount = 0;
	uint64 CommitCount = 0;
	uint64 MeshRepAttaches = 0;
	uint64 MeshRepLateAttaches = 0;
	uint64 MeshRepDropped = 0;
	// Built representations that finished after their cache cancelled them (#5679): the builds are
	// detached, so they count themselves here, which outlives any one async state.
	TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe> LateMeshRepDropped =
		MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(0);
	FAcMeshRepSolidShell MeshRepSolidShell;
	TMap<uint32, FAcMeshRepSolidShell> BuildingSources;
	TMap<uint32, TArray<FVector3f>> FixtureLights;
	double MaximumCommitMilliseconds = 0.0;
	double MaximumDrainMilliseconds = 0.0;
	int32 MaximumQueuedCount = 0;
	int32 MaximumActiveTasks = 0;
	int32 MaximumPreparedCount = 0;
	int32 LastDrainRequestCount = 0;
	bool bLastDrainComplete = false;
	FString LastError;
	bool bShuttingDown = false;
	bool bUseFullPrecisionMeshUVs = false;
	/** The bridge's loading hold (#4480): while it covers the world, the per-tick commit slice follows the
	 *  Frame Rate Limit like the other per-frame game-thread budgets. Null for a standalone owner. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcTeleportGate> TeleportGate = nullptr;
	/** This tick's commit-slice scale (AcHoldPacing; 1 outside a hold or for a standalone owner). */
	double CommitBudgetScale = 1.0;
	/** CommitCount at the last ac.domains.Profile line, for the per-tick commit count. */
	uint64 ProfileCommitCount = 0;

	friend class UAcRuntimeContentCacheProofCommandlet;
	friend class FAcPartTextureRemapCompositionTest;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcBiomeRuntimeSpeciesLifecycleTest;
	/** The lifecycle fixture exercises real decoding and commit without scheduling unrelated mesh reps. */
	bool bPrepareInlineForTesting = false;
	friend class FAcRuntimeContentPipelineDropTest;
	friend class FAcRuntimeContentInUseLimitTest;
	/** Runs on the worker while it holds an item's prepared uploads, with the cache's cancellation flag. */
	TFunction<void(const TAtomic<bool>&)> HoldUploadsForTesting;
#endif
};
