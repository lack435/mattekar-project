#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcWaterArtifacts.h"
#include "AcWaterInteractionField.h"
#include "AcWaterWadingWake.h"
#include "AcEnvironmentInteractionDomain.h"
#include "MattekarPlayerSettings.h"
#include "Async/Future.h"
#include "AcWaterDomain.generated.h"

class AActor;
class APostProcessVolume;
class UAcAssetLibrary;
class UAcBridgeSubsystem;
class UAcEnvironmentInteractionDomain;
class UAcLegacyViewDomain;
class UAcSurfaceResponseDomain;
class UAcTeleportGate;
class UAcWaterUnderwaterReviewed;
class UAcWorldStreamer;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMattekarRenditionSubsystem;
class USceneComponent;
class UWorld;
class IMattekarRenditionParticipant;
class FAcWaterRenditionParticipant;
struct FMattekarWaterPresentationResolution;
struct FAcWaterLandblockLifecycleEventV1;
struct FAcEnvironmentContactFrame;
struct FAcEnvironmentPresentationState;
struct FWaterSurfaceResponseHandleV1;
struct FAcWaterAppliedSurfaceBinding;
struct FAcWaterTerrainOwnershipBindingV1;
namespace AcWaterBuild { struct FSurface; struct FTerrain; }
namespace AcWaterDomainInternal
{
	struct FAcWaterResponseInputsV1;
}

enum class EAcWaterEnvironmentSeamStateV1 : uint8
{
	Unavailable,
	Coherent,
	InvalidEnvironment,
	InvalidContacts,
	Discontinuity,
	Incomplete,
	SourceMismatch,
};

/**
 * ADR 0029 P3A read-only water seam diagnostics. This is not a wake field and does not imply
 * contact demand; the dormant ADR 0031 staging route only proves coherent child consumption.
 */
struct FAcWaterEnvironmentSeamStatsV1
{
	uint64 EnvironmentStateGeneration = 0;
	uint64 ContactGeneration = 0;
	uint64 SourceFrameIndex = 0;
	uint64 CoherentFrameCount = 0;
	uint64 InvalidEnvironmentFrameCount = 0;
	uint64 InvalidContactFrameCount = 0;
	uint64 DiscontinuityFrameCount = 0;
	uint64 IncompleteFrameCount = 0;
	uint64 SourceMismatchFrameCount = 0;
	uint32 ObservedMoverCount = 0;
	EAcWaterEnvironmentSeamStateV1 State = EAcWaterEnvironmentSeamStateV1::Unavailable;
	bool bCoherent = false;
};

struct FAcWaterStagingStatsV1
{
	uint64 CandidateGeneration = 0;
	uint64 CatalogEpoch = 0;
	uint64 ResidentBytes = 0;
	uint64 ReservedAsyncBytes = 0;
	uint64 RetainedAcwtBytes = 0;
	uint64 MaximumPayloadBytes = 0;
	uint64 StaleCompletionCount = 0;
	int32 ResidentLandblockCount = 0;
	int32 PendingLandblockCount = 0;
	int32 StagedLandblockCount = 0;
	int32 FailedLandblockCount = 0;
	int32 BudgetDeferredLandblockCount = 0;
	int32 OwnershipBindingDeferredLandblockCount = 0;
	int32 PreparedOwnershipBindingCount = 0;
	int32 PreparedOwnershipResourceCount = 0;
	int32 DedicatedOwnershipRegionCount = 0;
	int32 DedicatedComponentCount = 0;
	uint64 StaleOwnershipBindingCount = 0;
	int32 DistinctBodyCount = 0;
	int32 MixedBodyCount = 0;
	// Issue #1164: staged regions whose binding/sheet were derived from the terrain record (the
	// open sea and standing water), a subset of StagedLandblockCount.
	int32 TerrainDerivedLandblockCount = 0;
	FString ProviderCandidateIdentity;
};

/** ADR 0031 section 3 effective visible route for a water body's aggregate coverage. */
enum class EAcWaterBodyCoverageV1 : uint8
{
	TerrainClassic,
	DedicatedRestored,
	DedicatedRemastered,
	Mixed,
};

/**
 * Per-body aggregate status for the active dedicated candidate. A partially-resident body
 * reports Mixed rather than claiming the whole body dedicated. Scoped to the dedicated
 * candidate: Classic mode has no dedicated body and returns an empty set.
 */
