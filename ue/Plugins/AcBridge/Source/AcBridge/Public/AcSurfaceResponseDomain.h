#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcEnvironmentPresentationState.h"
#include "AcEnvironmentSpatialService.h"
#include "AcWorldStreamerTypes.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcWaterArtifacts.h"
#include "AcSurfaceResponseDomain.generated.h"

struct FAcRainImpactEventV1;

struct FAcPendingSnowFootContact
{
	FVector2D Position = FVector2D::ZeroVector;
	bool bRight = false;

	FAcPendingSnowFootContact() = default;
	FAcPendingSnowFootContact(const FVector2D& InPosition, bool bInRight)
		: Position(InPosition), bRight(bInRight) {}
};

enum class EAcWaterRainRouteV1 : uint8
{
	TerrainClassic,
	DedicatedWater,
};

struct FWaterRainRouteHandleV1
{
	FAcWaterDigest AcwmArtifactIdentity;
	FAcWaterDigest OwnershipRegionId;
	uint64 RouteGeneration = 0;
	EAcWaterRainRouteV1 Renderer = EAcWaterRainRouteV1::TerrainClassic;
	bool IsValid() const
	{
		return !AcwmArtifactIdentity.IsZero() && !OwnershipRegionId.IsZero() &&
			RouteGeneration != 0;
	}
};

struct FWaterRainRouteKeyV1
{
	FAcWaterDigest AcwmArtifactIdentity;
	FAcWaterDigest OwnershipRegionId;

	bool operator==(const FWaterRainRouteKeyV1& Other) const
	{
		return AcwmArtifactIdentity == Other.AcwmArtifactIdentity &&
			OwnershipRegionId == Other.OwnershipRegionId;
	}
	friend uint32 GetTypeHash(const FWaterRainRouteKeyV1& Key)
	{
		return HashCombine(GetTypeHash(Key.AcwmArtifactIdentity),
			GetTypeHash(Key.OwnershipRegionId));
	}
};

/**
 * ADR 0031 section 5 typed surface-response handle. POD only, like FWaterRainRouteHandleV1:
 * it never carries the Water actor's MID (UAcWaterDomain owns and writes that). Handle
 * VALIDITY is gated only by owner epoch + registration serial. EnvironmentStateGeneration and
 * PresentationGeneration are diagnostics the per-frame binding pass refreshes; StreamGeneration
 * is the registration-time binding value. None gate validity, so an unrelated global rendition
 * commit or a Surface Detail toggle cannot stale a live handle.
 */
struct FWaterSurfaceResponseHandleV1
{
	FAcWaterDigest AcwmArtifactIdentity;
	FAcWaterDigest OwnershipRegionId;
	uint64 OwnerEpoch = 0;
	uint64 RegistrationSerial = 0;
	uint64 StreamGeneration = 0;
	uint64 PresentationGeneration = 0;
	uint64 EnvironmentStateGeneration = 0;
	FWaterRainRouteHandleV1 RainRouteCursor;

	bool IsValid() const
	{
		return !AcwmArtifactIdentity.IsZero() && !OwnershipRegionId.IsZero() &&
			OwnerEpoch != 0 && RegistrationSerial != 0;
	}
};

/** RegisterWaterSurfaceV1 inputs. The response material identity is validated by the caller
 *  (UAcWaterDomain resolves it to the single visible surface MID); this seam records the
 *  provenance and composes the transferred rain-route cursor. */
struct FWaterSurfaceRegistrationDescV1
{
	FAcWaterDigest AcwmArtifactIdentity;
	FAcWaterDigest OwnershipRegionId;
	uint64 OwnerEpoch = 0;
	uint64 StreamGeneration = 0;
	uint64 PresentationGeneration = 0;
	uint64 EnvironmentStateGeneration = 0;
	FString ProviderCandidateId;
	FString PackId;
	FWaterRainRouteHandleV1 RainRouteCursor;
	bool bResponseMaterialValid = false;
};

