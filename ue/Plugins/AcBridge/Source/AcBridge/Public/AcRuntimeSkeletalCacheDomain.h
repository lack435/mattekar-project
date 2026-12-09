#pragma once

#include "AcDomain.h"
#include "AcRuntimeContentCacheDomain.h"
#include "Async/Future.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectPtr.h"

#include "AcRuntimeSkeletalCacheDomain.generated.h"

class FAcRuntimeContentArchive;
class UAcRuntimeSkeletalCacheProofCommandlet;
class UAcRuntimeAnimSequence;
class UMaterialInstanceDynamic;
class USkeletalMesh;
class USkeleton;
class UTexture2D;
struct FAcRuntimeSkeletalBoundsBasis;
struct FAcRuntimeSkeletalCompose;

// Per-Setup shared render assets: mesh geometry, skeleton, base section materials/textures, and the
// A2b-2b composition inputs. The assembler builds all of these from the Setup's RIG, not the motion,
// so they are IDENTICAL across every motion of a Setup (only the animation sequence differs). The
// cache therefore builds them ONCE per Setup and shares them across all the Setup's resident motion
// entries -- eliminating the per-motion texture/mesh duplication that dominated crowd memory.
// Reference-counted by the resident motion entries; the assets evict when RefCount reaches zero.
USTRUCT()
struct FAcRuntimeSkeletalSetupAssets
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> Mesh = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<USkeleton> Skeleton = nullptr;

	// The rig's section materials and their textures (A2b). The mesh's material array already roots
	// them, but retaining them explicitly -- as the static bound-mesh cache does -- lets the charge
	// count their UObject/GPU resource sizes, not just the decoded mip bytes.
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> Textures;

	// A2b-2b: composition inputs (material slots + palette index maps) for this rig, parallel to the
	// mesh material array. Plain CPU data (not reflected). Motion-independent, so shared per Setup.
	TSharedPtr<FAcRuntimeSkeletalCompose> Compose;

	// Per-bone boxes of the rig, kept so each motion admitted later can widen the shared mesh's
	// bounds to cover its poses (the vertices themselves are not retained).
	TSharedPtr<const FAcRuntimeSkeletalBoundsBasis> BoundsBasis;

	uint64 ChargeBytes = 0;
	uint32 RefCount = 0;
};

// Per-(Setup, Motion) resident entry: only the per-motion animation sequence. The mesh, skeleton,
// textures, materials, and compose live once in the shared FAcRuntimeSkeletalSetupAssets for SetupId,
// which this entry keeps alive via its reference (RefCount). LRU + pinning operate on these entries.
USTRUCT()
struct FAcRuntimeSkeletalResident
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeAnimSequence> Sequence = nullptr;

	uint32 SetupId = 0;
	uint64 ChargeBytes = 0;
	uint64 LastUse = 0;
	uint32 PinCount = 0;
};

/**
 * Editorless runtime-skeletal cache. Archive reads and skeletal assembly happen on bounded
 * worker tasks; transient UObject creation is serialized on the game thread. Resident
 * skeletal meshes, skeletons, and anim sequences are owned explicitly through UPROPERTY and
 * evicted by LRU. Keyed by (SetupId, MotionKey); reuses the generic stats and failure types
 * from the runtime-content cache.
 */