struct FAcWaterBodyStatusV1
{
	FAcWaterDigest BodyId;
	int32 TotalRegions = 0;
	int32 DedicatedRegions = 0;
	int32 ClassicRegions = 0;
	EAcWaterBodyCoverageV1 Effective = EAcWaterBodyCoverageV1::TerrainClassic;
};

/**
 * ADR 0031 P2 water artifact consumer. It validates one resolver-selected water bundle,
 * stages exact tile payloads for realized exterior landblocks and coordinates the
 * TerrainClassic/dedicated visible-owner transaction with WorldStreamer.
 */
UCLASS()
class ACBRIDGE_API UAcWaterDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	struct FCandidate;

	UAcWaterDomain();
	~UAcWaterDomain() override;

	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }
	bool DrawsCharacterScene() const override { return true; }

	/** Provider commit seam. Failed validation retains the complete prior candidate. */
	bool CommitResolvedCandidate(
		const FMattekarWaterPresentationResolution& Resolution,
		TConstArrayView<uint8> AcwrBytes,
		TConstArrayView<uint8> AcwbBytes,
		TConstArrayView<uint8> AcwtBytes,
		TConstArrayView<uint8> AcwmBytes,
		FString& OutError);

	FAcWaterStagingStatsV1 GetStagingStats() const;
	/** Per-body aggregate coverage for the active dedicated candidate (empty in Classic). */
	void GetWaterBodyStatus(TArray<FAcWaterBodyStatusV1>& OutStatuses) const;
	FAcWaterEnvironmentSeamStatsV1 GetEnvironmentSeamStats() const;
	bool HasStagedLandblock(uint32 Landblock) const;
	bool HasDedicatedLandblock(uint32 Landblock) const;
	uint64 GetStagedLandblockBytes(uint32 Landblock) const;
	/**
	 * #8123: whether the dedicated water surface over Landblock is terrain-derived (a dedicated candidate is resolved
	 * and the block has no ACWM region), so its shore coverage is the bilinear water share of the terrain vertices
	 * (UAcWorldStreamer::SampleTerrainDerivedWater). False in Classic and before a candidate resolves.
	 */
	bool UsesTerrainDerivedWater(uint32 Landblock) const;
	/** Absolute Z for small floating details on the flat, covered part of the committed water sheet. */
	bool TryGetFlatWaterHeight(uint32 Landblock, const FVector2D& AbsoluteUeCm, float& OutHeightCm) const;
	/** The committed dedicated sheet's flat surface at an absolute UE point (TryGetFlatWaterHeight by its landblock),
	 *  including a tiled pond authored over terrain with no water corners. */
	bool TryGetCoveredWaterHeight(const FVector2D& AbsoluteUeCm, float& OutHeightCm) const;
	/** Seasonal leaves and mist share the same sheltered, unprotected parts of the committed sheet. */
	bool TryGetShelteredWaterHeight(const FVector2D& Point, float& OutHeightCm) const;
	/** A confirmed bank on the committed coverage mask. An absent or invalid tile is unknown. */
	bool IsShoreBank(const FVector2D& Point) const;
	/** The committed sheet itself is drawn over the point, whatever ground or road the terrain has under it. */
	bool IsSheetDrawnAt(const FVector2D& Point) const;
	/** Apply the schema-v6 graphics.water_quality value to current and future dedicated MIDs. */
	void SetWaterQuality(EAcWaterQuality InQuality);
	/** Issue #1581: the player's wading wake (depth, churn, heading), shaded into the dedicated
	 *  surface by this domain. Tracked at every water quality and with reduced motion, because the
	 *  wading sound follows it (issue #9299): a visual reader checks IsPlayerWadingWakeDrawn too. */
	const FAcWaterWadingWakeV1& GetPlayerWadingWake() const { return PlayerWadingWake; }
	/** The quality and motion settings let the wading wake be drawn. */
	bool IsPlayerWadingWakeDrawn() const { return bPlayerWadingWakeDrawn; }