/**
 * Weather surface response (ADR 0016): the consumer domain that turns the ADR 0015 weather
 * seam into surface effects (wet surfaces, puddles, snow cover/accumulation). It reads
 * UAcWeatherDomain's smoothed seam (never the client directly), resolves the durable driver
 * state through AcSurfaceMath, and publishes it into MPC_AcWeather, which the shared
 * MF_AcSurfaceWeather samples on every response surface. It writes only the collection (and,
 * in later phases, its own render targets) -- never lighting, weather, or the protocol.
 *
 * Registered immediately AFTER UAcWeatherDomain so the seam values it reads are fresh this
 * frame (registration order is the dependency order; ADR 0010).
 *
 * P5 extends the P0-P4 response with an Ultra-resolution snow window, mobile track carving,
 * depth-driven terrain displacement, and a local SnowCover driver for exposed upward-facing
 * non-terrain surfaces. P6 owns the separate durable Surface Detail setting and final scalability.
 */
UCLASS()
class ACBRIDGE_API UAcSurfaceResponseDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	/** Static placements that keep their own snow. A full streaming window holds well over 30,000, and a
	 *  row of identical props stripes in snow when only part of it fits (#9184). */
	static constexpr uint32 MaxStaticSpatialPlacements = 65536;
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }
	bool DrawsCharacterScene() const override { return true; }
	void SetSurfaceDetailEnabled(bool bEnabled);
	/**
	 * Frame-pump freshness fence for a still-mapped reader whose seqlock copy could not settle.
	 * Invalidates only the public environment snapshot/service window; durable response history
	 * and the rendered world remain intact for recovery on the next coherent frame.
	 */
	void OnBridgeFrameUnsettled();
	/** Publish the distinct invalid-neutral generation required for a true reader disconnect. */
	void OnBridgeDisconnected();

	const FAcEnvironmentPresentationState& GetEnvironmentPresentationState() const
	{
		return EnvironmentStatePublisher.GetState();
	}
	bool RegisterEnvironmentSpatialPlacement(
		const FAcEnvironmentSpatialRegistrationV1& Registration,
		FAcEnvironmentSpatialRegistrationHandleV1& OutHandle);
	bool UnregisterEnvironmentSpatialPlacement(
		const FAcEnvironmentSpatialRegistrationHandleV1& Handle);
	bool QueryEnvironmentSpatialSample(FName OwnerId, uint64 EnvironmentStateGeneration,
		const FVector& AbsoluteWorldCm, FAcEnvironmentSpatialSampleV1& OutSample);
	const FAcEnvironmentSpatialServiceStatusV1& GetEnvironmentSpatialServiceStatus() const
	{
		return EnvironmentSpatialService.GetStatus();
	}

	const class UAcWinterFootprints* GetWinterFootprints() const { return WinterFootprints; }
	bool RegisterWaterRainRoute(const FAcWaterMaskArtifact& Acwm,
		const FAcWaterDigest& OwnershipRegionId, EAcWaterRainRouteV1 Renderer,
		FWaterRainRouteHandleV1& OutHandle);
	/** Issue #1164: register the DedicatedWater cursor for a TERRAIN-DERIVED water region -- a
	 *  runtime region (the open sea, standing fresh water) that no ACWM lists, so there is no
	 *  configured Classic route to transfer from. Keyed under the live ACWM identity like every
	 *  other cursor; a live cursor for the same key with another renderer fails. The caller
	 *  releases it with UnregisterWaterRainRoute. The cursor never drains impacts (impact
	 *  resolution is ACWM-keyed), so rings on derived regions stay a documented gap. */
	bool RegisterTerrainDerivedWaterRainRoute(const FAcWaterDigest& AcwmArtifactIdentity,
		const FAcWaterDigest& OwnershipRegionId, FWaterRainRouteHandleV1& OutHandle);
	bool TransferWaterRainRoute(const FWaterRainRouteHandleV1& FrozenHandle,
		EAcWaterRainRouteV1 NewRenderer, FWaterRainRouteHandleV1& OutHandle);
	/** Transfer the configured region owner while retaining its cursor and update the
	 *  generation-tagged configured handle used by the next inverse transfer. */
	bool TransferConfiguredWaterRainRoute(const FAcWaterDigest& OwnershipRegionId,
		EAcWaterRainRouteV1 NewRenderer, FWaterRainRouteHandleV1& OutHandle);
	/** Restore a configured region to Classic for inverse water handoff. A region absent
	 *  from the current ACWM is already outside the active route set and succeeds. */
	bool RestoreConfiguredWaterRainRouteToClassic(const FAcWaterDigest& OwnershipRegionId,
		FWaterRainRouteHandleV1& OutHandle);
	bool CanRestoreConfiguredWaterRainRouteToClassic(
		const FAcWaterDigest& OwnershipRegionId) const;
	/** Same-owner recovery for an immediately failed visual transaction. It advances the
	 *  configured cursor directly when the just-frozen handle cannot be replayed. */
	bool EmergencySetConfiguredWaterRainRouteOwner(const FAcWaterDigest& OwnershipRegionId,
		EAcWaterRainRouteV1 NewRenderer, FWaterRainRouteHandleV1& OutHandle);
	bool UnregisterWaterRainRoute(const FWaterRainRouteHandleV1& Handle);
	bool TryConsumeWaterRainImpact(const FAcWaterMaskArtifact& Acwm,
		const FWaterRainRouteHandleV1& Handle, const FAcRainImpactEventV1& Impact);
	/** ADR 0031 P3B: drain newly-consumed rain impacts for a dedicated Water region. An event is
	 *  ADMITTED (and only then consumed via the exactly-once cursor) when it is live by the
	 *  canonical Weather clock, lands within the region base-surface band, resolves to the
	 *  handle's region, and there is remaining frame budget. A rejected event leaves the cursor
	 *  untouched (drainable later while live). Newest (highest ImpactId) first. */
	bool DrainWaterRainImpacts(const FWaterRainRouteHandleV1& Handle,
		float RegionBaseZcm, float SurfaceBandCm, int32& InOutRemainingBudget,
		TArray<FAcRainImpactEventV1>& OutNewImpacts);
	/** Activate the Classic renderer for every region in one validated ACWM. ADR 0031's
	 *  provider calls this before transferring individual regions to dedicated water. */
	bool ConfigureClassicWaterRainRoutes(
		TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> Acwm,
		FString& OutError);
	void ClearClassicWaterRainRoutes();

	/** ADR 0031 section 5 typed surface-response registration. Exactly one live handle may
	 *  exist per (region, owner epoch); a duplicate for a live region fails, invalid material
	 *  or inputs fail. UAcWaterDomain composes this on the dedicated commit. */
	bool RegisterWaterSurfaceV1(const FWaterSurfaceRegistrationDescV1& Desc,
		FWaterSurfaceResponseHandleV1& OutHandle);
	/** Idempotent. A stale serial/epoch is ignored without disturbing a newer registration. */
	bool UnregisterWaterSurfaceV1(const FWaterSurfaceResponseHandleV1& Handle);
	/** Bounded last-submitted (impact epoch, id) window for a live surface handle's region,
	 *  read by the per-frame neutral/base material binding in UAcWaterDomain. */
	bool GetWaterSurfaceRainCursorWindow(const FWaterSurfaceResponseHandleV1& Handle,
		uint64& OutImpactEpoch, uint64& OutLastImpactId) const;
	/** Bumped on every mutation of the rain-route cursors or the surface registrations, so a
	 *  caller holding many handles can tell that no window moved without querying each one. */
	uint64 GetWaterRainCursorWindowRevision() const { return WaterRainCursorWindowRevision; }
	/** True if any dedicated water surface handle is currently live. Guards the development
	 *  route-reload path from clobbering a transferred dedicated rain cursor. */
	bool HasLiveWaterSurfaceHandles() const { return WaterSurfaceRegistrations.Num() > 0; }
	/** True if this exact region already has a live surface handle. UAcWaterDomain preflights
	 *  this BEFORE transferring the rain route so a rejected duplicate never rolls a route that
	 *  another live handle owns back to Classic. */
	bool HasWaterSurfaceRegistration(
		const FAcWaterDigest& AcwmArtifactIdentity,
		const FAcWaterDigest& OwnershipRegionId) const;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcSurfaceResponseSnowResizeTest;
