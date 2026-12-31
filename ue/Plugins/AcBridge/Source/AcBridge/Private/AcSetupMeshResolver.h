#pragma once

#include "UObject/Object.h"
#include "Engine/StreamableManager.h"
#include "AcAssetLibraryFailedMeshCache.h"
#include "AcAssetLibrary.h" // UAcAssetLibrary, FAcRenditionStaticMeshPendingLoad, EAcSetupMeshPlanSource, ...
#include "AcSetupMeshResolver.generated.h"

class UAcAssetLibrary;
class UAcRuntimeContentCacheDomain;
class UMattekarRenditionSubsystem;
class UStaticMesh;
class FAcStaticMeshRenditionParticipant;
struct FMattekarRenditionCacheUsage;

// Setup-mesh runtime subsystem (extracted from the UAcAssetLibrary god-class). Owns the
// rendition-aware Setup StaticMesh cache and its residency machinery: the mirror and world-streamer
// contribute independent active-residency key sets, this reconciles their union and prunes only the
// keys that left residency (releasing runtime pins and dropping cache entries). It drives the async
// bundle loads through its own StreamableManager and the shared RuntimeContentCache, and owns the
// FAcStaticMeshRenditionParticipant that streams the runtime representation. The library owns one
// instance and its public Resolve*/residency methods are thin delegators, so no external caller
// (world streamer, object mirror) changes.
UCLASS()
class UAcSetupMeshResolver : public UObject
{
	GENERATED_BODY()

public:
	// Bind the owning library plus the rendition context (subsystem + runtime content cache) the
	// resolve paths need; called from UAcAssetLibrary::Initialize once the context is resolved.
	void Initialize(UAcAssetLibrary& InOwner, UMattekarRenditionSubsystem* InRenditionSubsystem,
		UAcRuntimeContentCacheDomain* InRuntimeContentCache, bool bInRuntimeContentReady);

	// Drop all per-session setup-mesh state, releasing runtime pins first (called from Deinitialize).
	void Reset();
	// Status-only hibernation (#8437): release runtime pins, pending loads, and cached meshes while
	// keeping the rendition participant and catalog epoch intact for refocus.
	void FlushForHibernation();

	// Per-tick setup-mesh maintenance (called from UAcAssetLibrary::TickDomain with the subsystem's
	// current catalog epoch): polls the runtime participant, repairs the failed-representation cache
	// on a catalog-epoch change (bumping the shared generation), and evicts stale pending loads. The
	// caller passes its running per-tick stale-eviction budget/count (shared with the contextual-mesh
	// loop) and logs the combined total.
	void Tick(uint64 CatalogEpoch, uint64& ReleasedStaleLoads);