#if WITH_DEV_AUTOMATION_TESTS
	void InitializeVisibleHandoffForTesting(UWorld* InWorld, UAcWorldStreamer* InStreamer,
		UAcSurfaceResponseDomain* InSurfaceResponse);
	bool DedicatedComponentsArePresentationOnlyForTesting(uint32 Landblock) const;
	// The smallest local half-height of a surface component's water section (0); -1 with none.
	double GetDedicatedMinWaterSectionHalfHeightForTesting(uint32 Landblock) const;
	bool DedicatedComponentsUseWaterQualityForTesting(
		uint32 Landblock, EAcWaterQuality Expected) const;
	/** Issue #1164: true when the staged landblock is a terrain-derived region. */
	bool IsTerrainDerivedLandblockForTesting(uint32 Landblock) const;
	void SetResidentLandblocksForTesting(const TSet<uint32>& InLandblocks);
	void SetMaximumPayloadBytesForTesting(uint64 InMaximumPayloadBytes);
	void PumpStagingForTesting();
	/** Blocks until every staging worker dispatched so far has queued its result. */
	void WaitForStagingWorkersForTesting();
	void ClearResolvedCandidateForTesting();
	TSharedRef<IMattekarRenditionParticipant> CreateRenditionParticipantForTesting(
		const FMattekarWaterPresentationResolution& Resolution,
		const TArray<FString>& ArtifactPaths);
	bool WouldAcceptCompletionForTesting(
		uint64 Generation, const FString& CandidateIdentity, uint32 Landblock) const;
	void ConsumeEnvironmentSeamsForTesting(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts);
	FAcWaterEnvironmentSeamStatsV1 GetEnvironmentSeamStatsForTesting() const
	{
		return EnvironmentSeamStats;
	}
	FWaterSurfaceResponseHandleV1 GetSurfaceResponseHandleForTesting(uint32 Landblock) const;
	void UpdateDedicatedSurfaceResponseBindingsForTesting()
	{
		UpdateDedicatedSurfaceResponseBindings();
	}
	bool GetDedicatedComponentScalarForTesting(
		uint32 Landblock, FName Parameter, float& OutValue) const;
	bool GetDedicatedComponentVectorForTesting(
		uint32 Landblock, FName Parameter, FLinearColor& OutValue) const;
	// ADR 0031 P4A underwater-pass test seams.
	float GetUnderwaterBlendWeightForTesting() const { return UnderwaterBlendWeight; }
	bool GetUnderwaterMaterialScalarForTesting(FName Parameter, float& OutValue) const;
	bool IsUnderwaterVolumeLiveForTesting() const;
	bool IsOvSuppressedForTesting() const { return bOvSuppressed; }
	bool IsRegionUnderwaterEligibleForTesting(uint32 Landblock) const;
	void SetUnderwaterReviewedBodiesForTesting(const TArray<FAcWaterDigest>& Bodies);
	void SetCameraSampleForTesting(bool bEnable, const FVector& AbsoluteCm);
	void NotifyOriginalViewEnteredForTesting();
	void NotifyCandidateCommittedForTesting() { OnCandidatePresentationCommitted(); }
	void UpdateUnderwaterPassForTesting(float Dt);
	// Returns a center absolute-UE cm sample that resolves to the committed region, plus its base
	// envelope, body class, and body id, so a test can drive the verdict relative to real geometry.
	bool GetUnderwaterProbeForTesting(
		uint32 Landblock, FVector& OutCenterAbsCm, float& OutBaseLowZ, float& OutBaseHighZ,
		uint8& OutBodyClass, FAcWaterDigest& OutBodyId) const;
	bool ComputeUnderwaterVerdictForTesting(
		const FVector& AbsoluteCameraCm, float& OutBaseLowZ, float& OutBaseHighZ) const
	{
		FAcWaterDigest RegionId, BodyId;
		return ComputeUnderwaterVerdict(AbsoluteCameraCm, OutBaseLowZ, OutBaseHighZ, RegionId, BodyId);
	}
	EAcWaterQuality GetWaterQualityForTesting() const { return WaterQuality; }
	// ADR 0031 P5C diagnostic: the dedicated landblocks the committed candidate covers
	// (sorted), plus a one-line staging disposition for one landblock, so the package
	// proof can report WHY a resident landblock is not reconstructing instead of timing
	// out silently. Empty result means no committed candidate.
	TArray<uint32> GetCandidateLandblocksForTesting() const;
	FString GetLandblockStagingDiagnosticForTesting(uint32 Landblock) const;
	// ADR 0031 P5C package-proof timing: the domain's own per-frame TickDomain cost in ms.
	float GetLastTickMillisecondsForTesting() const { return LastTickMilliseconds; }
	void ResetPerformanceMetricsForTesting() { LastTickMilliseconds = 0.0f; }
	/** Exposes the pure neutral/base input gating (validity + Weather Effects/Surface Detail Off)
	 *  so the quality-off contract is testable without publishing a live environment state.
	 *  Returns whether the rain response is active. */
	static bool ComputeDedicatedRainResponseForTesting(
		const FAcEnvironmentPresentationState& Environment, bool bReduceMotion,
		float& OutRainIntensity, FVector2D& OutWind);
	/** ADR 0031 P4C accept-or-defer at the runtime boundary: the section-6 crest/trough cap for a
	 *  body class -- 0 (still) for the deferred/flow-still classes (River/Interior/Special/Unknown),
	 *  a small bound for the minimal classes (Pond/Wetland), larger for Ocean/Lake. */
	static float GetWaveRecipeCrestTroughForTesting(uint8 BodyClass);
	/** Issue #1119: the recipe's per-class shore foam strength (the WaterFoamClassGate scalar). */
	static float GetWaveRecipeFoamStrengthForTesting(uint8 BodyClass);
	/** Force the Original View active/inactive verdict without a live LegacyView, so the OV
	 *  candidate-generation fence branch (a commit during OV must not release it) is exercisable. */
	void SetOriginalViewActiveForTesting(bool bActive) { TestOriginalViewActiveOverride = bActive; }
	/** The committed dedicated surface actor's real hidden-in-game state (ADR 0031 P4C OV cert: OV
	 *  leaves the surface visible/committed-but-covered, never hidden by the water domain). */
	bool IsDedicatedSurfaceActorHiddenForTesting(uint32 Landblock) const;
	/** Issue #8567: update sea tile near/far LODs immediately and inspect the active LOD state. */
	void UpdateSeaMeshLodsForTesting() { UpdateSeaMeshLods(); }
	bool IsUsingFarSeaLodForTesting(uint32 Landblock) const;
	int32 GetDedicatedSeaTriangleCountForTesting(uint32 Landblock, bool bFar) const;
	bool DoesFarSeaMaterialUseWpoForTesting(uint32 Landblock) const;