#endif
	// Push the current drivers into MPC_AcWeather's world instance. No-op (logs once) if the
	// MPC or world is unavailable, so a missing manifest leaves materials at their dry defaults.
	void WriteDrivers(class UWorld* World, float RainIntensity, float SnowfallRate,
		FVector2D Wind, bool bRainImpactsEnabled = true);
	// Reset the durable state and publish neutral (fully dry) drivers.
	void ClearDrivers();
	void ReleaseSurfaceResources();
	void PublishEnvironmentState(const FAcFrameContextV2& Ctx, bool bCoverageValid);
	// TickDomain phases, in tick order. None of them exits the tick; TickDomain keeps every
	// early return itself.
	void TickWaterRainRoutes();
	void AdvanceWetness(float RainIntensity, float Dt);
	void AdvanceSnowHistoryClock(const FAcFrameContextV2& Ctx, float Dt, float SnowfallRate);
	void UpdatePlayerSnowContacts(const FAcFrameContextV2& Ctx, bool bUltra,
		bool bSnowSimulationActive);
	void AdvanceSnowGroundBuffer(const FAcFrameContextV2& Ctx, float Dt, bool bUltra,
		bool bSnowfallActive, float SnowfallRate, bool bWinterTracks);
	void AdvanceDirectSnowCoverDepth(const FAcFrameContextV2& Ctx, float Dt,
		bool bSnowfallActive, float SnowfallRate);
	bool EnsureSnowResources(class UWorld* World, bool bUltra);
	bool ReanchorSnowWindow(class UWorld* World, uint32 CenterWord, float SnowfallRate);
	const TArray<uint8>* ResolveSnowSettlementGateTile(uint32 LandblockWord, bool& bOutBuilt);
	/** Builds at most one tile. bWholeWindow also covers the player's own 3x3 window, for a snowfall that has yet to start. */
	void PrewarmSnowSettlementGate(uint32 CenterWord, const FVector& AcLocalOrigin, bool bWholeWindow);
	/** While snow could fall here but does not, build its window's tiles ahead, so its first frame does not build all nine (#9431). */
	void PrewarmDrySnowWindow(const FAcFrameContextV2& Ctx, float Dt);
	void AdvanceSnow(class UWorld* World, float SnowfallRate, float FixedDt,
		const FVector2D& ReprojectOffset, const TArray<FLinearColor>& TrackSamples);
	float SamplePlayerSnowGate(const FAcFrameContextV2& Ctx);
	float SampleSnowGate(uint32 LandblockWord, const FVector& AcLocalOrigin);
	float SampleHistorySnowGate(uint32 LandblockWord, const FVector& AcLocalOrigin);
	void CollectTrackSamples(const FAcFrameContextV2& Ctx, TArray<FLinearColor>& OutTracks);
	void UpdateContactDemand(bool bUltra, bool bWinterFootprints = false);
	void ResetSnow();
	void PublishSnowBuffer();
	void CommitTerrainSnowWindowHistory();
	void RebaseTerrainSnowWindowIntegrals();
	void AdvanceTerrainSnowTile(uint32 LandblockWord, int32 WindowBlockX, int32 WindowBlockY);
	void UploadTerrainSnowHistorySeed();
	float RestoreTerrainSnowHistory(uint32 LandblockWord);
	bool IsLandblockInAnchoredSnowWindow(uint32 LandblockWord) const;
	float SampleTerrainSnowHistory(uint32 LandblockWord, const FVector& AcLocalOrigin) const;
	float SampleDrawnTerrainSnowDepth(uint32 LandblockWord, const FVector& AcLocalOrigin) const;
	void JournalTrailSegment(uint64 SourceKey, const FVector2D& StartCm,
		const FVector2D& EndCm, float RadiusCm);
	void MaintainTrailHistory();
	void ReplayTrailHistory(class UWorld* World);
	void UpdateStaticSnowHistory();
	void RefreshStaticSnowBindings();
	void RebuildStaticSpatialDesiredRegistrations();
	void AddStaticSpatialDesiredPlacement(const FAcStaticSnowPlacementSample& Placement);
	void RemoveStaticSpatialDesiredPlacement(const FAcStaticSnowPlacementSample& Placement);
	void ReconcileStaticSpatialRegistrations();
	bool IsStaticSpatialPlacementAdmitted(
		const FAcStaticSnowPlacementSample& Placement) const;
	void MaintainStaticSnowHistory();
	float ResolveStaticSnowGate(const FAcStaticSnowPlacementSample& Placement);
	void RebaseStaticSnowHistoryIntegrals();
	void RebaseDynamicSnowHistoryIntegrals();
	/**
	 * A snow gate input changed (the climate override or the season, #7913): settle the active window through the
	 * old gate, rebase every record's cursor so no earlier interval settles through the new gate, drop the cached
	 * gates and re-anchor. Depth is kept: fresh powder melts normally, nothing is reset.
	 */
	void FenceSnowGateChange(bool bSeasonChanged);
	/**
	 * Fence the snow history when the gates' inputs moved: the snow climate season (Winter or not; a cosmetic season
	 * change such as Default <-> Spring is none) or the ac.Surface snow climate override.
	 */
	void FenceSnowGateIfChanged(float SnowClimateOverride);
	/** Drop the season changes no lazy record's cursor predates, and keep at most MaxSeasonFences. */
	void PruneSeasonFences();
	static constexpr int32 MaxSeasonFences = 16;
	void UpdateDynamicSnowHistory(const FAcFrameContextV2& Ctx);
	void MaintainDynamicSnowHistory();
	void ClearSnowHistoryForTesting();
	void MaintainWaterRainRouteCursors(double CanonicalWeatherSeconds);
	uint64 AllocateWaterRainRouteGeneration();
	bool IsWaterRainImpactSubmitted(const FWaterRainRouteHandleV1& Handle,
		const FAcRainImpactEventV1& Impact) const;
	bool RegisterConfiguredClassicWaterRainRoutes(FString& OutError);
	void ReloadDevelopmentWaterRainRoutes();
	friend class FAcWaterRainRouteCursorTest;
	friend class FAcStaticSpatialRegistrationTest;
	friend class FAcStaticSnowBindingDeltaTest;
	friend class FAcShoreSnowSiteTest;
	friend class FAcSeasonSnowFenceTest;
	friend class FAcSeasonSpringWeatherIsolationTest;
	friend class FAcSeasonAutumnHandoffTest;
	friend class FAcSurfaceResponseDrawnSnowDepthTest;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<class UAcSeasonDomain> Season = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UAcWaterDomain> Water = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UAcWinterFootprints> WinterFootprints = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UAcAssetLibrary> Assets;
	UPROPERTY(Transient)
	TObjectPtr<class UAcWeatherDomain> Weather;
	UPROPERTY(Transient)
	TObjectPtr<class UMattekarRenditionSubsystem> RenditionSubsystem;
	UPROPERTY(Transient)
	TObjectPtr<class UAcWorldStreamer> Streamer;
	UPROPERTY(Transient)
	TObjectPtr<class UAcObjectMirror> Mirror;
	UPROPERTY(Transient)
	TObjectPtr<UAcEnvironmentInteractionDomain> EnvironmentInteraction;
	FEnvironmentContactDemandLeaseV1 ContactDemandLease;
	UPROPERTY(Transient)
	TObjectPtr<class UAcCharacterPresentationDomain> CharacterPresentation;
	/** Says how much fire the player holds, which keeps their carried snow off (#8687). */
	UPROPERTY(Transient)
	TObjectPtr<class UAcWeaponElementDomain> WeaponElements = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UTextureRenderTarget2D> SnowDepthA;
	UPROPERTY(Transient)
	TObjectPtr<class UTextureRenderTarget2D> SnowDepthB;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> SnowGate;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> SnowHistorySeed;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> SnowUpdateMID;
	TArray<uint8> SnowGateCpu;
	TMap<uint32, TArray<uint8>> SnowSettlementGateCache;
	float DryPrewarmRemainder = 0.0f;
	// Fixed session table keyed directly by the 16-bit landblock word (ADR 0016 P6A). Full-resolution
	// pixels remain GPU-local; bounded low-resolution CPU tiles survive every stream/revisit.
	TArray<float> TerrainSnowDepthHistory;
	TArray<double> TerrainSnowHistoryTotalIntegral;
	TArray<double> TerrainSnowHistoryFallIntegral;
	TArray<double> TerrainSnowHistoryDryIntegral;
	struct FAcTerrainSnowTile
	{
		TArray<uint8> Depth;
		double TotalIntegral = 0.0;
		double FallIntegral = 0.0;
		double DryIntegral = 0.0;
		double LastTouchedIntegral = 0.0;
	};
	TMap<uint32, FAcTerrainSnowTile> TerrainSnowTiles;
	double TerrainSnowTotalIntegral = 0.0;
	double TerrainSnowFallIntegral = 0.0;
	double TerrainSnowDryIntegral = 0.0;
	struct FAcStaticSnowHistory
	{
		float DepthM = 0.0f;
		float Published = -1.0f;
		double TotalIntegral = 0.0;
		double FallIntegral = 0.0;
		double DryIntegral = 0.0;
		double LastSeenIntegral = 0.0;
		bool bBound = false;
	};
	TMap<uint64, FAcStaticSnowHistory> StaticSnowHistory;
	TArray<FAcStaticSnowPlacementSample> BoundStaticSnowPlacements;
	TMap<uint64, int32> BoundStaticSnowPlacementIndices;
	TSet<uint64> BoundStaticSnowKeys;
	TArray<uint64> StaticInactiveQueue;
	int32 StaticInactiveHead = 0;
	int32 StaticUpdateCursor = 0;
	uint64 StaticBindingsRevision = 0;
	/** Each landblock's snow climate, a kilobyte. It depends on the terrain, the season and the climate override, not on
	 *  what has streamed in, so new placements keep it: a rebuild reads nine landblocks' terrain. */
	TMap<uint32, TArray<uint8>> StaticSnowGateCache;
	/** The terrain those tiles were read from (UAcWorldStreamer::GetTerrainSourceRevision). */
	uint64 StaticSnowGateTerrainRevision = 0;
	TMap<uint64, FAcEnvironmentSpatialRegistrationHandleV1>
		StaticSpatialRegistrationHandles;
	TMap<uint64, FAcEnvironmentSpatialRegistrationV1> StaticSpatialDesiredRegistrations;
	TMap<uint64, uint32> StaticSpatialDesiredGroupReferences;
	TSet<uint64> ActiveStaticSpatialGroupKeys;
	uint64 StaticSpatialServiceGeneration = 0;
	uint64 StaticSpatialDesiredBindingsRevision = 0;
	uint64 StaticSpatialReconciledBindingsRevision = 0;
	uint64 StaticSpatialRejectionCount = 0;
	uint64 StaticSpatialCapOmissionCount = 0;
	uint64 StaticSpatialCapOmittedPlacementCount = 0;
	uint32 StaticSpatialCapOmissionLogBucket = 0;
	bool bStaticSpatialReconcilePending = true;
	struct FAcDynamicSnowHistory
	{
		float DepthM = 0.0f;
		float Published = -1.0f;
		uint8 PublishedMode = 255;
		bool bPublishedSheltered = false;
		bool bPublishedCoverageHeight = true;
		TWeakObjectPtr<AActor> PublishedActor;
		double TotalIntegral = 0.0;
		double FallIntegral = 0.0;
		double DryIntegral = 0.0;
		double LastSeenIntegral = 0.0;
		bool bEstablished = false;
		bool bActive = false;
	};
	TMap<uint64, FAcDynamicSnowHistory> DynamicSnowHistory;
	TSet<uint64> ActiveDynamicSnowKeys;
	TArray<uint64> DynamicInactiveQueue;
	int32 DynamicInactiveHead = 0;
	uint32 DynamicBridgeEpoch = 0;
	float DynamicUpdateRemainder = 0.0f;
	bool bDynamicHistoryIndoors = false;
	float LastSnowClimateOverride = -1.0f;
	/** A season change: the snow-history integrals at it and the season (EAcSeason) that held before it. */
	struct FAcSnowSeasonFence
	{
		double TotalIntegral = 0.0;
		double FallIntegral = 0.0;
		double DryIntegral = 0.0;
		uint8 SeasonBefore = 0;
	};
	/** Season changes in weather-time order; a stale terrain tile splits its lazy catch-up at each (#7913). */
	TArray<FAcSnowSeasonFence> SeasonFences;
	/** The snow climate season (UAcSeasonDomain::GetSnowClimateSeason) the current snow gates were built for. */
	uint8 SnowGateSeason = 0;
	struct FAcSnowTrailSegment
	{
		uint32 LandblockWord = 0;
		uint64 SourceKey = 0;
		FVector2D StartCm = FVector2D::ZeroVector;
		FVector2D EndCm = FVector2D::ZeroVector;
		float RadiusCm = 0.0f;
		double BornIntegral = 0.0;
		double PressureFadeIntegral = -1.0;
	};
	TArray<FAcSnowTrailSegment> TrailHistory;
	double LastTrailMaintenanceIntegral = 0.0;
	uint32 TrailCapacityPressureCount = 0;
	struct FWaterRainRouteCursorV1
	{
		uint64 ImpactEpoch = 0;
		uint64 LastConsumedImpactId = 0;
		TSet<uint64> ConsumedImpactIds;
		uint64 RouteGeneration = 0;
		EAcWaterRainRouteV1 Renderer = EAcWaterRainRouteV1::TerrainClassic;
		double InactiveSinceWeatherSeconds = -1.0;
		bool bActive = false;
	};
	TMap<FWaterRainRouteKeyV1, FWaterRainRouteCursorV1> WaterRainRouteCursors;
	/** See GetWaterRainCursorWindowRevision. Every write to WaterRainRouteCursors or
	 *  WaterSurfaceRegistrations bumps it. */
	uint64 WaterRainCursorWindowRevision = 1;
	TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> WaterRainMasks;
	TMap<FAcWaterDigest, FWaterRainRouteHandleV1> ClassicWaterRainRouteHandles;
	// One live surface-response registration per (ACWM identity, region). Validity is owner
	// epoch + serial; the rest is provenance/diagnostics. No UObject here -- Water owns the MID.
	struct FWaterSurfaceRegistrationV1
	{
		uint64 OwnerEpoch = 0;
		uint64 RegistrationSerial = 0;
		uint64 StreamGeneration = 0;
		uint64 PresentationGeneration = 0;
		FString ProviderCandidateId;
		FString PackId;
		FWaterRainRouteHandleV1 RainRouteCursor;
	};
	TMap<FWaterRainRouteKeyV1, FWaterSurfaceRegistrationV1> WaterSurfaceRegistrations;
	uint64 NextWaterSurfaceRegistrationSerial = 1;
	uint64 NextWaterRainRouteGeneration = 1;
	double LastWaterRainRouteWeatherSeconds = 0.0;
	bool bWaterRainRoutesNeedRegistration = false;
	FAcEnvironmentPresentationPublisherV1 EnvironmentStatePublisher;
	FAcEnvironmentSpatialServiceV1 EnvironmentSpatialService;
	// Preserved across transient unsettled reads so the next coherent out-of-world frame remains
	// an explicit ADR 0029 generation boundary even after the snapshot was already neutralized.
	bool bLastPublishedFrameInWorld = false;

	// Durable wetness state (ADR 0016 section 4): distinct from the live rain intensity, with
	// asymmetric wet-up/dry-down so a surface stays damp after the rain stops.
	float Wetness = 0.0f;
	float SnowCoverDepth = 0.0f;
	// Conservative maximum possible depth anywhere in the local accumulation window. Unlike
	// SnowCoverDepth (which samples the player gate), this keeps the GPU simulation awake until
	// every texel is guaranteed to have melted, then lets the full-resolution pass go dormant.
	float SnowDepthUpperBound = 0.0f;
	FLinearColor PlayerSnowFootL = FLinearColor::Transparent;
	FLinearColor PlayerSnowFootR = FLinearColor::Transparent;
	FLinearColor PlayerSnowKneeL = FLinearColor::Transparent;
	FLinearColor PlayerSnowKneeR = FLinearColor::Transparent;
	FLinearColor PlayerSnowTrailStartL = FLinearColor::Transparent;
	FLinearColor PlayerSnowTrailEndL = FLinearColor::Transparent;
	FLinearColor PlayerSnowTrailStartR = FLinearColor::Transparent;
	FLinearColor PlayerSnowTrailEndR = FLinearColor::Transparent;
	TArray<FAcPendingSnowFootContact> PendingPlayerFootContacts;
	FPresentationSourceEpochV1 LastSnowContactSourceEpoch;
	uint64 LastSnowContactGeneration = 0;
	FVector2D LastCommittedTrackL = FVector2D::ZeroVector;
	FVector2D LastCommittedTrackR = FVector2D::ZeroVector;
	bool bHaveLastCommittedTrackL = false;
	bool bHaveLastCommittedTrackR = false;
	float SnowStepRemainder = 0.0f;
	float SnowStartupScrubRemaining = 0.0f;
	bool bSnowStartupScrubCompleted = false;
	float TerrainHistoryCommitRemainder = 0.0f;
	uint32 SnowAnchorWord = 0;
	int32 SnowMinBlockX = 0;
	int32 SnowMinBlockY = 0;
	int32 SnowTexelsPerBlock = 0;
	int32 SnowBufferResolution = 0;
	bool bHaveSnowAnchor = false;
	bool bSnowUltra = false;
	bool bSnowGroundBufferTier = false;
	bool bSnowSimulationAwake = false;
	// Warn at most once when the MPC is absent, so a missing manifest is not spammed per frame.
	bool bWarnedNoMpc = false;
	bool bSurfaceDetailEnabled = true;
};