	// Public resolve + residency surface the library's same-named methods delegate to. PlacementVariant
	// selects the wield-posed mesh for an object's live placement_id (issue #1515); unset -> canonical.
	// A placement the corpus does not carry is normalized back to canonical here, so callers may pass
	// the raw wield placement without first probing the archive.
	UStaticMesh* ResolveMirroredMesh(
		uint32 SetupId,
		TOptional<uint32> PlacementVariant,
		bool* bOutPending = nullptr,
		FString* OutCandidateIdentity = nullptr);
	UStaticMesh* ResolveStreamedMesh(
		uint32 SetupId,
		bool* bOutPending = nullptr,
		FString* OutCandidateIdentity = nullptr,
		FMattekarRenditionAssetResolution* OutRepresentationResolution = nullptr);
	UStaticMesh* ResolveStreamedMesh(
		uint32 SetupId,
		TOptional<uint32> PlacementVariant,
		bool* bOutPending = nullptr,
		FString* OutCandidateIdentity = nullptr,
		FMattekarRenditionAssetResolution* OutRepresentationResolution = nullptr);
	/** Number of consecutive authored placement variants for a streamed Setup under the active rendition (>= 1). */
	uint32 GetStreamedSetupMeshVariantCount(uint32 SetupId) const;
	// True when the runtime corpus marks this Setup (at its effective placement variant) as having no
	// drawable triangles -- empty by design, so a caller with no resolved mesh draws nothing rather
	// than a placeholder (issue #1532). False for missing, malformed or failed art.
	bool IsSetupMeshEmptyByDesign(uint32 SetupId, TOptional<uint32> PlacementVariant) const;
	// True when the Setup's canonical mesh plans as its Remastered model, whatever World Art is set to: the
	// catalog names one (for a Dark Destiny Setup, the retail model it presents as) and it has not failed to load.
	bool PlansRemasteredSetupMesh(uint32 SetupId);
	uint64 GetSetupMeshGeneration() const { return SetupMeshGeneration; }
	void BeginMirroredSetupMeshResidencyFrame();
	void TouchMirroredSetupMeshResidency(uint32 SetupId,
		TOptional<uint32> PlacementVariant = TOptional<uint32>());
	void EndMirroredSetupMeshResidencyFrame();
	void ClearMirroredSetupMeshResidency();
	void BeginStreamedSetupMeshResidencyFrame();
	void TouchStreamedSetupMeshResidency(uint32 SetupId);
	void EndStreamedSetupMeshResidencyFrame(bool bRetainPrevious = false);
	void ClearStreamedSetupMeshResidency();
#if WITH_DEV_AUTOMATION_TESTS
	void SetSetupMeshProofResidency(uint32 SetupId, bool bResident, TOptional<uint32> PlacementVariant);
#endif
	void RegisterStaticMeshRenditionParticipant();
	void UnregisterStaticMeshRenditionParticipant();

private:
	// The owning library. The mesh path reads its rendition context (RenditionSubsystem,
	// RuntimeContentCache) and the skeletal manifest map live through this, and the
	// static-mesh participant reaches ApplyWorldArtRenditionToTerrain / GetEffectiveWorldArtRendition
	// on it. A raw back-pointer is safe: the library owns this resolver by UPROPERTY, so the two are
	// only ever reachable and collected together and the library always outlives the resolver.
	UAcAssetLibrary* Owner = nullptr;

	friend class FAcStaticMeshRenditionParticipant;
	friend class FAcStaticMeshRenditionParticipantStateTest;
	friend class FAcStaticMeshRenditionOwnerPolicyTest;

	UStaticMesh* ResolveMirroredSetupMesh(
		uint32 SetupId,
		TOptional<uint32> PlacementVariant,
		bool* bOutPending,
		FString* OutCandidateIdentity,
		FMattekarRenditionAssetResolution* OutRepresentationResolution = nullptr);
	// The mesh variant a request actually resolves to (issue #1515): the requested wield placement when
	// the runtime corpus carries a variant for it, else canonical. Both the resolve and the per-tick
	// residency touch normalize through this so they key the same cache/residency entry -- otherwise a
	// stable wielded item's variant key would go untouched and be pruned while still in use.
	TOptional<uint32> EffectivePlacementVariant(uint32 SetupId, TOptional<uint32> PlacementVariant) const;
	// The rendition catalog's answer for a Setup, leaving out the candidates and runtime routes that already
	// failed to load for it. A Dark Destiny Setup asked for Remastered tries the retail model it presents as
	// first; OutCatalogSetupId names the Setup the answer is for.
	bool ResolveCatalogSetupMesh(uint32 SetupId, TOptional<uint32> PlacementVariant, uint8 RequestedRendition,
		FMattekarRenditionAssetResolution& OutResolution, uint32& OutCatalogSetupId) const;
	bool BuildSetupMeshPlan(
		uint32 SetupId,
		TOptional<uint32> PlacementVariant,
		uint8 RequestedRendition,
		int32 AttemptIndex,
		FSoftObjectPath& OutPath,
		FString& OutCandidateIdentity,
		uint64& OutCatalogEpoch,
		EAcSetupMeshPlanSource& OutSource,
		uint32* OutRuntimeSourceId = nullptr,
		uint32* OutRuntimeVariant = nullptr,
		FString* OutRuntimeRouteId = nullptr,
		FMattekarRenditionAssetResolution* OutRepresentationResolution = nullptr);
	void RecordFailedSetupMeshCatalogCandidate(
		const FString& SemanticKey,
		const FString& CandidateIdentity,
		uint64 CatalogEpoch);
	void RecordFailedSetupMeshRuntimeRoute(
		const FString& SemanticKey,
		const FString& RouteId,
		EMattekarRepresentationFallbackReason Reason,
		uint64 CatalogEpoch);
	void ResetFailedSetupMeshRepresentations(uint64 CatalogEpoch);
	uint64 CountFailedSetupMeshRepresentations() const;
	bool EvictFailedSetupMeshRepresentation(const FString& ProtectedKey);
	void ReleaseRuntimeSetupMeshPin(const FString& SemanticKey);
	void ReconcileSetupMeshResidency();
	FMattekarRenditionCacheUsage GetSetupMeshCacheUsageExcluding(const FString& SemanticKey) const;