#endif

private:
	struct FStagedLandblock;
	struct FCompletion;
	struct FAsyncState;
	friend class FAcWaterRenditionParticipant;

	static bool PrepareResolvedCandidate(
		const FMattekarWaterPresentationResolution& Resolution,
		TConstArrayView<uint8> AcwrBytes,
		TConstArrayView<uint8> AcwbBytes,
		TConstArrayView<uint8> AcwtBytes,
		TConstArrayView<uint8> AcwmBytes,
		TSharedPtr<const FCandidate, ESPMode::ThreadSafe>& OutCandidate,
		FString& OutError);
	bool CommitPreparedCandidate(
		TSharedPtr<const FCandidate, ESPMode::ThreadSafe> Prepared,
		FString& OutError);
	bool ClearResolvedCandidate();
	void RegisterRenditionParticipant();
	void UnregisterRenditionParticipant();

	void CollectResidentLandblocks(TSet<uint32>& OutLandblocks) const;
	// HoldFocusLandblock: the arrival when a loading hold covers the world, staged around nearest
	// first (#8607); 0 keeps word order.
	void PumpStaging(const TSet<uint32>& ResidentLandblocks, uint32 HoldFocusLandblock = 0);
	void DrainCompletions();
	// Copy a landblock's inputs and build its planes and meshes on a worker (#9361).
	void DispatchLandblock(uint32 Landblock);
	static void CopyWaterPayload(
		TConstArrayView<uint8> Acwt, const TAtomic<bool>& Cancelled, FCompletion& Completion);
	static void BuildWaterBlock(const FAcWaterArtifactGroup& Artifacts,
		const AcWaterBuild::FTerrain& Terrain, TConstArrayView<bool> HoverVertices, FCompletion& Completion);
	void PruneWorkerTasks();
	void CancelAndWait();
	bool BeginNewStagingGeneration(bool bWorldGone = false);
	bool ClearStagedLandblocks(bool bWorldGone = false);
	bool CanReleaseStagedLandblocks();
	bool PrepareDedicatedSurface(FStagedLandblock& Staged, AcWaterBuild::FSurface&& Surface, FString& OutError);
	bool CommitDedicatedSurface(FStagedLandblock& Staged, FString& OutError);
	bool ReleaseStagedLandblock(FStagedLandblock& Staged, bool bWorldGone = false);
	bool HandleLandblockLifecycle(const FAcWaterLandblockLifecycleEventV1& Event);
	void ConsumeEnvironmentSeams(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts);
	void InvalidateEnvironmentSeams();
	// Issue #8567: swap committed sea tiles between the subdivided WPO near mesh and the coarse
	// wave-free far mesh by camera distance (scaled by WaterQuality, with hysteresis) and publish
	// the matching WPO taper range to MPC_AcWeather.
	void UpdateSeaMeshLods();
	bool TryGetAbsoluteCameraCm(FVector& OutAbsoluteCameraCm) const;
	// ADR 0031 section 5 neutral/base binding: write the approved WaterSurfaceResponseV1
	// material inputs into each committed dedicated surface MID from the current published
	// environment state. Re-samples every frame; invalid state writes the dry baseline.
	void UpdateDedicatedSurfaceResponseBindings();
	// UpdateDedicatedSurfaceResponseBindings phases. The steady fast path only mirrors the
	// environment generations into each committed handle; a full pass binds each region.
	void RefreshSteadySurfaceResponseHandles(const FAcEnvironmentPresentationState& Environment);
	void BindDedicatedSurfaceRegion(
		FStagedLandblock& Staged, AActor& Actor,
		const FAcEnvironmentPresentationState& Environment,
		const AcWaterDomainInternal::FAcWaterResponseInputsV1& Inputs,
		const TArray<FAcWaterFieldStampV1>& AllStamps, const FVector& OriginCm,
		float SpecularOverride, float RoughnessOverride);
	// Runtime cardinal neighbor ownership, masked to committed neighbors of the same body.
	FLinearColor ComputeSameBodyNeighborOwners(const FStagedLandblock& Staged) const;
	// Write the parameters whose desired value moved since the applied binding to each MID.
	void WriteDedicatedSurfaceBindingParameters(
		const FAcWaterAppliedSurfaceBinding& Applied, const FAcWaterAppliedSurfaceBinding& Desired,
		const AcWaterDomainInternal::FAcWaterResponseInputsV1& Inputs, float SpecularOverride,
		float RoughnessOverride, uint64 CursorEpoch, uint64 CursorId,
		const FLinearColor& NeighborOwners) const;
	// ADR 0031 section 7: drive the water-owned interaction field. Manages the contact-demand
	// lease by quality tier, builds body-tagged wake/rain inputs under the quality/motion policy,
	// and advances the bounded field.
	void UpdateInteractionField(float Dt);
	void GatherCreatureWakes(const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts, TArray<FAcWaterWakeInputV1>& OutWakes) const;
	// Issue #1581: sample the player body and the waterline over it into PlayerWadingWake.
	// Runs inside UpdateInteractionField wherever dedicated water is up, drawn or not.
	void UpdatePlayerWadingWake(const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts, float Dt, bool bEnabled);
	// ADR 0031 P4A section 8: the base-boundary underwater pass. Recomputes a per-frame verdict
	// from live committed state (camera vs the region [Min,Max] base envelope + margin, gated by
	// class/coverage/bank/neighbor/quality/allowlist/overlap and the Original-View fence), and
	// drives the Water-owned post-process volume blend weight.
	void UpdateUnderwaterPass(const FAcFrameContextV2& Ctx, float Dt);
	// Pure data verdict (no camera acquisition, no world trace): all hard gates plus the base
	// envelope for the resolved committed+eligible region. Returns true if the camera XY is over an
	// underwater-eligible region, filling the [Min,Max] base envelope; false hard-disables.
	bool ComputeUnderwaterVerdict(
		const FVector& AbsoluteCameraCm, float& OutBaseLowZ, float& OutBaseHighZ,
		FAcWaterDigest& OutRegionId, FAcWaterDigest& OutBodyId) const;
	// Conservative bridge/building overlap suppression at the (world-relative) camera.
	bool IsUnderwaterOverheadBlocked(const FVector& RelativeCameraCm) const;
	// Force the underwater blend to 0 immediately (one-shot; not a latch). Called at the head of
	// every teardown/clear path so the teardown frame is clean before Classic is revealed.
	void ForceUnderwaterOff();
	// Mark every currently staged region ineligible for the underwater pass (used by route clears
	// and world teardown, before the fallible release work runs).
	void MarkAllRegionsUnderwaterIneligible();
	void EnsureUnderwaterVolume();
	void DestroyUnderwaterVolume();
	void LoadUnderwaterReviewedBodies();
	// Bump the ADR 0028 candidate presentation generation and, if OV is inactive at this instant,
	// record it as the latest Remastered-mode commit (drives the OV fence release, F3).
	void OnCandidatePresentationCommitted();
	void OnOriginalViewEnterBegin();
	bool IsOriginalViewActive() const;
	bool WouldAcceptCompletion(
		uint64 Generation, const FString& CandidateIdentity, uint32 Landblock) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UWorld> RuntimeWorld = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcTeleportGate> TeleportGate = nullptr;

	/** Owner of MPC_AcWeather, which carries the WaterWeatherClock the surface master reads
	 *  (issue #1268: one collection write per frame instead of one per water MID). */
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> AssetLibrary = nullptr;
	bool bWarnedNoWeatherClockParameter = false;

	UPROPERTY(Transient)
	TObjectPtr<UAcEnvironmentInteractionDomain> EnvironmentInteraction = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UMattekarRenditionSubsystem> RenditionSubsystem = nullptr;

	TSharedPtr<IMattekarRenditionParticipant> RenditionParticipant;

	TSharedPtr<const FCandidate, ESPMode::ThreadSafe> Candidate;
	TSharedPtr<FAsyncState, ESPMode::ThreadSafe> AsyncState;
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation;
	TArray<TFuture<void>> WorkerTasks;
	TMap<uint32, TSharedPtr<FStagedLandblock>> StagedLandblocks;
	TSet<uint32> ResidentLandblocks;
	TSet<uint32> PendingLandblocks;
	TSet<uint32> BudgetDeferredLandblocks;
	TSet<uint32> OwnershipBindingDeferredLandblocks;
	TMap<uint32, FString> FailedLandblocks;
	uint64 CandidateGeneration = 0;
	uint64 ResidentBytes = 0;
	uint64 ReservedAsyncBytes = 0;
	uint64 StaleCompletionCount = 0;
	uint64 StaleOwnershipBindingCount = 0;
	// Issue #1269 stationary-frame change detection. The staging pump records the inputs it last
	// ran against and whether that run did any work; an identical set of inputs after a no-work
	// pump is skipped (see PumpStaging). The binding pass records the frame-invariant inputs of
	// the per-region parameter set; while they repeat and no interaction stamp is live, no MID is
	// written at all (the weather clock goes to MPC_AcWeather once per frame; see
	// UpdateDedicatedSurfaceResponseBindings).
	bool bLastPumpSteady = false;
	uint64 LastPumpResidencyRevision = 0;
	uint64 LastPumpWaterOwnershipRevision = 0;
	uint64 LastPumpCandidateGeneration = 0;
	const void* LastPumpCandidate = nullptr;
	const void* LastPumpRuntimeWorld = nullptr;
	int32 LastPumpStagedCount = -1;
	int32 LastPumpFailedCount = -1;
	/** Bumped when a dedicated surface commits or releases (the neighbor-owner taper inputs). */
	uint64 StagedSurfaceRevision = 1;
	/** Issue #7686: integrated wind drift phase written into MPC_AcWeather.WaterSurfaceWind.zw so
	 *  ramping wind strength or direction accelerates/decelerates smoothly with zero phase jump. */
	FVector2D AccumulatedWindDrift = FVector2D::ZeroVector;
	double LastWindDriftClock = 0.0;
	bool bWindDriftClockValid = false;
	bool bBindInputsValid = false;
	float LastBindRainIntensity = 0.0f;
	float LastBindExposure = 0.0f;
	float LastBindReducedMotion = 0.0f;
	float LastBindSpecularOverride = 0.0f;
	float LastBindRoughnessOverride = 0.0f;
	float LastBindWakeGate = 0.0f;
	float LastBindRingGate = 0.0f;
	FVector LastBindOriginCm = FVector::ZeroVector;
	uint64 LastBindWaterOwnershipRevision = 0;
	uint64 LastBindStagedSurfaceRevision = 0;
	int32 LastBindStagedCount = -1;
	bool bLastBindHadStamps = true;
	/** Issue #1581 / #7739: the wading wake values last written to MPC_AcWeather (body, motion,
	 *  shape, crumbs), so unchanged frames skip MPC writes while both M_AcWaterSurface and
	 *  M_AcTerrainSplat read the exact same shallow-to-deep player wake. */
	TWeakObjectPtr<class UMaterialParameterCollectionInstance> LastMpcWakeCollection;
	TArray<FLinearColor> LastMpcWakeValues;
	/** Issue #8567: last WaterFarSeaRangeCm written to MPC_AcWeather (skip unchanged writes). */
	TWeakObjectPtr<class UMaterialParameterCollectionInstance> LastMpcFarSeaCollection;
	FLinearColor LastMpcFarSeaRange = FLinearColor(-1.0f, -1.0f, 0.0f, 0.0f);
	/** Issue #1268: the fast path no longer walks every region. The surface revision (bumped at
	 *  every MID lifecycle site: prepare, commit, release) stands in for the per-region MID check,
	 *  and SurfaceResponse's cursor-window revision for the per-region rain cursor query. The
	 *  handle diagnostics are rewritten only when the environment generations they mirror move. */
	uint64 LastBindRainCursorRevision = 0;
	bool bLastBindRainResponse = false;
	uint64 LastBindEnvironmentStateGeneration = 0;
	uint64 LastBindPresentationGeneration = 0;
	/** Which fast-path inputs differed on the last full binding pass (bit per input, see
	 *  UpdateDedicatedSurfaceResponseBindings); zero after a skipped pass. Printed by [water-prof]. */
	uint32 LastBindMismatchMask = 0;
	uint64 MaximumPayloadBytes = FAcWaterTileStagePlanner::MaximumAsyncBytes;
	EAcWaterQuality WaterQuality = EAcWaterQuality::High;
