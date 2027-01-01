#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcAssetLibrary.h"
#include "AcEnvironmentPresentationTypes.h"
#include "AcVolcanicSteam.h"
#include "AcWeatherCanopies.h"
#include "AcWeatherDomain.generated.h"

class AActor;

USTRUCT()
struct FAcFireflyPulse
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<class UNiagaraComponent> Sprite = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UPointLightComponent> Light = nullptr;
	FIntPoint Cell = FIntPoint::ZeroValue;
	float AgeSeconds = 0.0f;
};

/** Weather's only cross-domain presentation contract (ADR 0015 P7). */
struct ACBRIDGE_API FAcWeatherLightingOverlay
{
	float CloudShadow = 0.0f;
	float SkylightMultiplier = 1.0f;
	float SunIntensityMultiplier = 1.0f;
	float SunDesaturation = 0.0f;
	float FogContribution = 0.0f;
	float ExposureOffset = 0.0f;
	float ColorGradeWeight = 0.0f;
	float LightningEnvelope = 0.0f;
	/** Multiplies the sky light's colour (the server's fog mode, #9654); white leaves it as it is. */
	FLinearColor SkylightTint = FLinearColor::White;
};

/** Smoothed volumetric cloud field state (#8814; shared with simulated cloud shadows in #8815). */
struct ACBRIDGE_API FAcCloudFieldState
{
	float Coverage = 0.35f;
	float CloudType = 0.22f;
	float Density = 0.028f;
	float Erosion = 0.78f;
	float LowerTopFrac = 0.55f;
	float AnvilStrength = 0.0f;
	float CirrusAmount = 0.35f;
	float LayerBottomKm = 2.5f;
	float LayerHeightKm = 6.8f;
	FLinearColor BaseAlbedo = FLinearColor(0.90f, 0.92f, 0.96f, 1.0f);
	FLinearColor TopAlbedo = FLinearColor(1.00f, 0.995f, 0.985f, 1.0f);
	float UndersideAO = 0.76f;
	float PhaseG = 0.70f;
	float PhaseG2 = -0.28f;
	float PhaseBlend = 0.55f;
	float MultiScatterContribution = 0.78f;
	float MultiScatterOcclusion = 0.38f;
	float MultiScatterEccentricity = 0.55f;
	FLinearColor GroundAlbedo = FLinearColor(0.45f, 0.51f, 0.41f, 1.0f);
	FVector2D MacroTravelUV = FVector2D::ZeroVector;
	float MacroScaleCm = 900000.0f;
	FVector2D WindDir = FVector2D(0.819f, 0.574f);
	FVector2D WindVelocityCmPerSec = FVector2D::ZeroVector;
	float DetailPhase = 0.0f;
	float AppliedCoverage = 0.0f;
	/** Daytime weather fog mist strength (0..1) and color for blending distant horizon clouds into rain/snow mist. */
	float HorizonMistStrength = 0.0f;
	FLinearColor HorizonMistColor = FLinearColor(0.45f, 0.50f, 0.55f, 1.0f);
	bool bVisible = false;
};

enum class EAcRainImpactConfidenceV1 : uint8
{
	WeatherTrace,
	Invalid,
};

/** One immutable Weather-owned rain landing. (ImpactEpoch, ImpactId) is exactly-once. */
struct ACBRIDGE_API FAcRainImpactEventV1
{
	uint64 ImpactEpoch = 0;
	uint64 ImpactId = 0;
	uint64 SourceFrameIndex = 0;
	FVector AbsolutePositionCm = FVector::ZeroVector;
	double LandingWeatherSeconds = 0.0;
	double ExpireWeatherSeconds = 0.0;
	EAcRainImpactConfidenceV1 Confidence = EAcRainImpactConfidenceV1::Invalid;
	bool bValid = false;
};

/** Bounded immutable consumer frame; Weather remains the sole landing producer. */
struct ACBRIDGE_API FAcRainImpactFrame
{
	uint64 ImpactEpoch = 1;
	uint64 WeatherImpactGenerationV1 = 1;
	uint64 SourceFrameIndex = 0;
	uint64 OldestImpactId = 0;
	uint64 NewestImpactId = 0;
	uint64 OverflowDropCount = 0;
	bool bDiscontinuity = false;
	TArray<FAcRainImpactEventV1> Events;
};

