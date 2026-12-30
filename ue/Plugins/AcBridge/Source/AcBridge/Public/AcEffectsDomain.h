#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/TimerHandle.h"
#include "AcDomain.h"
#include "AcCharacterPresentationDomain.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcParticles.h"
#include "AcNativeParticleState.h"
#include "AcNativeParticleHistory.h"
#include "AcParticleCells.h"
#include "AcNativeParticleEvents.h"
#include "AcEffectsDomain.generated.h"

class ASkeletalMeshActor;
class AActor;
class UAcAssetLibrary;
class UAcStaticParticleComponent;
class UAcBridgeSubsystem;
class UAcObjectMirror;
class UAcLegacyViewDomain;
class UAcSetupLightService;
class ULightComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UMeshComponent;
class UMattekarRenditionSubsystem;
class IMattekarRenditionParticipant;
class FAcEffectsRenditionParticipant;
class UAcSurfaceResponseDomain;
class UAcEnvironmentInteractionDomain;
class UAcWaterDomain;
class UAcWeaponElementDomain;
class UAcSpellEffectDomain;
class UNiagaraComponent;
class UNiagaraSystem;
struct FAcEnvironmentPresentationState;
struct FAcEnvironmentContactFrame;
struct FAcEnvironmentSpatialSampleV1;
struct FAcAnimatedObjectPresentationFrameV1;
struct FAcObjectAttachmentV1;
enum class EAcWeatherEffectsQualityV1 : uint8;
enum class EAcTerrainFootingV1 : uint8;

struct FScriptEffectEventV1
{
	FPresentationSourceEpochV1 SourceEpoch;
	uint64 ObjectEpoch = 0;
	uint64 ActorHostGeneration = 0;
	uint64 ScriptEventSequence = 0;
	uint64 SourceFrameIndex = 0;
	uint32 ObjectId = 0;
	uint32 ScriptId = 0;
};

struct FScriptEffectEventFrameV1
{
	FPresentationSourceEpochV1 SourceEpoch;
	uint64 RingGeneration = 1;
	uint64 SequenceBefore = 0;
	uint64 SequenceAfter = 0;
	uint64 SourceFrameIndex = 0;
	uint32 Dropped = 0;
	bool bDiscontinuity = false;
	TArray<FScriptEffectEventV1> Events;
};

enum class EAcEffectsEnvironmentSeamStateV1 : uint8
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
 * ADR 0029 P3 read-only effects seam diagnostics (mirrors the water intake foundation).
 * This is not an effect field and implies no contact demand -- it only records coherent
 * child consumption of the shared environmental-presentation seam.
 */
struct FAcEffectsEnvironmentSeamStatsV1
{
	uint64 EnvironmentStateGeneration = 0;
	uint64 ContactGeneration = 0;
	uint64 SourceFrameIndex = 0;
	// World identity of the last observation. Effects consumes the prior frame (it ticks before the
	// seam publishers), so the getter revalidates against these epochs -- which are stable across a
	// normal tick -- rather than the per-frame generation/source-frame, which legitimately advance.
	uint32 BridgeEpoch = 0;
	uint64 WorldEpoch = 0;
	uint32 TeleportSequence = 0;
	uint64 CoherentFrameCount = 0;
	uint64 InvalidEnvironmentFrameCount = 0;
	uint64 InvalidContactFrameCount = 0;
	uint64 DiscontinuityFrameCount = 0;
	uint64 IncompleteFrameCount = 0;
	uint64 SourceMismatchFrameCount = 0;
	uint32 ObservedMoverCount = 0;
	EAcEffectsEnvironmentSeamStateV1 State = EAcEffectsEnvironmentSeamStateV1::Unavailable;
	bool bCoherent = false;
};

/** One authored contact-burst system per class; the value (minus one) indexes the system table. */
enum class EAcEnvironmentalContactParticleClassV1 : uint8
{
	None,
	Dust,
	Ash,
	Leaves,
	Wet,
	Snow,
	Mud,
	Water,
	Grass,
};

/** What one footfall throws up: the burst family plus the ground's albedo for dust-like kicks. */
struct FAcFootstepEffectV1
{
	EAcEnvironmentalContactParticleClassV1 Class = EAcEnvironmentalContactParticleClassV1::None;
	FLinearColor Tint = FLinearColor::White;
};

/**
 * Detects the moment a walking foot lands from its height relative to the body. A plant is the
 * sample where a descending foot stops descending while near the lowest height it has reached
 * recently; the floor estimate drifts upward so slopes and stance changes re-baseline it.
 */
struct FAcFootPlantDetectorV1
{
	static constexpr float DescendingCmPerSecond = 25.0f;
	static constexpr float SettledCmPerSecond = 8.0f;
	static constexpr float PlantBandCm = 7.0f;
	static constexpr float FloorRiseCmPerSecond = 30.0f;
	static constexpr float RefractorySeconds = 0.2f;
	// Walking a grade keeps vertical speed near constant; a jump or fall changes it at about
	// gravity (980 cm/s^2).
	static constexpr float GroundFollowMaxVerticalAccelCmPerSecond2 = 400.0f;

	float PreviousHeightCm = 0.0f;
	float FloorCm = 0.0f;
	double PreviousSeconds = 0.0;
	double LastPlantSeconds = -1.0;
	bool bHavePrevious = false;
	bool bDescending = false;

	/** Feed one sample; returns true on the sample that is a plant. bMayPlant false (this foot
	 *  is not the lower one) lets a stalled descent end without counting as a landing. */
	bool Advance(float HeightCm, double NowSeconds, bool bMayPlant = true);
	void Reset() { *this = FAcFootPlantDetectorV1(); }

	/** A landing foot is the lower of the two, allowing for the rise the travel slope predicts
	 *  between them (uphill and stair landings sit above the stance foot). A swinging foot that
	 *  stalls mid-descent is never the lower foot, so it cannot plant. The slope allowance is
	 *  trusted only while bGroundFollowing: airborne vertical motion is not a grade. */
	static bool IsLandingFoot(const FVector& FootCm, const FVector* OtherFootCm,
		const FVector& BodyVelocityCmPerSecond, bool bGroundFollowing);

	/** Whether the body's vertical speed is steady enough to be following the ground. */
	static bool IsGroundFollowing(float PreviousVerticalCmPerSecond, float VerticalCmPerSecond,
		float DeltaSeconds);
};