	/** Background loader for async setup-mesh asset resolution (ADR 0014 P2). Game-thread only (all
	 *  resolve calls come from the tick), so no locking is needed around it or the Pending maps. This
	 *  is the resolver's OWN streamer. */
	FStreamableManager StreamableManager;

	/** Shared rendition-aware Setup cache. The mirror and world streamer contribute independent
	 *  active-residency sets; the participant reports their union and prunes only inactive union keys. */
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UStaticMesh>> MirroredSetupMeshCache;
	/** Measured once at admission: EstimatedTotal serializes the mesh and its collision data.
	 *  Later-attached runtime mesh representations are budgeted by the runtime content cache. */
	TMap<FString, uint64> MirroredSetupMeshChargeBytes;
	TMap<FString, FString> MirroredSetupMeshCandidateIdentities;
	TMap<FString, uint64> MirroredSetupMeshCatalogEpochs;
	TMap<FString, FAcRenditionStaticMeshPendingLoad> MirroredSetupMeshPending;
	FAcFailedSetupMeshCache FailedSetupMeshCache;
	/** Semantic key -> the pinned runtime bound-mesh key, packed (SourceId << 32 | Variant) so a wield
	 *  placement variant (issue #1515) is released against the same (SourceId, Variant) it was acquired. */
	TMap<FString, uint64> RuntimeSetupMeshPins;
	/** Semantic keys that already logged COOKLESS_CLASSIC_WORLD_ART_MISSING: the diagnostic is emitted
	 *  once per key per resolver, not once per resolve. */
	TSet<FString> ReportedMissingWorldArtKeys;
	/** Semantic keys that already logged COOKLESS_CLASSIC_WORLD_ART_UNSUPPORTED (the corpus marks the Setup
	 *  source unsupported, so the mirror shows its placeholder -- or nothing, for a Setup that is empty by
	 *  design): once per key, on its own detail budget so expected-unsupported sources never crowd out a
	 *  genuine missing-art warning. */
	TSet<FString> ReportedUnsupportedWorldArtKeys;
	TSet<uint64> MirroredSetupMeshResidentKeys;
	TSet<uint64> TouchedMirroredSetupMeshResidentKeys;
	TSet<uint64> StreamedSetupMeshResidentKeys;
	TSet<uint64> TouchedStreamedSetupMeshResidentKeys;
#if WITH_DEV_AUTOMATION_TESTS
	TSet<uint64> SetupMeshProofResidentKeys;
#endif
	TSet<uint64> ActiveSetupMeshResidentKeys;
	uint64 SetupMeshGeneration = 1;
	uint64 ObservedSetupMeshCatalogEpoch = 0;
	TSharedPtr<FAcStaticMeshRenditionParticipant> StaticMeshRenditionParticipant;
};