/**
 * ADR 0025 P3 PR-F -- one scheduled thunder, produced by UAcWeatherDomain when lightning strikes and
 * consumed by UAcAudioDomain, which renders it on the Weather bus. Thunder timing is lightning-correlated
 * PRIVATE weather state (the distance delay) the public seam does not expose, so Weather keeps the
 * SCHEDULING (computes the due time) and hands Audio a record per strike through a bounded queue -- NOT a
 * single latest-record slot, which would let a second strike in one Weather tick (scheduled + forced)
 * overwrite the first before Audio drained it. Clock: `StrikeSeconds`/`DueSeconds` are in the weather
 * clock (seconds; UAcWeatherDomain::GetWeatherClockSeconds(), a per-tick accumulator reset to 0 on a
 * real teardown / bridge loss -- NOT on an ordinary epoch change, where the clock is continuous and only
 * the queue is cleared). Audio schedules the one-shot against DueSeconds (strike + distance delay), NOT
 * the strike instant, so thunder keeps its delay.
 */
struct ACBRIDGE_API FAcThunderTrigger
{
	float  StrikeSeconds = 0.0f; // weather clock at the lightning flash (correlation)
	float  DueSeconds = 0.0f;    // weather clock at which the thunder should sound (strike + distance delay)
	float  DistanceMeters = 0.0f; // bolt distance; audio picks a near or far take and filters by it
	float  Exposure = 1.0f;      // exterior exposure sampled AT STRIKE: max(0.18, 1 - ShelterAmount)
	bool   bReduced = false;     // reduced-flashes accessibility state at strike (quieter thunder)
	bool   bIntracloud = false;  // true for high intracloud spider sheets (rolling rumble vs ground crack)
	uint32 Seq = 0;              // trigger sequence, monotonic WITHIN an epoch (reset with the queue on an
	                             // epoch change) -- (Epoch, Seq) is the exactly-once key, no re-fire
	uint32 Epoch = 0;            // weather epoch; a stale pre-reload record is dropped on epoch change
};