/** ADR 0029 P3C-P3D bounded Effects-owned environmental-particle diagnostics. */
struct FAcEnvironmentalContactParticleStatsV1
{
	uint64 LastContactGeneration = 0;
	uint64 LastSourceFrameIndex = 0;
	uint64 EmittedCount = 0;
	uint64 DuplicateGenerationCount = 0;
	uint64 SpatialRejectCount = 0;
	uint64 ClassificationRejectCount = 0;
	uint64 CadenceSuppressedCount = 0;
	uint64 PoolCapacityDropCount = 0;
	uint64 AssetLoadFailureCount = 0;
	uint64 WindDrivenComponentUpdateCount = 0;
	uint64 WindNeutralInputFrameCount = 0;
	/** Player footfalls emitted on a detected plant vs on the cadence fallback. */
	uint64 PlantEmissionCount = 0;
	uint64 FallbackEmissionCount = 0;
	/** Issue #1581: footfalls the wading wake took over (the foot is submerged and the Water
	 *  domain is drawing the wake), and whether the bow spray is running. */
	uint64 WadingSuppressedFootfallCount = 0;
	bool bWadingSprayActive = false;
	uint32 PoolSize = 0;
	uint32 LastWindDrivenComponentCount = 0;
	FVector LastResolvedWindVelocityCmPerSecond = FVector::ZeroVector;
	bool bDemandActive = false;
	bool bAssetsReady = false;
};

/** One scripted sky object Original View runs natively (#5681): its row slot, Setup and world frame. */
struct FAcSkyParticleRoot
{
	uint32 Slot = 0;
	uint32 SetupId = 0;
	FTransform Transform = FTransform::Identity;
	bool bAfterLandscape = false;
	float Opacity = 1.0f;
};

/**
 * Sole owner of Classic particle, authored-light, and dissolve components.
 * CharacterPresentation publishes typed hook events; this domain validates
 * their epoch and actor-host identity before mutating effect components.
 */
UCLASS()
class ACBRIDGE_API UAcEffectsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	bool DrawsCharacterScene() const override { return true; }
	virtual void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }

	/** Fade a character the camera has come close to, and everything it holds. */
	void SetCameraDissolve(uint32 ObjectId, float Dissolve);
	// bOutdoor selects ac.LightIntensityScaleOutdoor (outdoor landcell objects and landscape
	// building/scenery setups) over ac.LightIntensityScale; see the cvar comments. A light a
	// creature carries is never a fixture, so it keeps its light by day (#3010).
	// SourceCellId: the interior cell a static placement stands in (0: none; #4225). PlacementModelId: the
	// model the actor places when it is not SetupId (a bare part lit as its setup, #4427; 0: SetupId).
	void AttachSetupLights(AActor* Actor, uint32 SetupId, bool bActive = true,
		TArray<TWeakObjectPtr<ULightComponent>>* OutComponents = nullptr, bool bOutdoor = false,
		bool bFixtureHousing = false, bool bCreatureLight = false, uint32 SourceCellId = 0,
		uint32 PlacementModelId = 0);
	/** Apply the housing treatment again to a fixture whose meshes arrived after its light. */
	void RefreshFixtureHousing(AActor& Actor);
	/** Diagnostics (ac.OlthoiLights): one line per setup light standing in each of Cells. */
	void DescribeCellLights(const TSet<uint32>& Cells, TMap<uint32, TArray<FString>>& OutLines) const;
	/** Whether a fixture's own light (a candle's, a torch's; not a bare light marker) stands within RadiusCm. */
	bool HasFixtureLightNear(const FVector& Location, float RadiusCm) const;
	// Supplying bOutPending leaves retry coordination with the caller. Streamer callers
	// without it are retried by this domain until runtime construction is no longer pending.
	void AttachParticleEmitters(AActor* Actor, uint32 SetupId,
		TArray<TWeakObjectPtr<UAcParticleComponent>>* OutComponents = nullptr,
		bool* bOutPending = nullptr);
	/** Play an installed DAT program for a placement without a retail emitter capture. */
	UAcStaticParticleComponent* AttachStaticParticleProgram(AActor* Actor, uint32 SetupId,
		uint32 ParentCellId, bool bExamination = false, const FTransform* PlacementTransform = nullptr,
		bool bPlacedObject = false, uint32 NativeObjectId = 0);
	void VisitOriginalViewStaticParticles(const FVector& Camera, TFunctionRef<bool(uint32)> IsVisibleCell,
		TFunctionRef<void(uint32, const FAcParticleCard&)> Visit) const;
	void VisitOriginalViewPlacedParticles(const FPresentationSourceEpochV1& Source, const FVector& Camera,
		TFunctionRef<bool(uint32)> IsVisibleCell, TFunctionRef<void(uint32, const FAcParticleCard&)> Visit) const;
	/** The native sky's scripted objects this frame (re/wire/native-region-sky.md "Sky particles"). Each runs its
	 *  Setup's default script on the shared static program, with no cell or distance gate, and is never presented
	 *  in the scene: Original View draws its cards. A root missing from the list retires its program. */
	void SetOriginalViewSkyRoots(UWorld& World, TConstArrayView<FAcSkyParticleRoot> Roots);
	void ClearSkyParticleRoots();
	void VisitOriginalViewSkyParticles(const FVector& Camera, bool bAfterLandscape,
		TFunctionRef<void(uint32, const FAcParticleCard&)> Visit) const;
	const FScriptEffectEventFrameV1& GetScriptEventFrame() const { return ScriptEventFrame; }
	FString GetNativeParticleStats() const;
	FString GetNativeParticleOwnerStats(uint32 ObjectId, const FAcCoherentPresentationFrameV1& Frame) const;
	FString GetNativeParticleEventHistory(int32 Limit) const;
	/** This frame's retained native census (the weapon element domain, ticking after, reads it). */
	const FAcNativeParticleState& GetNativeParticles() const { return NativeParticles; }
	const FAcParticleViewSettings& GetParticleViewSettings() const { return ParticleViewSettings; }
	const FVector& GetAirborneParticleWind() const { return AirborneParticleWind; }
	/** The particle view camera, sampled before this world's actors tick each frame (independent of
	 *  bridge frame dispatch) for every emitter and sleeping owner. False when no camera is available
	 *  (no local player yet) or the sample is stale -- a frame this domain did not observe must not be
	 *  served, and the caller then samples the camera itself. */
	bool GetParticleViewCamera(FVector& OutCamPos) const
	{
		if (const USceneComponent* Override = ParticleViewOverride.Get())
		{
			OutCamPos = Override->GetComponentLocation();
			return true;
		}
		OutCamPos = ParticleViewCameraPos;
		return bParticleViewCameraValid && GFrameCounter - ParticleViewCameraFrame <= 1;
	}
	/** Face and cull the particles from Viewer instead of the player's camera while it lives (a capture tool's camera:
	 *  retail's billboards are turned toward one viewer, so a picture from elsewhere sees them edge-on); null restores
	 *  the player's camera. */
	void SetParticleViewOverride(const USceneComponent* Viewer)
	{
		ParticleViewOverride = Viewer;
		InvalidateNativePresentation();
	}
	/** A program that slept because every retained emitter lies beyond its distance cap asks to be
	 *  woken once the camera has moved far enough that one could be in range again. */
	void RegisterDistanceSleeper(UAcStaticParticleComponent* Program);
	void UnregisterDistanceSleeper(UAcStaticParticleComponent* Program);
	bool IsParticleCellEligible(uint32 CellId) const { return ParticleCells.IsEligible(CellId); }
	/** ADR 0029 P3 read-only seam intake diagnostics, revalidated against both live owners. */
	FAcEffectsEnvironmentSeamStatsV1 GetEnvironmentSeamStats() const;
	const FAcEnvironmentalContactParticleStatsV1& GetEnvironmentalContactParticleStats() const
	{
		return EnvironmentalContactParticleStats;
	}
	/** #8391 / #8504: the top of the first drawn world-static surface under a contact, traced from a step above it;
	 *  bOutTerrain when that surface is the terrain. Unset when nothing is under it. */
	static TOptional<double> TraceEnvironmentalContactGround(const UWorld& World,
		const FVector& ContactAbsoluteCm, bool& bOutTerrain);
	/** Unwrap a bound material that is one of OUR transient dissolve overrides back to the material
	 *  it replaced. Anything that CACHES what a mesh slot is wearing must key from the real material,
	 *  or it bakes a frozen fade (and its unbound albedo) into a lasting binding.
	 *  Returns Bound unchanged when it is not one of ours, and NULLPTR when it is one of ours whose
	 *  source is no longer known -- callers must leave such a slot untouched and retry later. */
	UMaterialInterface* ResolveDissolveOriginal(UMaterialInterface* Bound) const;
	/** Whether Bound is one of our transient dissolve overrides, resolvable or not. */
	bool IsDissolveOverride(UMaterialInterface* Bound) const;
	/** Replace the underlying material a live dissolve override stands in for (e.g. a landblock
	 *  weather wrapper rebind) without replacing the slot's fade MID, syncing the new source's
	 *  parameters onto the live fade MID so the actor never flashes opaque for a frame (#9062).
	 *  Returns true when the slot wore one of our live dissolve MIDs and was updated in place. */
	bool RebaseDissolveOriginal(UMeshComponent& Component, int32 SlotIndex,
		UMaterialInstanceDynamic& NewOriginal);
	/** ResolveDissolveOriginal for callers outside the bridge domains -- the Holtburg fixture
	 *  components, which bank a mesh slot's material and rebind it later. Returns Bound unchanged
	 *  when there is no live effects domain to ask. */
	static UMaterialInterface* ResolveStableMaterial(
		const UObject* WorldContext, UMaterialInterface* Bound);
	/** Walk the native particles again on the next tick even if the client frame has not moved: which emitters the
	 *  weapon element domain draws instead changed (the element table was reloaded, #3571). */
	void InvalidateNativePresentation() { NativePresentationKey.bValid = false; }
	/** InvalidateNativePresentation for a component outside the domains whose answer to "does this actor draw its own
	 *  effect in place of the native rows" just changed (a campfire, a fountain's spout, a world portal): the rows give
	 *  way or come back on the next tick rather than the next client frame (#4327). */
	static void InvalidateNativePresentationFor(const UObject& WorldContext);
	/** The effects domain of WorldContext's bridge, or null (an isolated world has none). */
	static UAcEffectsDomain* Find(const UObject& WorldContext);
	/** True while some live emitter of server object ObjectId draws a native row now: what a fire owner on a server
	 *  object follows where a placed twin follows its program's emitters (IsLit, IsBeyondViewDistance), and what its
	 *  kit's flame stands in for (#4615). The client's census keeps these rows while an owner hides them. */
	bool DrawsNativeRows(uint32 ObjectId) const;