#if WITH_DEV_AUTOMATION_TESTS
	// ADR 0031 P5C package-proof timing: the domain's own TickDomain cost. Dev-automation only, so
	// the field stays out of shipping class layouts (matching AcBiomeDressingDomain).
	float LastTickMilliseconds = 0.0f;
#endif
	FAcWaterEnvironmentSeamStatsV1 EnvironmentSeamStats;
	FAcWaterInteractionFieldV1 InteractionField;
	FAcWaterWadingWakeV1 PlayerWadingWake;
	bool bPlayerWadingWakeDrawn = false;
	FEnvironmentContactDemandLeaseV1 ContactDemandLease;
	uint64 RainRingOmittedCount = 0;
	float WaterWakeGate = 0.0f;
	float WaterRingGate = 0.0f;

	// --- ADR 0031 P4A underwater pass ------------------------------------------------------
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<APostProcessVolume> UnderwaterVolume = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> UnderwaterMid = nullptr;
	// Reviewed bridge/building-free bodies the underwater pass is allowed to enable over
	// (fail-closed: empty => never enables).
	TSet<FAcWaterDigest> UnderwaterReviewedBodies;
	float UnderwaterBlendWeight = 0.0f;
	bool bOvSuppressed = false;
	bool bUnderwaterSubmerged = false; // hysteresis state
	// Identity of the region the current submerged/hysteresis state belongs to. The hysteresis
	// hold is dropped (fresh entry required) whenever this changes, and only a release of THIS
	// region force-clears the global pass -- an unrelated region's eviction does not.
	FAcWaterDigest ActiveUnderwaterRegionId;
	FAcWaterDigest ActiveUnderwaterBodyId;
	FString ActiveUnderwaterCandidateIdentity;
	uint64 FenceEntryGeneration = 0;
	uint64 CandidatePresentationGeneration = 0;
	uint64 LastRemasteredCommitGeneration = 0;

#if WITH_DEV_AUTOMATION_TESTS
	TSet<uint32> TestResidentLandblocks;
	bool bUseTestResidentLandblocks = false;
	bool bUseTestCameraSample = false;
	FVector TestCameraSampleCm = FVector::ZeroVector;
	// Forces IsOriginalViewActive() without a live LegacyView so the OV branch is exercisable.
	TOptional<bool> TestOriginalViewActiveOverride;
#endif
};