UCLASS()
class ACBRIDGE_API UAcRuntimeSkeletalCacheDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;

	/** Mount an immutable archive and reset all work/residency. Refuses while entries are pinned. */
	bool ConfigureArchive(const FString& ArchivePath, uint64 InBudgetBytes, FString& OutError);
	/** Synchronous membership: does the mounted archive carry a rig (Skeleton record) for this Setup?
	 *  Cheap index lookup (no payload read); used to route a character to the runtime path. */
	bool ContainsSkeletalRig(uint32 SetupId) const;
	/** Synchronous membership: does the mounted archive carry a motion (ACAN cycle) for this
	 *  (Setup, MotionKey)? Cheap index lookup; used to resolve a live anim_state to a baked motion
	 *  (A2c) before requesting the build, so a request is only ever queued for a motion that exists. */
	bool ContainsMotion(uint32 SetupId, uint32 MotionKey) const;
	/** The raw retail clips (0x03 animation ids) baked for this Setup, ascending; for review tools. */
	TArray<uint32> EnumerateRawClips(uint32 SetupId) const;
	/** Queue one bound skeletal mesh. Local-player demand may take the next preparation slot;
	 *  ordinary demand still gets every other slot while both are queued. Duplicates coalesce. */
	bool RequestBoundSkeletalMesh(uint32 SetupId, uint32 MotionKey = 0, bool bPrioritize = false);
	/**
	 * Find and touch a resident mesh, or return null. The pointer is non-owning and is only
	 * guaranteed through the current game-thread turn. Long-lived consumers must Acquire it.
	 */
	USkeletalMesh* FindBoundSkeletalMesh(uint32 SetupId, uint32 MotionKey = 0);
	/** Find and touch a resident sequence, or return null. Non-owning, current-turn only. */
	UAcRuntimeAnimSequence* FindBoundSkeletalSequence(uint32 SetupId, uint32 MotionKey = 0);
	/** A2b-2b: the resident rig's per-slot composition inputs (material slots + palette index maps),
	 *  parallel to the mesh material array, for applying live part-swap/override/palette deltas. Non-
	 *  owning, valid for the current game-thread turn; null when the (Setup, Motion) is not resident. */
	const FAcRuntimeSkeletalCompose* FindCompose(uint32 SetupId, uint32 MotionKey = 0) const;
	/** The setup's composition inputs while any of its motions is resident, whichever one: a fixture's
	 *  part GfxObjs and scales do not depend on the clip it plays. Non-owning, current turn only. */
	const FAcRuntimeSkeletalCompose* FindSetupCompose(uint32 SetupId, const USkeletalMesh* Mesh = nullptr) const;
	/** The per-bone boxes of the resident rig whose shared mesh is Mesh, or null (an imported or
	 *  evicted mesh). Cursor picking tests them at the live pose. Non-owning, current turn only. */
	const FAcRuntimeSkeletalBoundsBasis* FindBoundsBasis(const USkeletalMesh& Mesh) const;
	/**
	 * Return and pin a resident mesh atomically; pair every success with Release before
	 * reconfiguration. Domain teardown invalidates all pins and requires no later Release.
	 * The co-resident skeleton and sequence are pinned together as one entry.
	 */
	USkeletalMesh* AcquireBoundSkeletalMesh(uint32 SetupId, uint32 MotionKey = 0);
	bool ReleaseBoundSkeletalMesh(uint32 SetupId, uint32 MotionKey = 0);
	/** Return the terminal error for a failed key, if one has completed. */
	bool GetRequestError(uint32 SetupId, uint32 MotionKey, FString& OutError) const;
	bool GetRequestFailure(
		uint32 SetupId, uint32 MotionKey,
		EAcRuntimeContentRequestFailure& OutFailure, FString& OutError) const;
	/**
	 * Apply a hard resident budget. Fails without mutation if pinned charges exceed the request;
	 * otherwise evicts unpinned entries as needed and succeeds.
	 */
	bool SetBudgetBytes(uint64 InBudgetBytes);
	/** Drive queued work and bounded game-thread commits. Exposed for commandlet proof. */
	void Pump(float DeltaSeconds = 0.0f);
	FAcRuntimeContentCacheStats GetStats() const;
	const FString& GetLastError() const { check(IsInGameThread()); return LastError; }
	/** Bumped on every change to what is resident (a commit, an eviction, a Setup's shared assets
	 *  released, a reset). A consumer that recorded the revision alongside a Find result knows the
	 *  bound mesh and sequence for its key are still the same objects while it repeats. */
	uint64 GetResidentRevision() const { check(IsInGameThread()); return ResidentRevision; }