private:
	friend class FAcNativeFlameRowsTest;
	/** DrawsNativeRows over one census owner, seen from Viewer: the native walk's own tests for a drawn row. */
	static bool DrawsRows(const FAcNativeParticleOwner& Owner, const FVector& Viewer, const FIntVector& WorldOrigin);
	friend class FAcEffectsContactPuffDriftTest;
	friend class FAcBronzeDoorTest;
	friend class FAcFrontSurfaceFadeTest;
	friend class FAcObjectMirrorHeldObjectsTest;
	friend class FAcTranslucentActorWeatherTest;
	friend class FAcPartDissolveTest;
	friend class FAcStaticParticleProgramTest;
	friend class FAcStaticParticleSchedulingTest;
	friend class FAcStaticParticleDistanceTest;
	friend class FAcEffectsRenditionParticipant;
	void RegisterRenditionParticipant();
	void UnregisterRenditionParticipant();
	void GetRenditionResidentKeys(TArray<uint64>& OutKeys) const;
	bool CaptureRenditionContinuity(TArray<uint8>& OutBytes) const;
	void CommitRenditionGeneration(uint64 Generation);
	void TickNativeParticles(const FAcFrameContextV2& Ctx, bool bVisible);
	void UpdateParticleViewSettings(const FAcFrameContextV2& Ctx);
	void UpdateParticleViewCamera();
	/** Pre-actor-tick hook: camera sample plus distance-sleeper wakes. A distance sleeper has no
	 *  tick of its own, so its wake cannot depend on a bridge frame settling this tick. */
	void OnWorldPreActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	FDelegateHandle WorldPreActorTickHandle;
	FAcParticleViewSettings ParticleViewSettings;
	FVector ParticleViewCameraPos = FVector::ZeroVector;
	uint64 ParticleViewCameraFrame = 0;
	bool bParticleViewCameraValid = false;
	TWeakObjectPtr<const USceneComponent> ParticleViewOverride;
	FAcParticleCells ParticleCells;
	void ClearNativeParticlePrimitives();
	void SuppressLegacyParticles(uint32 ObjectId);
	void TickPendingStaticParticles();
	struct FPendingStaticParticles
	{
		uint32 SetupId = 0;
		double NextAttempt = 0;
	};
	friend class FAcStaticParticleRetryTest;
	static bool FinishStaticParticleAttempt(FPendingStaticParticles& Retry,
		const TArray<TWeakObjectPtr<UAcParticleComponent>>& Components, bool bPending);
	TMap<TWeakObjectPtr<AActor>, FPendingStaticParticles> PendingStaticParticles;
	TArray<TWeakObjectPtr<UAcStaticParticleComponent>> StaticParticlePrograms;
	int32 StaticParticleProgramPruneAt = 64;
	uint32 WokenParticleCellRevision = 0;
	/** Resume sleeping programs whose parent cell became eligible since the last pass. */
	void UpdateParticleCellAdmission(const FAcFrameContextV2& Ctx);
	void WakeStaticParticleProgramsForCells();
	/** Programs sleeping beyond the distance cap; only camera movement can bring one back into range. */
	TArray<TWeakObjectPtr<UAcStaticParticleComponent>> DistanceSleepingPrograms;
	FVector LastDistanceWakeCamPos = FVector::ZeroVector;
	bool bLastDistanceWakeCamValid = false;
	/** The cap inputs the sleepers were last evaluated against; a change wakes them all once. */
	float LastDistanceWakeCullM = -1.0f;
	int32 LastDistanceWakeRendition = -1;
	/** Resume distance sleepers the camera has moved far enough towards since they slept. */
	void WakeStaticParticleProgramsForView();
	FAcNativeParticleState NativeParticles;
	FAcParticleEventCursor NativeParticleCursor;
	uint32 NativeParticleBridgeEpoch = 0;
	UPROPERTY(Transient)
	TObjectPtr<AActor> NativeParticlePoolActor;
	struct FNativeParticlePrimitiveSlot
	{
		TWeakObjectPtr<UAcParticlePrimitive> Primitive;
		uint32 GfxId = 0;
		uint32 SelectedGfxId = 0;
		/** A parent-local row on a static item actor rides the actor it is drawn on (#3357), and one on a character rides
		 *  its drawn body (#4999): the row and its emitter's child origin in the client root's frame (a character's newest
		 *  pose), re-applied to the actor every tick. */
		TWeakObjectPtr<const AActor> FollowActor;
		FTransform RowInRoot = FTransform::Identity;
		FVector ChildInRoot = FVector::ZeroVector;
		FVector SortCenter = FVector::ZeroVector;
		EAcParticleFacingMode Facing = EAcParticleFacingMode::Fixed;
		float Alpha = 0.0f;
	};
	TMap<uint64, FNativeParticlePrimitiveSlot> NativeParticlePrimitives;
	/** Slots the last full walk drew against an actor; refreshed on the ticks the walk is skipped. */
	TArray<uint64> FollowedNativeParticles;
	/** Re-present the followed rows against their actors' current transforms (the actor moves every tick). */
	void PresentFollowedNativeParticles(const FVector& Viewer);
	/** Each world portal's hue from its live native swirl (#8329: a swirl past its reach keeps its hue). */
	void UpdateNativePortalAppearances(bool bDrawing, const FVector& Viewer, const FIntVector& WorldOrigin);
	TArray<TWeakObjectPtr<UAcParticlePrimitive>> FreeNativeParticlePrimitives;
	/** Every input the native presentation walk reads. While the next tick's key equals the
	 *  one the last full walk ran with, and that walk left no row pending a visual, the walk
	 *  would reproduce the primitives it already left, so it is skipped. Invalidated wherever
	 *  the primitives are cleared. */
	struct FNativePresentationKey
	{
		uint64 FrameIndex = 0;
		uint32 BridgeEpoch = 0;
		FVector Viewer = FVector::ZeroVector;
		FVector AirVelocity = FVector::ZeroVector;
		FIntVector WorldOrigin = FIntVector::ZeroValue;
		FAcParticleViewSettings ViewSettings;
		bool bViewer = false;
		bool bVisible = false;
		bool bAccepted = false;
		bool bWeaponElements = false;
		bool bSpellEffects = false;
		bool bCreatureEffects = false;
		bool bGlowCardsShown = false;
		/** The camera's fades summed: one still easing re-presents its body's effects under a still camera. */
		float CameraDissolve = 0.0f;
		bool bValid = false;
		bool Matches(const FNativePresentationKey& Other) const;
	};
	FNativePresentationKey NativePresentationKey;
	FVector AirborneParticleWind = FVector::ZeroVector;
	uint32 NativeVisibleRows = 0;
	uint32 NativePendingRows = 0;
	uint32 NativeMissingRows = 0;
	struct FEffectActorState
	{
		uint64 ObjectEpoch = 0;
		uint64 ActorHostGeneration = 0;
		uint32 SetupId = 0;
		bool bSetupLightsActive = false;
		// Its setup lights were attached with the placed-lamp treatment: not a creature, nor an item a creature holds.
		bool bFixtureHousing = false;
		// These setup lights have the flying object's rules (UAcSetupLightService::ApplyMissileRules).
		bool bMissileLights = false;
		// Its setup lights follow the exterior night schedule (#3010); its setup flames go dark
		// by day with them, at the fixture's own point in the dusk window.
		bool bExteriorSchedule = false;
		float DuskFraction = 0.0f;
		bool bSetupParticlesPending = false;
		bool bManagedParticleSource = false;
		uint8 SetupParticleRetryCount = 0;
		double NextSetupParticleRetryAt = 0.0;
		TArray<TWeakObjectPtr<ULightComponent>> SetupLights;
		// The colour a Remastered element effect gives its setup lights (a set's tint, #3366), transparent while they
		// keep their own; SetupLightColors holds their own, captured as the tint begins.
		FLinearColor SetupLightTint{FLinearColor::Transparent};
		TArray<FLinearColor> SetupLightColors;
		// A Remastered element effect draws the weapon's light itself (#3370), so its setup lights stay dark.
		bool bSetupLightsReplaced = false;
		TArray<TWeakObjectPtr<UAcParticleComponent>> SetupParticles;
	};
	struct FPlacedParticleOwner
	{
		TWeakObjectPtr<UAcStaticParticleComponent> Program;
		uint64 ObjectEpoch = 0;
		uint64 ActorHostGeneration = 0;
	};
	TMap<uint32, FPlacedParticleOwner> PlacedParticleOwners;
	struct FSessionParticleOwner
	{
		FPlacedParticleOwner Lifetime;
		uint32 Serial = 0;
		double Updated = 0.0;
		uint32 WielderId = 0;
		uint32 HoldingLocation = 0;
		uint32 WieldPlacement = 0;
		bool HasSameMount(const FAcObjectAttachmentV1* Attachment, uint32 Placement) const;
	};
	struct FPendingParticleEvent
	{
		FAcNativeParticleEvent Event;
		double Received = 0.0;
	};
	TMap<uint32, FSessionParticleOwner> SessionParticleOwners;
	friend class FAcDynamicParticleProgramTest;
	friend class UAcStaticParticleComponent;
	FAcNativeParticleHistory NativeParticleHistory;
	TArray<FPendingParticleEvent> PendingParticleEvents;
	FPresentationSourceEpochV1 SessionParticleSource;
	uint64 SessionParticleSequence = 0;
	uint32 NextSessionParticleOwner = 0;
	uint64 DroppedSessionParticleEvents = 0;
	void ClearSessionParticlePrograms();
	bool TickSessionParticlePrograms(const FAcFrameContextV2& Context, bool bDrawnActorPose);
	FSessionParticleOwner* StartSessionParticleProgram(const FAcFrameContextV2& Context,
		const FAcAnimatedObjectPresentationFrameV1& Entry, const FAcObjectAttachmentV1* Attachment,
		bool bDrawnActorPose, double Now);
	FPresentationSourceEpochV1 PlacedParticleSource;
	struct FSkyParticleOwner
	{
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<UAcStaticParticleComponent> Program;
		uint32 SetupId = 0;
		bool bAfterLandscape = false;
		float Opacity = 1.0f;
	};
	TMap<uint32, FSkyParticleOwner> SkyParticleOwners;
	friend class FAcOriginalViewSkyRootReuseTest;
	bool HasSetupDefaultScript(const AcObject& Object) const;
	bool HasPlacedParticleProgram(const AcObject& Object) const;
	bool HasSessionDefaultProgram(const AcObject& Object) const;
	void UpdatePlacedParticlePrograms(const FAcFrameContextV2& Context, bool bDrawPrimitives);
	void ClearPlacedParticlePrograms();
	static void DestroyPlacedParticleProgram(UAcStaticParticleComponent& Program);
	static bool HasActorParticleReplacement(const AActor& Actor);
	struct FScriptObjectLifetime
	{
		uint64 ObjectEpoch = 0;
		uint64 ActorHostGeneration = 0;
	};
	struct FAcActiveDissolve
	{
		uint32 ObjectId = 0;
		float From = 0.0f;
		float To = 0.0f;
		float Duration = 0.0f;
		float Elapsed = 0.0f;
	};
	struct FAcDissolveSlot
	{
		TWeakObjectPtr<UMeshComponent> Comp;
		int32 Index = 0;
		TWeakObjectPtr<UMaterialInterface> Original;
		TWeakObjectPtr<UMaterialInstanceDynamic> Mid;
		// The fade mode Mid was built for (WantsFrontSurface), and whether it is a front-surface twin
		// (a family without one keeps the dither in either mode).
		bool bWantedFrontSurface = false;
		bool bFrontSurface = false;
	};
	struct FAcPartDissolve
	{
		TWeakObjectPtr<USkeletalMeshComponent> Component;
		TMap<int32, float> Slots;
	};
	struct FAcHiddenDissolveSections
	{
		TWeakObjectPtr<USkeletalMeshComponent> Component;
		TWeakObjectPtr<class USkeletalMesh> Mesh;
		TArray<TPair<int32, int32>> SlotsByLod;
	};
	// What a front-surface fade changed on a component, restored when its fade ends.
	struct FAcFrontSurfaceComponentState
	{
		bool bRenderCustomDepth = false;
		int32 Stencil = 0;
	};

	AActor* FindMirroredActor(uint32 ObjectId) const;
	void SynchronizeMirroredEffects(const FAcFrameContextV2& Ctx);
	void ConsumeScriptEvents(const FAcFrameContextV2& Ctx);
	void TickDissolves();
	/** v93: adopt this frame's client part translucency (a TransparentPart hook ramp) as the
	 *  per-object dissolve hold SET, restoring objects that went opaque. TickDissolves owns
	 *  applying the holds, so a fade parked at one value survives a late spawn or MID rebind. */
	void ConsumeTranslucency(const FAcFrameContextV2& Ctx);
	void ConsumePartTranslucency(const FAcFrameContextV2& Context);
	void ReconcileHiddenDissolveSections(uint32 ObjectId, const FAcPartDissolve* PartDissolve);
	void RestoreDissolveSlot(const FAcDissolveSlot& Slot);
	/** The dissolve every holder agrees on for an object: script ramps, camera proximity, and
	 *  the client's own part translucency combine by max (any one of them hides). */
	float CombinedDissolve(uint32 ObjectId) const;
	void ApplyMeshDissolve(uint32 ObjectId, AActor* Actor, float Dissolve);
	/** A camera fade or the client's own translucency draws the object's front surface; a portal or
	 *  script ramp keeps the dither (#4750). */
	bool WantsFrontSurface(uint32 ObjectId) const;
	/** The front-surface translucent twin saved beside a dither master (<master>Front), or null. */
	UMaterialInterface* FindFrontSurfaceTwin(UMaterialInterface& DitherMaster);
	/** A custom-stencil value no other fading object holds (1..255), kept until its fade ends. */
	int32 AcquireFrontSurfaceStencil(uint32 ObjectId);
	void EnterFrontSurface(UMeshComponent& Component, int32 Stencil);
	void LeaveFrontSurface(UMeshComponent& Component);
	/** Drop a retired dissolve MID from the source registry (and any collected entries). */
	void ForgetDissolveMid(UMaterialInstanceDynamic* Mid);
	/** Drop an object's dissolve slot tracking and release source roots for dead slots. */
	void DropDissolveOverrides(uint32 ObjectId);
	/** Keep strong references aligned with live dissolve MIDs so rebased/actor-owned sources survive GC. */
	void RebuildDissolveSourceRoots();
	void RevokeObject(uint32 ObjectId);
	void PruneEmitterMaps();
	// ADR 0029 P3 read-only seam intake: gate the shared environment state + contact frame exactly
	// as UAcWaterDomain does (validity/discontinuity/incomplete/same-source, counter-idempotent by
	// generation). No contact-demand lease, no field, no effect mutation -- diagnostics only.
	void ConsumeEnvironmentSeams(const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts);
	void InvalidateEnvironmentSeams();
	void UpdateEnvironmentalContactDemand(
		const FAcEnvironmentPresentationState* Environment, bool bReducedMotion);
	void UpdateEnvironmentalContactParticles(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts,
		bool bReducedMotion);
	void UpdateEnvironmentalContactParticleWind(
		const FAcEnvironmentPresentationState& Environment,
		float Dt, bool bReducedMotion);
	void StopEnvironmentalContactParticles(bool bDestroyPool);
	bool EnsureEnvironmentalContactParticlePool();
	/** WindExposure drifts the whole burst (P3D); ParticleWindDriftCm instead shifts only its
	 *  airborne particles in world space over their lifetime, for bursts pinned to the ground
	 *  (#8167). GroundNormal (absolute UE axes) lays ground-aligned sprites such as ripples on
	 *  sloped ground. */
	bool SpawnEnvironmentalContactParticle(const FAcFootstepEffectV1& Effect,
		const FVector& AbsoluteWorldCm, float YawDegrees, float WindExposure,
		const FVector& ParticleWindDriftCm = FVector::ZeroVector,
		const FVector& GroundNormal = FVector::UpVector);
	/** Bounded world-space horizontal drift (cm over particle life) for airborne particles of
	 *  ground-bound bursts (Wet, Water, Mud); zero for bursts that drift as a whole or sheltered
	 *  contacts. */
	static FVector ResolveEnvironmentalContactParticleWindOffset(
		EAcEnvironmentalContactParticleClassV1 Class, float SkyExposure,
		const FVector& ResolvedWindCmPerSecond);
	/** Component-local User.ContactWind scale: unyawed horizontal drift in XY, Z = 1 to preserve
	 *  each emitter's SpawnLiftCm through ShapeLocation's TransformOffsetScale. */
	static FVector ResolveEnvironmentalContactLocalWindScale(
		const FVector& WorldWindDriftCm, float YawDegrees);
	/** Emit one footfall at a contact point; false when nothing spawned (see stats). */
	bool EmitEnvironmentalContactAt(const FAcEnvironmentPresentationState& Environment,
		uint64 TrackKey, uint64 ContactGeneration, const FVector& AbsoluteCm,
		const FVector& VelocityCmPerSecond, float SweepCm);
	/** Player footfalls: plant detection on the source foot bones, cadence fallback otherwise.
	 *  Returns true when a precise player contact existed (the body-sweep path then skips it). */
	bool UpdatePlayerFootfalls(const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts, float NowSeconds, int32& InOutEmissions,
		int32 MaxEmissions);
	/** #8391: a player step's contact, held no higher than the body's feet (when the body is known) so a
	 *  foot caught mid-swing does not lift the ground trace onto a table top it swung past. */
	static FVector HoldFootfallAtBodyFeet(const FVector& StepAbsoluteCm, const TOptional<double>& BodyAbsoluteZ);
	/** #8391: the contact on the drawn ground under it rather than at the foot bone, which swings tens of
	 *  centimetres up mid-stride. Traced terrain also replaces the sample's bilinear heightfield, which
	 *  stands off the drawn terrain on a slope (#8214); without a trace the contact stays where it was. */
	static FVector SettleEnvironmentalContactOnGround(const FVector& ContactAbsoluteCm,
		const TOptional<double>& GroundAbsoluteZ, bool bTerrain, FAcEnvironmentSpatialSampleV1& InOutSpatial);
	/** The contact on the ground, lifted onto the water surface when it is under it (a splash
	 *  belongs to the waterline, not the riverbed). */
	FVector ResolveEnvironmentalContactSpawnPoint(const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentSpatialSampleV1& Spatial, const FVector& ContactAbsoluteCm) const;
	/** The heightfield normal for a contact on open terrain, else up (floors are level). */
	static FVector ResolveEnvironmentalContactGroundNormal(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentSpatialSampleV1& Spatial, const FVector& ContactAbsoluteCm);
	/** On the heightfield itself: outdoors, unroofed, and within the terrain clearance band. */
	static bool IsOnOpenTerrain(const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentSpatialSampleV1& Spatial, const FVector& ContactAbsoluteCm);
	// --- Issue #1581 wading (AcEffectsWading.cpp) ---
	/** The bow spray off the player's wading wake (UAcWaterDomain::GetPlayerWadingWake; the
	 *  wake on the water itself is shaded into the water surface by that domain). */
	void UpdateWadingSpray(bool bReducedMotion);
	void StopWadingSpray();
	bool EnsureWadingSprayComponent();
	/** The Water domain is drawing the player's wading wake this frame. */
	bool IsWadingWakeDrawn() const;
	/** Wading depth (cm) at a contact: the sampled water surface minus the foot height. False
	 *  (and 0) without a water surface in the sample. */
	static bool ResolveWadingDepthCm(const FAcEnvironmentSpatialSampleV1& Spatial,
		float FootAbsoluteZ, float& OutDepthCm);
	/** Past this depth the foot is submerged: the footfall burst gives way to the wake. */
	static bool WadingOwnsFootfall(EAcEnvironmentalContactParticleClassV1 Class, float DepthCm);
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraSystem> WadingSpraySystem;
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> WadingSprayComponent;
	/** ContactAbsoluteZ tells terrain from a structure/interior floor above or below it. */
	static FAcFootstepEffectV1 ClassifyEnvironmentalContact(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentSpatialSampleV1& Spatial, EAcTerrainFootingV1 Footing,
		float ContactAbsoluteZ);
	bool BeginEnvironmentalContactGeneration(const FAcEnvironmentContactFrame& Contacts);
	static int32 MaxEnvironmentalContactEmissions(
		EAcWeatherEffectsQualityV1 Quality, bool bReducedMotion);
	static FEnvironmentContactDemandV1 MakeEnvironmentalContactDemand(
		EAcWeatherEffectsQualityV1 Quality, bool bReducedMotion);
	static bool IsAcceptedEnvironmentalFootContact(
		const FAcEnvironmentFootContactV1& Foot, float& OutSweepCm);
	static bool IsAcceptedEnvironmentalMoverContact(
		const FAcEnvironmentMoverContactV1& Mover, float& OutSweepCm);
	static bool MeetsEnvironmentalContactCadence(
		float AccumulatedDistanceCm, float SecondsSinceEmission, bool bCreature);
	static FVector ResolveEnvironmentalParticleWindVelocity(
		const FAcEnvironmentPresentationState& Environment,
		float LocalExposure, bool bReducedMotion);
	bool AdvanceEnvironmentalContactCadence(uint64 TrackKey, uint64 ObjectEpoch,
		uint64 ContactGeneration, float SweepCm, float NowSeconds, bool bCreature);
	void PruneEnvironmentalContactCadence(uint64 ContactGeneration);
	struct FEnvironmentalContactEmissionTrack
	{
		uint64 ObjectEpoch = 0;
		uint64 LastSeenContactGeneration = 0;
		float AccumulatedDistanceCm = 0.0f;
		float LastEmissionWorldSeconds = -1.0f;
	};

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterPresentationDomain> CharacterPresentation;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView;
	UPROPERTY(Transient)
	TObjectPtr<UMattekarRenditionSubsystem> RenditionSubsystem;
	// ADR 0029 seam publishers (post-SurfaceResponse read-only intake).
	UPROPERTY(Transient)
	TObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse;
	UPROPERTY(Transient)
	TObjectPtr<UAcEnvironmentInteractionDomain> EnvironmentInteraction;
	// Issue #1581: owner of the player's wading wake (the spray reads it). Null-safe.
	UPROPERTY(Transient)
	TObjectPtr<UAcWaterDomain> Water;
	/** Registered after this domain (it reads this tick's census), so found on first use rather than at
	 *  Initialize. Its ReplacesEmitter is read here, which depends on nothing it computes per frame, and its
	 *  GetLightTint and ReplacesLights, a frame behind. */
	UPROPERTY(Transient)
	TObjectPtr<UAcWeaponElementDomain> WeaponElements;
	/** Registered after this domain too (#4742), found on first use the same way: its ReplacesEmitter depends on
	 *  nothing it computes per frame, and its ReplacesLights is read a frame behind. */
	UPROPERTY(Transient)
	TObjectPtr<UAcSpellEffectDomain> SpellEffects;
	FEnvironmentContactDemandLeaseV1 EnvironmentalContactDemandLease;
	UPROPERTY(Transient)
	TObjectPtr<AActor> EnvironmentalContactPoolActor;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraSystem>> EnvironmentalContactSystems;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraComponent>> EnvironmentalContactPool;
	// Per-slot deactivate timer, parallel to EnvironmentalContactPool. Reactivating a slot
	// cancels its previous timer, so a stale deactivation callback cannot stop a new burst.
	TArray<FTimerHandle> EnvironmentalContactPoolTimers;
	// Per-slot wind exposure, parallel to EnvironmentalContactPool, sampled at the contact
	// location when the burst spawns.
	TArray<float> EnvironmentalContactPoolWindExposure;
	int32 EnvironmentalContactPoolCursor = 0;
	TMap<uint64, FEnvironmentalContactEmissionTrack> EnvironmentalContactEmissionTracks;
	bool bEnvironmentalContactAssetsUnavailable = false;
	TSharedPtr<IMattekarRenditionParticipant> RenditionParticipant;
	TMap<uint32, FEffectActorState> EffectStates;
	// Owns spawned setup-light components and the live ac.Light* CVar re-application (the
	// SpawnedLights registry and per-CVar latches moved onto it). AttachSetupLights and the
	// SetLightHook fixture treatment delegate here; the domain still owns per-object SetupLights.
	UPROPERTY(Transient)
	TObjectPtr<UAcSetupLightService> SetupLightService = nullptr;
	TMap<uint64, TWeakObjectPtr<UAcParticleComponent>> ScriptPersistentEmitters;
	TArray<TWeakObjectPtr<UAcParticleComponent>> TransientEmitters;
	TArray<FAcActiveDissolve> ActiveDissolves;
	TMap<uint32, float> ActorDissolveHold;
	TMap<uint32, float> CameraDissolveHold;
	/** The held items the last camera fade took along, so one put away or dropped meanwhile comes back solid. */
	TArray<uint32> CameraFadedHeldItems;
	void HoldCameraDissolve(uint32 ObjectId, float Dissolve);
	/** An effect of the body itself (its Setup's default script: an Empyrean's eyes) fades with the body the camera
	 *  has come close to (#10053). A cast on its hands does not. */
	float BodyEffectOpacity(uint32 ObjectId, uint32 ScriptId, uint32 DefaultScriptId) const;
	/** v93 client part translucency, whole-object fades only (translucent_parts == live_parts). */
	TMap<uint32, float> TranslucencyHold;
	TMap<uint32, FAcPartDissolve> PartDissolveHold;
	TMap<uint32, FAcHiddenDissolveSections> HiddenDissolveSections;
	TMap<uint32, float> DissolveStuckSeconds;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> BodyDissolveMaster;
	// Masked dissolve twin of the cookless runtime-content surface master (M_RuntimeContentSurface).
	// In Classic runtime-only mode characters render through runtime-compose MIDs whose albedo is a
	// "BaseColor" parameter, not the imported "BaseColorTexture"/palette-LUT families the other two
	// dissolve masters reproduce -- without a matching twin the fade sampled the white default.
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> RuntimeSurfaceDissolveMaster;
	// Resolve the runtime twin at most once: absent in imported-asset builds, so a per-frame retry
	// during an active fade would re-run a failing package search every tick.
	bool bTriedRuntimeSurfaceDissolveMaster = false;
	// Masked dissolve twin of the authored PBR master Remastered items and creatures draw with
	// (M_CreaturePilotPbr: BaseColor, NormalMap, RoughnessMap, MetallicMap). Without it a fade of one
	// fell back to the body master and lost its textures: a translucent Remastered weapon went pale
	// (issue #3462). Resolved at most once, like the runtime twin.
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PilotPbrDissolveMaster;
	bool bTriedPilotPbrDissolveMaster = false;
	TMap<uint32, TArray<FAcDissolveSlot>> DissolveOverrides;
	// Dither master -> its front-surface twin (null when it has none), resolved once each.
	UPROPERTY(Transient)
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInterface>> FrontSurfaceTwins;
	TMap<TWeakObjectPtr<UMeshComponent>, FAcFrontSurfaceComponentState> FrontSurfaceComponents;
	// The custom-stencil value of each object drawing a front-surface fade, distinct while they fade.
	TMap<uint32, int32> FrontSurfaceStencils;
	// Every dissolve MID we created -> the slot material it stands in for. A fade material can
	// outlive its tracking (RevokeObject drops the overrides for slots it could not restore), so an
	// enrollment that finds one still bound must resolve the REAL material through this instead of
	// recording the fade as the original. Pruned as MIDs retire / are collected.
	TMap<TWeakObjectPtr<UMaterialInstanceDynamic>, TWeakObjectPtr<UMaterialInterface>> DissolveMidSources;
	// Strong references to the slot materials tracked by DissolveMidSources while their dissolve MID
	// lives, so actor-owned or rebased sources not currently bound on the mesh survive GC (#9062).
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> DissolveSourceRoots;
	uint32 ScriptEventsLastSeq = ~0u;
	uint64 ScriptEventsExtendedSeq = 0;
	uint64 ScriptRingGeneration = 1;
	FPresentationSourceEpochV1 ScriptSourceEpoch;
	TMap<uint32, FScriptObjectLifetime> ConfirmedScriptLifetimes;
	TSet<uint32> ScriptTransitionedObjectIds;
	FScriptEffectEventFrameV1 ScriptEventFrame;
	uint64 EmitterCapacityDrops = 0;
	bool bOriginalViewActive = false;
	FAcEffectsEnvironmentSeamStatsV1 EnvironmentSeamStats;
	FAcEnvironmentalContactParticleStatsV1 EnvironmentalContactParticleStats;
	// Power-of-2 bucket for throttling the "pool full" drop Warning. A member (not a
	// function-static) so it resets with the stats when a new world rebuilds this domain.
	uint32 EnvironmentalContactPoolDropLogBucket = 0;
	FPresentationSourceEpochV1 EnvironmentalContactSourceEpoch;
	struct FPlayerFootfallState
	{
		uint32 ObjectId = 0;
		FAcFootPlantDetectorV1 Left;
		FAcFootPlantDetectorV1 Right;
		// Last detected plant / fallback step, whether or not the surface produced a burst.
		float LastPlantSeconds = -1.0f;
		float LastFallbackSeconds = -1.0f;
		// When the current movement began; -1 while standing.
		float MovingSinceSeconds = -1.0f;
		// Last body vertical speed, for the ground-following test; -1 seconds when unsampled.
		float PreviousVerticalCmPerSecond = 0.0f;
		float PreviousVelocitySeconds = -1.0f;
		bool bNextFallbackRight = false;
	};
	FPlayerFootfallState PlayerFootfalls;
	float PreviewLastSeconds = -1.0f;

