#pragma once

#include "UObject/Object.h"
#include "Engine/StreamableManager.h"
#include "AcAssetLibrary.h" // UAcAssetLibrary, FAcRenditionStaticMeshPendingLoad
#include "AcContextualMeshResolver.generated.h"

class UAcAssetLibrary;
class UStaticMesh;
class IMattekarRenditionParticipant;
class FAcContextualMeshRenditionParticipant;
class FAcStaticMeshRenditionOwnerPolicyTest;

// Contextual-mesh runtime subsystem (extracted from the UAcAssetLibrary god-class). Owns the
// bundle-aware, rendition-selected cache for context-selected terrain (landblock) and EnvCell-shape
// (dungeon) static meshes, plus its residency machinery: the world streamer contributes an active
// contextual-residency key set per frame, this reconciles it and prunes the cache + runtime shape
// pins that left residency. It drives async bundle loads through its own StreamableManager and
// resolves runtime EnvCell meshes through the library's shared RuntimeEnvCellCache. The library owns
// one instance and its public Resolve*/residency methods are thin delegators, so the world streamer
// is untouched.
UCLASS()
class UAcContextualMeshResolver : public UObject
{
	GENERATED_BODY()

public:
	// Bind the owning library; called from UAcAssetLibrary::Initialize. The rendition context
	// (RenditionSubsystem, the shared RuntimeEnvCellCache) stays owned by the library and is read
	// live via Owner. Seeds ObservedContextualMeshCatalogEpoch from the library's
	// current catalog epoch (read through Owner, the service being a friend of the library) so a
	// stable startup epoch does not spuriously bump ContextualMeshGeneration on the first tick.
	void Initialize(UAcAssetLibrary& InOwner);

	// Drop all per-session contextual-mesh state, releasing runtime EnvCell shape pins first through
	// the library's RuntimeEnvCellCache (called from Deinitialize).
	void Reset();

	// Per-tick contextual-mesh maintenance (called from UAcAssetLibrary::TickDomain with the
	// subsystem's current catalog epoch): on a catalog-epoch change bumps the contextual generation
	// and drops the contextual failed-candidate set, then evicts stale pending loads. The caller
	// passes its running per-tick stale-eviction budget/count (shared with the setup-mesh loop) and
	// logs the combined total.
	void Tick(uint64 CatalogEpoch, uint64& ReleasedStaleLoads);

	// Public resolve + residency surface the library's same-named methods delegate to.
	UStaticMesh* ResolveLandblockMesh(uint32 LandblockWord, bool* bOutPending = nullptr);
	UStaticMesh* ResolveEnvCellMesh(uint32 ShapeKey, bool* bOutPending = nullptr);
	bool CanResolveLandblockMesh(uint32 LandblockWord) const;
	uint64 GetContextualMeshGeneration() const { return ContextualMeshGeneration; }
	void BeginContextualMeshResidencyFrame();
	void TouchLandblockMeshResidency(uint32 LandblockWord);
	void TouchEnvCellMeshResidency(uint32 ShapeKey);
	void EndContextualMeshResidencyFrame();
	void ClearContextualMeshResidency();
#if WITH_DEV_AUTOMATION_TESTS
	bool IsEnvCellRuntimeShapeFailed(uint32 ShapeKey) const
	{
		return FailedEnvCellRuntimeShapes.Contains(ShapeKey);
	}
#endif
	void RegisterContextualMeshRenditionParticipant();
	void UnregisterContextualMeshRenditionParticipant();

private:
	// The owning library, read live for the rendition context. A raw back-pointer
	// is safe: the library owns this resolver by UPROPERTY, so the two are collected together and the
	// library always outlives the resolver.
	UAcAssetLibrary* Owner = nullptr;

	friend class FAcContextualMeshRenditionParticipant;
	friend class FAcStaticMeshRenditionOwnerPolicyTest;

	UStaticMesh* ResolveContextualStaticMesh(
		uint8 Kind,
		uint32 Source,
		bool* bOutPending);
	bool BuildContextualMeshPlan(
		uint8 Kind,
		uint32 Source,
		uint8 RequestedRendition,
		int32 AttemptIndex,
		FSoftObjectPath& OutPrimaryPath,
		TArray<FSoftObjectPath>& OutBundlePaths,
		TArray<FString>& OutBundleExpectedClasses,
		TArray<bool>& OutBundleRequired,
		FString& OutCandidateIdentity,
		uint64& OutCatalogEpoch,
		bool& bOutCatalogCandidate);
	void RecordFailedContextualMeshCandidate(
		uint64 ResidentKey,
		const FString& CandidateIdentity,
		uint64 CatalogEpoch);
	void ReconcileContextualMeshResidency();

	/** Background loader for async contextual bundle resolution (ADR 0014 P2). Game-thread only (all
	 *  resolve calls come from the tick), so no locking is needed around it or the Pending maps. This
	 *  is the resolver's OWN streamer. */
	FStreamableManager StreamableManager;

	/** Bundle-aware context-selected terrain/EnvCell cache and its independent participant state. */
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<UStaticMesh>> ContextualMeshCache;
	TMap<uint64, FString> ContextualMeshCandidateIdentities;
	TMap<uint64, uint64> ContextualMeshCatalogEpochs;
	TMap<uint64, TSharedPtr<FStreamableHandle>> ContextualMeshHandles;
	TMap<uint64, FAcRenditionStaticMeshPendingLoad> ContextualMeshPending;
	TMap<uint64, TSet<FString>> FailedContextualMeshCandidateIdentities;
	TSet<uint64> ContextualMeshResidentKeys;
	TSet<uint64> TouchedContextualMeshResidentKeys;
	uint64 FailedContextualMeshCatalogEpoch = 0;
	/** Last catalog epoch observed for the CONTEXTUAL half of the tick. Seeded to the current epoch at
	 *  Initialize so a stable startup epoch does not spuriously bump ContextualMeshGeneration. */
	uint64 ObservedContextualMeshCatalogEpoch = 0;
	uint64 ContextualMeshGeneration = 1;
	TSharedPtr<IMattekarRenditionParticipant> ContextualMeshRenditionParticipant;

	/** Contextual resident key -> the envcell shapeKey whose runtime static mesh is pinned for it. */
	TMap<uint64, uint32> RuntimeEnvCellPins;
	/** EnvCell shapes whose runtime construction failed (budget/construction); they present the
	 *  cooked mesh for the rest of the session, mirroring the setup-mesh per-epoch failed-route set. */
	TSet<uint32> FailedEnvCellRuntimeShapes;
};