/** Modern presentation of the client-authored v40 weather state (ADR 0015). */
UCLASS()
class ACBRIDGE_API UAcWeatherDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }
	bool DrawsCharacterScene() const override { return true; }
	void OnWorldPresentationHibernated() override;

	// Stable surface-response seam for the follow-up wetness/accumulation ADR.
	float GetSurfaceRainIntensity() const { return SurfaceRainIntensity; }
	float GetSurfaceSnowIntensity() const { return SurfaceSnowIntensity; }
	float GetSnowfallRate() const { return SnowfallRate; }
	/** The settled exterior climate around the player is Snow (the season's included, #7913). */
	bool IsPlayerRegionSnowClimate() const { return bPlayerRegionSnowClimate; }
	float GetCloudCoverage() const { return CurrentCloudCoverage; }
	/** Local clear-night meadow activity, shared by the fireflies and the Ambience bus. */
	float GetMeadowActivity() const { return MeadowActivity; }
	float GetPrecipitationIntensity() const { return CurrentPrecipitationIntensity; }
	/** The terrain type under the player and the settled area climate (ac.weather.Status). */
	uint8 GetPlayerTerrainType() const { return CurrentTerrainType; }
	EAcTerrainClimate GetTerrainClimate() const { return CurrentTerrainClimate; }
	FVector2D GetSurfaceWind() const { return SurfaceWind; }
	FVector2D GetWeatherWind() const { return WeatherWind; }
	FVector2D GetCloudWind() const { return CloudWind; }
	FVector2D GetWindPhaseOffset() const { return WindPhaseOffset; }
	float GetSnowWindBlend() const { return CurrentSnowWindBlend; }
	float GetDustActivity() const { return CurrentDustHaze; }
	bool IsStormCapable() const { return bProfileStormCapable; }
	EAcEnvironmentPrecipitationFamilyV1 GetPrecipitationFamily() const
	{
		return CurrentPrecipitation;
	}
	bool IsWeatherFrameValid() const { return bWeatherFrameValid; }
	/** The largest share of its range any eased sky, fog or lighting value still has to travel to this
	 *  frame's weather (0 = arrived). It falls in the domain's own tick time, which stalls through
	 *  long frames, so a capture waits on it rather than on wall time (ac.weather.Status, #7339). */
	float GetTransitionResidual() const { return TransitionResidual; }
	bool IsTransitionSettled() const;
	uint32 GetWeatherEpoch() const { return LastWeatherEpoch; }
	/** Counts the frames that measured TransitionResidual, so a reader can wait for one after its own change. */
	uint32 GetTransitionSamples() const { return TransitionSamples; }
	/** Current weather quality after the developer override. P5 surface displacement and tracks
	 *  follow Ultra until P6 introduces their separate durable Surface Detail setting. */
	int32 GetEffectiveQuality() const { return EffectiveQuality(); }
	const FAcRainImpactFrame& GetRainImpactFrame() const { return RainImpactFrame; }
	const FAcWeatherLightingOverlay& GetLightingOverlay() const { return LightingOverlay; }
	const FAcCloudFieldState& GetCloudFieldState() const { return CloudFieldState; }
	/** True when the lossless cloud/cloud-shadow early-out fast path (#9944) is active. */
	static bool IsCloudFastPathEnabled();
	/** Exact TracingStartMaxDistance (km) for the custom cloud field: 167 km bounds HorizDistKm < 165 up to 25 km tops. */
	static float ResolveCloudTracingStartMaxDistanceKm(bool bFastPath);
	/** #8701: keeps Actor (the examine preview's capture-only stand-in above the player) out of the roof and rain depth
	 *  views, which draw every scene primitive and would take it for a roof; false lets it back. */
	void SetHiddenFromDepthCaptures(AActor& Actor, bool bHidden);

	// --- ADR 0025 P3 PR-F: weather-audio seam (consumed by UAcAudioDomain, which owns weather rendering) ---
	// Shelter (0 open .. 1 fully sheltered) drives the rain low-pass; newly exposed for the audio owner.
	float GetShelterAmount() const { return ShelterAmount; }
	// The named weather clock (seconds) the thunder trigger records are timestamped in. A per-tick
	// accumulator, reset to 0 on a real teardown / bridge loss (continuous across an ordinary epoch change).
	// Audio (ticking after Weather, same frame) reads the just-updated value to decide which thunders are due.
	float GetWeatherClockSeconds() const { return WeatherClock; }
	// True while thunder scheduling is eligible this frame (weather master + enabled/forced + quality +
	// ac.weather.Lightning, outside snow). When false (including snow climate/forced snow),
	// the audio owner CANCELS any in-flight thunder so "Weather Effects off silences weather audio entirely".
	bool IsLightningActive() const { return bLightningActive; }
	// The ac.weather.Audio gate (ADR 0015): when 0, weather audio is silenced entirely. Owned here (with
	// its GWeatherOverridableCVars entry); the audio domain reads it through this seam.
	bool IsWeatherAudioEnabled() const;
	/** Request an immediate forward-framed lightning strike (ForcedType: -1 auto, 0 CG, 1 intracloud). */
	bool RequestManualLightningStrike(int32 ForcedType = -1);
	// Move every pending thunder trigger to Out and clear the queue. Audio drains ALL records each frame
	// (same-dispatch: Weather ticks first), then schedules each at its due time; a stale-epoch record is
	// dropped by the consumer. Exactly-once: Weather enqueues one record per strike, Audio drains it once.
	void DrainThunderTriggers(TArray<FAcThunderTrigger>& Out);
	uint64 GetThunderOverflowCount() const { return ThunderOverflowCount; } // bounded-queue overflow (anomaly)