private:
	void ResetState();
	void CancelAndWait();
	/** Move queued requests to the preparation lanes and start lanes the pool has room for (#4507). */
	void StartQueuedWork();
	uint64 TakeNextRequest();
	void DrainCompletions();
	void RecordFailure(uint64 Key, const FString& Error, bool bBudgetFailure, bool bPinFailure);
	bool IsFailureCurrent(const FAcRuntimeContentFailureRecord& Failure) const;
	bool ExceedsAdmissionBudget(uint64 RequiredBytes, uint32 ReservedSetupId) const;
	bool CanMakeRoom(uint64 RequiredBytes, uint32 ReservedSetupId = 0) const;
	// On success, a reused Setup's reservation becomes the incoming motion's reference.
	bool MakeRoom(uint64 RequiredBytes, uint32 ReservedSetupId = 0);
	bool EvictLeastRecentlyUsed();
	void ReleaseSetupAssetsRef(uint32 SetupId);
	static uint64 MakeKey(uint32 SetupId, uint32 MotionKey);

	// Shared per-Setup render assets (mesh/skeleton/textures/materials/compose), reference-counted by
	// the resident motion entries below. Keyed by SetupId. UPROPERTY so the TObjectPtrs stay rooted.
	UPROPERTY(Transient)
	TMap<uint32, FAcRuntimeSkeletalSetupAssets> SetupAssets;

	UPROPERTY(Transient)
	TMap<uint64, FAcRuntimeSkeletalResident> Resident;

	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive;
	struct FAsyncState;
	TSharedPtr<FAsyncState, ESPMode::ThreadSafe> AsyncState;
	/** One preparation lane (#4507): prepares ready requests back to back on a worker until none is
	 *  ready, the pool cannot hold another, or the cache cancels; then returns. */
	static void RunPreparationLane(TSharedRef<class FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive,
		TSharedRef<FAsyncState, ESPMode::ThreadSafe> State, TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation,
		TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe> PreparedBudget);
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation;
	TSharedPtr<TAtomic<uint64>, ESPMode::ThreadSafe> PreparedBudget;
	TArray<TFuture<void>> WorkerTasks;
	TArray<uint64> RequestQueue;
	TSet<uint64> PriorityRequests;
	bool bLastRequestWasPriority = false;
	TSet<uint64> PendingKeys;
	// A setup evicted during motion-only preparation gets one full preparation retry.
	TSet<uint64> FullPreparationKeys;
	TMap<uint64, FAcRuntimeContentFailureRecord> FailedRequests;
	TArray<FAcRuntimeContentFailureSlot> FailureRing;
	int32 NextFailureSlot = 0;
	uint64 FailureSequence = 0;
	uint64 BudgetGeneration = 0;
	uint64 PinGeneration = 0;
	uint64 BudgetBytes = 256ull * 1024ull * 1024ull;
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
	double MaximumCommitMilliseconds = 0.0;
	double MaximumDrainMilliseconds = 0.0;
	int32 MaximumQueuedCount = 0;
	int32 MaximumActiveTasks = 0;
	int32 MaximumPreparedCount = 0;
	int32 LastDrainRequestCount = 0;
	bool bLastDrainComplete = false;
	FString LastError;
	bool bShuttingDown = false;
	/** The bridge's loading hold (#4480): while it covers the world, the per-tick commit slice follows the
	 *  Frame Rate Limit like the other per-frame game-thread budgets. Null for a standalone owner. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcTeleportGate> TeleportGate = nullptr;
	/** This tick's commit-slice scale (AcHoldPacing; 1 outside a hold or for a standalone owner). */
	double CommitBudgetScale = 1.0;

	friend class UAcRuntimeSkeletalCacheProofCommandlet;
	friend class FAcRuntimeSkeletalAdmissionTest;
	friend class FAcRuntimeSkeletalActivePinsTest;
	friend class FAcDefaultAnimatedPlacementTest;
	friend class FAcRetainedPartComponentTest;
	friend class FAcEmptyPartSwapCompositionTest;
	friend class FAcPartTextureRemapCompositionTest;
	friend class FAcRuntimeSkeletalPreparationTest;
	friend class FAcRuntimeSkeletalObservedDemandTest;
};