#if WITH_DEV_AUTOMATION_TESTS
public:
	void ConsumeEnvironmentSeamsForTesting(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts)
	{
		ConsumeEnvironmentSeams(Environment, Contacts);
	}
	FAcEffectsEnvironmentSeamStatsV1 GetEnvironmentSeamStatsForTesting() const
	{
		return EnvironmentSeamStats;
	}
	void InvalidateEnvironmentSeamsForTesting() { InvalidateEnvironmentSeams(); }
	static FAcFootstepEffectV1 ClassifyEnvironmentalContactForTesting(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentSpatialSampleV1& Spatial, EAcTerrainFootingV1 Footing,
		float ContactAbsoluteZ)
	{
		return ClassifyEnvironmentalContact(Environment, Spatial, Footing, ContactAbsoluteZ);
	}
	static FVector ResolveEnvironmentalContactGroundNormalForTesting(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentSpatialSampleV1& Spatial, const FVector& ContactAbsoluteCm)
	{
		return ResolveEnvironmentalContactGroundNormal(Environment, Spatial, ContactAbsoluteCm);
	}
	bool BeginEnvironmentalContactGenerationForTesting(
		const FAcEnvironmentContactFrame& Contacts)
	{
		return BeginEnvironmentalContactGeneration(Contacts);
	}
	static int32 MaxEnvironmentalContactEmissionsForTesting(
		EAcWeatherEffectsQualityV1 Quality, bool bReducedMotion)
	{
		return MaxEnvironmentalContactEmissions(Quality, bReducedMotion);
	}
	static FEnvironmentContactDemandV1 MakeEnvironmentalContactDemandForTesting(
		EAcWeatherEffectsQualityV1 Quality, bool bReducedMotion)
	{
		return MakeEnvironmentalContactDemand(Quality, bReducedMotion);
	}
	static bool IsAcceptedEnvironmentalFootContactForTesting(
		const FAcEnvironmentFootContactV1& Foot, float& OutSweepCm)
	{
		return IsAcceptedEnvironmentalFootContact(Foot, OutSweepCm);
	}
	static bool IsAcceptedEnvironmentalMoverContactForTesting(
		const FAcEnvironmentMoverContactV1& Mover, float& OutSweepCm)
	{
		return IsAcceptedEnvironmentalMoverContact(Mover, OutSweepCm);
	}
	static bool MeetsEnvironmentalContactCadenceForTesting(
		float AccumulatedDistanceCm, float SecondsSinceEmission, bool bCreature)
	{
		return MeetsEnvironmentalContactCadence(
			AccumulatedDistanceCm, SecondsSinceEmission, bCreature);
	}
	static FVector ResolveEnvironmentalParticleWindVelocityForTesting(
		const FAcEnvironmentPresentationState& Environment, bool bReducedMotion);
	static FVector ResolveEnvironmentalContactParticleWindOffsetForTesting(
		EAcEnvironmentalContactParticleClassV1 Class, float SkyExposure,
		const FVector& ResolvedWindCmPerSecond)
	{
		return ResolveEnvironmentalContactParticleWindOffset(Class, SkyExposure, ResolvedWindCmPerSecond);
	}
	static FVector ResolveEnvironmentalContactLocalWindScaleForTesting(
		const FVector& WorldWindDriftCm, float YawDegrees)
	{
		return ResolveEnvironmentalContactLocalWindScale(WorldWindDriftCm, YawDegrees);
	}
	static FVector SettleEnvironmentalContactOnGroundForTesting(const FVector& ContactAbsoluteCm,
		const TOptional<double>& GroundAbsoluteZ, bool bTerrain, FAcEnvironmentSpatialSampleV1& InOutSpatial)
	{
		return SettleEnvironmentalContactOnGround(ContactAbsoluteCm, GroundAbsoluteZ, bTerrain, InOutSpatial);
	}
	static FVector HoldFootfallAtBodyFeetForTesting(const FVector& StepAbsoluteCm, const TOptional<double>& BodyAbsoluteZ)
	{
		return HoldFootfallAtBodyFeet(StepAbsoluteCm, BodyAbsoluteZ);
	}
	static TOptional<double> TraceEnvironmentalContactGroundForTesting(const UWorld& World,
		const FVector& ContactAbsoluteCm, bool& bOutTerrain)
	{
		return TraceEnvironmentalContactGround(World, ContactAbsoluteCm, bOutTerrain);
	}
	FVector ResolveEnvironmentalContactSpawnPointForTesting(
		const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentSpatialSampleV1& Spatial, const FVector& ContactAbsoluteCm) const
	{
		return ResolveEnvironmentalContactSpawnPoint(Environment, Spatial, ContactAbsoluteCm);
	}
	static bool ResolveWadingDepthCmForTesting(const FAcEnvironmentSpatialSampleV1& Spatial,
		float FootAbsoluteZ, float& OutDepthCm)
	{
		return ResolveWadingDepthCm(Spatial, FootAbsoluteZ, OutDepthCm);
	}
	static bool WadingOwnsFootfallForTesting(EAcEnvironmentalContactParticleClassV1 Class,
		float DepthCm)
	{
		return WadingOwnsFootfall(Class, DepthCm);
	}
#endif
};