private:
	// The domain's short name for the protocol's precipitation family.
	using EPrecipitation = EAcEnvironmentPrecipitationFamilyV1;

	void SetupAtmosphere();
	/** Compile the pipelines of the weather's and the sky's procedural meshes in the background, before the first storm
	 *  or night draws them (#9432, #9442). */
	void RequestWeatherMeshPipelines();
	void SetupEffects();
	FAcWeatherProfile ResolveProfile(const struct AcWeather& Weather) const;
	FAcWeatherProfile ResolveRenderedProfile(const struct AcWeather& Weather, double GameSeconds);
	void UpdateTerrainClimate(const FAcFrameContextV2& Ctx);
	float SnowCycleIntensity = -1.0f;
	/** The snow falling is a character scene's (#9476), behind its figure. */
	bool bSceneSnow = false;
	float ClimateWindStrength = -1.0f;
	float AshActivity = 0.0f;
	float CurrentDustHaze = 0.0f;
	float CurrentAshHaze = 0.0f;
	EAcTerrainClimate CurrentTerrainClimate = EAcTerrainClimate::None;
	/** The area's terrain climate, held across a boundary until the area has moved on (#7158). */
	EAcTerrainClimate SettledTerrainClimate = EAcTerrainClimate::None;
	/** bSkyOutOfSight only stops the clouds from being drawn: they would be traced, for over 1 ms where a sealed room's
	 *  view has gaps, and never show. Their weather runs on, so they stand as they were when the sky is back. */
	void ApplyClouds(float Coverage, bool bVisible, bool bSkyOutOfSight = false);
	/** Write the smoothed cloud profile (AcSkyCharacter.h) to the cloud material and component. */
	void ApplySkyLook();
	/** Push world-space cloud advection velocity to the renderer for temporal upscaler motion vectors. */
	void ApplyCloudWindVelocity(const FVector2D& VelocityCmPerSec);
	/** Push localized in-cloud sheet lightning position and flash intensity to M_AcVolumetricCloud. */
	void ApplyCloudLightning(const FAcFrameContextV2& Ctx);
	/** Update distant horizon rain curtains / virga locked to the volumetric cloud macro field (#8998). */
	void UpdateRainCurtains(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, bool bVisible);
	/** Update physically oriented rainbows during sun-breaks and passing showers (#9068). */
	void UpdateRainbow(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, bool bVisible, float Dt);
	/** Update ground-hugging snow spindrift and desert sand wisps synced to AcWindGust (#8997). */
	void UpdateGroundWindWisps(const FAcFrameContextV2& Ctx, bool bVisible, float Dt);
	void ApplyFog(const FAcFrameContextV2& Context, const FAcWeatherProfile& Profile, bool bVisible, float Dt, bool bCaldera = false);
	/** The server's fog mode (#9654), eased over what ApplyFog has just set. */
	void ApplyAdminFog(class UExponentialHeightFogComponent& Fog, bool bDistanceFog);
	void AdvanceAdminFog(float Dt);
	float AutumnMistDensity(const FAcFrameContextV2& Context, float Rain, float& OutHeightOffset);
	/** Anchor the fog's height at world zero, or at the player (ac.weather.FogFollowPlayer). */
	void UpdateFogAnchor(bool bHavePlayer, double PlayerZ);
	friend class FAcWeatherArrivalTest;
	friend class FAcWeatherOffCloudWindTest;
	/** Nobody sees the weather change in a character scene or behind portal space, so it is there at once (#9791). */
	void UpdateTransitionSeconds(bool bCharacterScene);
	void UpdateLightingOverlay(const FAcWeatherProfile& Profile, bool bVisible,
		bool bVolcanicAtmosphere, float Dt);
	void UpdateVolcanicSteam(const FAcFrameContextV2& Ctx, bool bEnabled, float Dt);
	void ResetVolcanicSteam();
	void UpdateMeadow(const FAcFrameContextV2& Context, bool bClear, float DeltaSeconds);
	void ClearFireflies();

	UPROPERTY(Transient)
	TObjectPtr<class UNiagaraSystem> FireflySystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UNiagaraSystem> FireflyPulseSystem = nullptr;
	UPROPERTY(Transient)
	TArray<FAcFireflyPulse> FireflyPulses;
	float NextFireflyPulse = 0.0f;
	UPROPERTY(Transient)
	TMap<FIntPoint, TObjectPtr<class UNiagaraComponent>> Fireflies;
	float MeadowActivity = 0.0f;
	float FireflyScanSeconds = 0.0f;

	void UpdateDesertHeat(const FAcFrameContextV2& Context, bool bClear, float DeltaSeconds);
	void ResetDesertHeat();

	UPROPERTY(Transient)
	TObjectPtr<class UProceduralMeshComponent> DesertHeat = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> DesertHeatMaterial = nullptr;
	FVector LastHeatScan = FVector::ZeroVector;
	float HeatScanSeconds = 0.0f;
	/** Bounded GameThread scratch reused across midday desert heat scans; freed in ResetDesertHeat. */
	TArray<FVector> DesertHeatVertices;
	TArray<int32> DesertHeatIndices;
	TArray<FVector2D> DesertHeatCoordinates;
	TArray<FLinearColor> DesertHeatSiteColors;
	void UpdateShelter(const FAcFrameContextV2& Ctx, float Dt);
	void UpdateWind(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, bool bEnabled,
		bool bBreezeAllowed, bool bCloudWindAllowed, float Dt);
	void UpdateRoofHeightMask(const FAcFrameContextV2& Ctx, bool bRain);
	/** Where the precipitation field and its roof/rain masks centre: the cinematic camera while it
	 *  drives the view, else the player. Shelter and impacts stay on the player. */
	FVector PrecipitationViewCenter(const FAcFrameContextV2& Ctx, bool* bOutCinematic = nullptr) const;
	void UpdatePrecipitation(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, float Dt);
	// UpdatePrecipitation phases, in call order (AcWeatherDomainPrecipitation.cpp).
	void ResolvePrecipitationTarget(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile,
		EPrecipitation& OutDesired, float& OutIntensity, int32& OutQuality, bool& bOutSwitchedOff) const;
	void UpdatePrecipitationBindings(const FAcFrameContextV2& Ctx, EPrecipitation Desired);
	void FadeOutPrecipitationField(float Dt);
	void UpdateActivePrecipitationField(const FAcFrameContextV2& Ctx, EPrecipitation FieldDesired,
		float Intensity, int32 Quality, float Dt);
	void UpdateRainImpacts(const FAcFrameContextV2& Ctx, float RainIntensity, float Dt);
	void ResetRainImpacts();
	void SuppressRainImpactSpawning();
	void UpdateLightning(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, float Dt);
	void ClearLightningBolt();
	void UpdateCaptureMotionFrames(float Dt);
	/** Estimate TransitionResidual from this frame's eased steps: an FInterpTo step is the remaining
	 *  distance times Dt * Speed, so the step divided by that is what was left before it. */
	void UpdateTransitionResidual(float Dt, float Speed);
	void TriggerLightning(const FAcFrameContextV2& Ctx, const FVector& CameraLocation,
		const FVector& CameraForward, bool bReduced, uint32 WeatherEpoch, bool bForced,
		int32 ForcedTypeOverride);
	// PR-F: enqueue one thunder trigger on a strike (replaces the single ThunderDelay countdown). Bounded;
	// an overflow is counted + logged (never drop-oldest -- it must never occur in-spec).
	void EnqueueThunder(float StrikeSeconds, float DueSeconds, float DistanceMeters, float Exposure, bool bReduced,
		bool bIntracloud, uint32 Epoch);
	void ResetPrecipitationField(float RestartDelaySeconds);
	int32 EffectiveQuality() const;
	bool EffectiveReducedFlashes() const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets;
	UPROPERTY(Transient)
	TObjectPtr<class AVolumetricCloud> VolumetricCloud;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> CloudMID;
	UPROPERTY(Transient)
	TObjectPtr<class AExponentialHeightFog> HeightFog;
	/** Fills the gap below the horizon past the streamed ground, inside the fog cutoff. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcHorizonFill> HorizonFill = nullptr;
	/** Distant horizon rain curtains & virga locked to dark storm cloud cores (#8998). */
	UPROPERTY(Transient)
	TObjectPtr<class UAcRainCurtains> RainCurtains = nullptr;
	/** Physically oriented atmospheric rainbow & faint secondary bow (#9068). */
	UPROPERTY(Transient)
	TObjectPtr<class UAcRainbow> Rainbow = nullptr;
	/** Ground-hugging snow spindrift and desert sand wisps (#8997). */
	UPROPERTY(Transient)
	TObjectPtr<class UAcGroundWindWisps> GroundWindWisps = nullptr;
	/** Kept loaded, so the pipelines requested for them stay in memory until they are drawn. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UMaterialInterface>> WeatherMeshMaterials;
	// Each logical precipitation layer owns an A/B component pair. Relocation activates a
	// fresh component at the new anchor (slot B) while the previous one (slot A) keeps its
	// world-placed particles falling to their end, so the field never pops in the near view.
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UNiagaraComponent>> PrecipitationComponents;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UNiagaraComponent>> PrecipitationComponentsB;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UNiagaraSystem>> PrecipitationSystems;
	UPROPERTY(Transient)
	TObjectPtr<class UNiagaraSystem> RainImpactSystem;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UNiagaraComponent>> RainDropComponents;
	UPROPERTY(Transient)
	TObjectPtr<class UTextureRenderTarget2D> RoofDepthTarget;
	UPROPERTY(Transient)
	TObjectPtr<class USceneCaptureComponent2D> RoofDepthCapture;
	UPROPERTY(Transient)
	TObjectPtr<class UTextureRenderTarget2D> RainDepthTarget;
	UPROPERTY(Transient)
	TObjectPtr<class USceneCaptureComponent2D> RainDepthCapture;
	FVector RainCaptureDirection = FVector::ZeroVector;
	FVector RainFieldVelocity = FVector(0, 0, -2400);
	float LastRainCaptureSeconds = -1000.0f;
	bool bRainDepthValid = false;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> PrecipitationMaterial;
	// One dynamic material per physical component so each A/B slot can be faded
	// independently through the material's LayerOpacity parameter.
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UMaterialInstanceDynamic>> PrecipitationMIDs;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UMaterialInstanceDynamic>> PrecipitationMIDsB;
	TArray<FVector> PrecipitationAnchors;
	TArray<uint8> PrecipitationAnchorValid;
	// Which slot (0 = A, 1 = B) currently holds the live anchor for each logical layer.
	TArray<uint8> PrecipitationLiveSlot;
	// Current cross-fade weight (0..1) for each slot, lerped toward 1 for the live anchor
	// and 0 for a retiring one so a relocation conserves total density.
	TArray<float> PrecipitationOpacity;
	TArray<float> PrecipitationOpacityB;
	/** Issue #1269: true once every slot's LayerOpacity has been written since the rig was built,
	 *  so the idle fade-out path can skip rewriting an opacity that did not move. */
	bool bPrecipitationOpacitySynced = false;
	void WritePrecipitationBindings(float EmissiveBoost);
	FAcRainImpactFrame RainImpactFrame;
	TArray<FVector> RainDropLandings;
	TArray<float> RainDropLandingTimes;
	TArray<uint8> RainDropActive;
	FVector2D RoofMaskMin = FVector2D::ZeroVector;
	uint32 RoofCaptureLandblock = 0;
	bool bRoofCaptureAwaitingRealization = false;
	/** When the roof mask was last captured; a cinematic view refreshes it on an interval, since its
	 *  late-streaming roofs are not tied to the player landblock's realization. */
	float LastRoofCaptureSeconds = -1000.0f;
	bool bRoofMaskValid = false;
	UPROPERTY(Transient)
	TObjectPtr<class AActor> EffectsActor;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class ULocalFogVolumeComponent>> VolcanicSteam;
	TArray<FVector> VolcanicSteamAnchorsAc;
	TArray<FAcVolcanicSteamVent> VolcanicSteamVents;
	float VolcanicSteamScanCountdown = 0.0f;
	UPROPERTY(Transient)
	TObjectPtr<class UDirectionalLightComponent> LightningLight;
	UPROPERTY(Transient)
	TObjectPtr<class UProceduralMeshComponent> LightningBoltMesh;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> LightningBoltMID;
	// PR-F: the rain rig (RainAudio/RainSound) and thunder rendering (ThunderSound) moved to
	// UAcAudioDomain's Weather bus. Weather keeps only the SCHEDULING -- the thunder trigger queue below.

	float CurrentCloudCoverage = 0.0f;
	float CurrentFogDensity = 0.0f;
	float CurrentFogFloor = 0.0f; // smoothed rain/overcast floor share (sky cutoff fallback)
	TOptional<FVector> MistSource;
	float NextMistSearch = 0.0f;
	FVector LastMistSearch = FVector::ZeroVector;
	float CurrentPrecipitationIntensity = 0.0f;
	float SurfaceRainIntensity = 0.0f;
	float RecentRainTail = 0.0f;
	float SurfaceSnowIntensity = 0.0f;
	// Global renderer-synthesized snowfall driver. Unlike SurfaceSnowIntensity, this is not
	// player-terrain gated and reaches zero on a clear profile so accumulated snow can melt.
	float SnowfallRate = 0.0f;
	FVector2D SurfaceWind = FVector2D::ZeroVector;
	// The weather's own wind, which the exterior atmosphere follows while a dungeon breeze owns SurfaceWind.
	FVector2D WeatherWind = FVector2D::ZeroVector;
	// Cloud-deck wind: matches WeatherWind outside snow climates, keeps the unblended speed in snow (#9917),
	// and keeps drifting at CalmCloudStrength when weather effects are off while clouds are drawn (#10621).
	FVector2D CloudWind = FVector2D::ZeroVector;
	// Preserve the spatial phase through temporary invalid/disabled weather. Zero
	// wind suppresses motion; resuming must not restart the established gust field.
	FVector2D WindPhaseOffset = FVector2D::ZeroVector;
	FVector2D PreviousWindDirection = FVector2D::ZeroVector;
	// The weather's own overlay, eased toward each profile; LightingOverlay is what is published:
	// this with the per-consumer weather shares (#5352) applied, so those respond at once.
	FAcWeatherLightingOverlay EasedLightingOverlay;
	FAcWeatherLightingOverlay LightingOverlay;
	TPimplPtr<class FAcAdminFog> AdminFog;
	float LightningEnvelope = 0.0f;
	float CurrentWeatherExposureOffset = 0.0f;
	FVector LastPrecipitationPlayerLocation = FVector::ZeroVector;
	FIntVector LastPrecipitationWorldOrigin = FIntVector::ZeroValue;
	FVector RainImpactAnchor = FVector::ZeroVector;
	float PrecipitationRestartDelay = 0.0f;
	bool bHavePrecipitationAnchor = false;
	bool bHaveRainImpactAnchor = false;
	float LastAppliedCloudCoverage = -1000.0f;
	// Smoothed phase-driven cloud field (M_AcVolumetricCloud, #8814) and stock fallback values.
	FAcCloudFieldState CloudFieldState;
	bool bUsingCustomCloudMaterial = false;
	bool bCloudFieldInitialized = false;
	float CurrentSkyDensity = 0.008f;
	float CurrentSkyErosion = 0.8f;
	float CurrentSkyLayerBottomKm = 5.0f;
	float CurrentSkyLayerHeightKm = 10.0f;
	float LastAppliedSkyDensity = -1.0f;
	float LastAppliedSkyErosion = -1.0f;
	float LastAppliedSkyLayerBottomKm = -1.0f;
	float LastAppliedSkyLayerHeightKm = -1.0f;
	float LastAppliedCloudViewSampleScale = -1.0f;
	FColor LastAppliedCloudGroundAlbedo = FColor(0, 0, 0, 0);
	int32 LastAppliedPerSampleTransmittance = -1;
	int32 LastAppliedCloudFastPath = -1;
	FVector2D LastAppliedCloudWindVelocity = FVector2D(1e30, 1e30);
	float LastAppliedLightningFlash = -1.0f;
	float LastAppliedLightningCloudCore = -1.0f;
	FVector LightningStrikeOffsetCm = FVector(0.0, 0.0, 400000.0);
	FVector LightningCloudAnchorWorld = FVector::ZeroVector;
	FVector LightningEndAnchorWorld = FVector::ZeroVector;
	FVector LightningFlashAxisKm = FVector(0.0, 0.0, 5.2);
	float LightningCloudCoreIntensity = 0.0f;
	float LightningCloudWideIntensity = 0.0f;
	FIntVector LightningWorldOrigin = FIntVector::ZeroValue;
	bool bLightningBoltVisible = false;
	float CurrentCloudStormBreakup = 0.0f;
	float CurrentSnowStormAtmosphere = 0.0f;
	/** How long the sky, fog and light take to follow the weather this tick. */
	float TransitionSeconds = 1.0f;
	float CurrentSnowWindBlend = 0.0f;
	float DungeonBreezeBlend = 0.0f;
	// Integrated advection, independent of player travel and weather profile changes.
	FVector CloudTravelCm = FVector::ZeroVector;
	FIntVector CloudInitialWorldOrigin = FIntVector::ZeroValue;
	float CloudLayoutScaleCm = 900000.0f;
	float CloudDetailPhase = 0.0f;
	uint32 LastWeatherEpoch = 0;
	uint8 CurrentTerrainType = 0xff;
	// Exterior snow-climate at the player's landblock, resolved every frame independent of EnvCell
	// enclosure. The global snowfall driver keys off this rather than CurrentPrecipitation so that
	// stepping into a snow-region building (where local precipitation is suppressed) does not zero
	// the driver and melt the exterior snow (#1074).
	bool bPlayerRegionSnowClimate = false;
	EAcEnvironmentPrecipitationFamilyV1 CurrentPrecipitation =
		EAcEnvironmentPrecipitationFamilyV1::None;
	float ShelterTraceCountdown = 0.0f;
	float ShelterAmount = 0.0f;
	float ShelterCoveredFraction = 0.0f;
	// Tree canopies count as cover though a tree's collision body is only its trunk: the shelter test and
	// the rain drops each test the canopies around them (FAcWeatherCanopies).
	FAcWeatherCanopies ShelterCanopies;
	FAcWeatherCanopies RainDropCanopies;
	float RainDropCanopyCountdown = 0.0f;
	bool bShelterUsesFallback = false;
	bool bWarnedShelterFallback = false;
	float NextLightningSeconds = 0.0f;
	float LightningRemaining = 0.0f;
	float LightningDuration = 0.0f;
	uint32 LightningStrikeSeed = 0;
	uint8 LightningStrikeKind = 0;
	float LightningDistanceMeters = 0.0f;
	bool bManualLightningRequested = false;
	int32 ManualLightningForcedType = -1;
	bool bLightningCapturePending = false;
	bool bLightningCaptureReduced = false;
	// PR-F thunder trigger queue: one record per lightning strike, drained by UAcAudioDomain each frame.
	// Bounded (a full queue is a counted anomaly, never in-spec since Audio drains every frame). The seq is
	// monotonic WITHIN an epoch -- (Epoch, Seq) is the unique exactly-once key -- and both the queue and the
	// seq reset on an epoch change / teardown.
	static constexpr int32 kThunderQueueCap = 8;
	TArray<FAcThunderTrigger> ThunderTriggers;
	uint32 ThunderTriggerSeq = 0;
	uint64 ThunderOverflowCount = 0;
	bool bLightningActive = false; // thunder scheduling eligible this frame (see IsLightningActive)
	bool bWeatherFrameValid = false;
	// The eased values UpdateTransitionResidual compares frame to frame, each over its range.
	static constexpr int32 TransitionValueCount = 19;
	float LastEasedValues[TransitionValueCount] = {};
	bool bHaveEasedValues = false;
	float TransitionResidual = 1.0f;
	uint32 TransitionSamples = 0;
	// Forced-lightning (ac.weather.ForceLightning) is a re-armable test toggle; without a floor a per-frame
	// 0->1 re-arm could enqueue a strike every frame and overflow the in-flight cap. Rate-limit forced
	// strikes to this interval so the bound (max in-flight = ceil(maxDelay/interval) + scheduled + burst)
	// holds: max thunder delay ~= 1400 m / 343 m/s ~= 4.1 s, so 4.1/1.0 = ~5 forced + ~1 scheduled <= 8.
	static constexpr float kMinForcedLightningInterval = 1.0f;
	float LastForcedLightningSeconds = -1000.0f;
	uint32 LightningEventIndex = 0;
	uint32 LightningScheduleIndex = 0;
	bool bStormActiveLastFrame = false;
	bool bProfileStormCapable = false;
	int32 CaptureMotionFrameIndex = 0;
	float CaptureMotionCountdown = 0.0f;
	float WeatherClock = 0.0f;
	float RainDropSpawnBudget = 0.0f;
	uint32 RainDropRandomState = 0x5241494e;
	uint64 NextRainImpactId = 1;
	bool bRainImpactFamilyActive = false;
	bool bForceLightningConsumed = false;
	bool bConfigured = false;
};
