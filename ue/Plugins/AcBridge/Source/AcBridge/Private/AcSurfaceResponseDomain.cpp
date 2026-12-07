// Weather surface-response domain core: lifecycle, tick, environment publication/spatial, drivers.
// UAcSurfaceResponseDomain is declared once in the public header and implemented across
// several translation units; this file carries the domain lifecycle, TickDomain, environment-state publication + spatial service, and MPC drivers. Pure code motion split out of
// AcSurfaceResponseDomain.cpp -- behavior is unchanged.

#include "AcSurfaceResponseDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcWeatherDomain.h"
#include "AcWorldStreamer.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarPlayerSettings.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSurfaceMath.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

#include "AcSurfaceResponseInternal.h"

static EAcWeatherEffectsQualityV1 EnvironmentWeatherQuality(int32 Quality)
{
	switch (FMath::Clamp(Quality, 0, 3))
	{
	case 1: return EAcWeatherEffectsQualityV1::Low;
	case 2: return EAcWeatherEffectsQualityV1::High;
	case 3: return EAcWeatherEffectsQualityV1::Ultra;
	default: return EAcWeatherEffectsQualityV1::Off;
	}
}

static constexpr float FootClearanceRadiusCm = 35.0f;
static constexpr float SnowHeightCmPerDisplacementScale = 12.0f;
static constexpr float FootClearanceSlopeRadiusPerHeight = 0.4f;
static constexpr float DeepSnowTrackCenterStartCm = 15.0f;
static constexpr float DeepSnowTrackCenterFullCm = 45.0f;
static constexpr float DeepSnowTrackCenterMaxBlend = 1.0f;
static constexpr float FootContactHeightToleranceCm = 12.0f;
static constexpr float FootContactSweepSpacingCm = 30.0f;
static constexpr float FootContactDedupeCm = 8.0f;
static constexpr float MaxFootContactSweepCm = 600.0f;
static constexpr int32 MaxFootContactSweepSamples = 10;
static constexpr float SnowFixedStep = 0.1f;

static constexpr float TerrainHistoryCommitSeconds = 0.5f;

static TAutoConsoleVariable<int32> CVarSurfaceEnabled(TEXT("ac.weather.surface.Enabled"), 1,
	TEXT("Master weather surface-response gate (0 = surfaces stay dry; ADR 0016)."));
// Developer override, not the durable player setting (ADR 0016 section 7).
static TAutoConsoleVariable<float> CVarForceWetness(TEXT("ac.weather.surface.ForceWetness"), -1.0f,
	TEXT("Force surface wetness for testing (-1 = authored, otherwise 0..1)."));
static TAutoConsoleVariable<float> CVarForceSnow(TEXT("ac.weather.surface.ForceSnow"), -1.0f,
	TEXT("Force the global snowfall rate for testing; spatial gates remain authored "
		"(-1 = authored, otherwise 0..1)."));
static TAutoConsoleVariable<float> CVarForceSnowClimate(
	TEXT("ac.weather.surface.ForceSnowClimate"), -1.0f,
	TEXT("Override the authored world snow-climate gate for testing "
		"(-1 = authored, otherwise 0..1; road and shelter gates remain authored)."));
static TAutoConsoleVariable<int32> CVarResetSnowHistory(
	TEXT("ac.weather.surface.ResetSnowHistory"), 0,
	TEXT("Set to 1 to clear accumulated terrain, static, dynamic, and trail snow history; "
		"automatically returns to 0."));
static TAutoConsoleVariable<int32> CVarSurfaceDebugResponse(
	TEXT("ac.weather.surface.DebugResponse"), 0,
	TEXT("Surface diagnostic (0=off, 1=identity, 2=wet gate, 3=snow gate, "
		"4=puddle affinity, 5=collection, 6=slope, 7=final puddle, 8=runoff)."));
// Wet-surface gloss under the remaster: the 150-lux moon turns the authored wet response
// (1.0) into a mirror streak across whole hillsides; 0.4 keeps a believable soft sheen
// (user-picked, s5 storm pass). NOTE the terrain splat only honors this cvar as of that
// pass -- the MF never consumed it before (import_assets.py build_surface_weather_mf).
static TAutoConsoleVariable<float> CVarWetPresentationScale(
	TEXT("ac.weather.surface.WetPresentationScale"), 0.4f,
	TEXT("Scale visible wet darkening/gloss (0=dry, 0.4=default soft sheen, 1=authored, max 3)."));
// Night counterpart (issue #1009 s5 weather pass 2): at 0.4 a single lamppost's grazing wet
// specular still mirror-streaks a whole hillside once the sky is dark. ac.weather.surface.
// WetPresentationScale blends toward THIS by the same night blend the *Night lighting anchors
// use (UAcLightingController::GetNightBlend), so day keeps its sheen and only the night
// surface calms (0.2, user-picked live A/B). -1 = follow the day value.
static TAutoConsoleVariable<float> CVarWetPresentationScaleNight(
	TEXT("ac.weather.surface.WetPresentationScaleNight"), 0.2f,
	TEXT("ac.weather.surface.WetPresentationScale at the authored-night anchor; blended by the "
		"night blend. 0.2 default; -1 = follow the day value."));
static TAutoConsoleVariable<float> CVarSnowDisplacementScale(
	TEXT("ac.weather.surface.SnowDisplacementScale"), 3.0f,
	TEXT("Scale Ultra snow-shell displacement (0 = flat, 1 = 12 cm, max 10 = 120 cm)."));

static TAutoConsoleVariable<int32> CVarUltraSnowEveryFrame(
	TEXT("ac.weather.surface.UltraSnowEveryFrame"), 0,
	TEXT("Update Ultra persistent snow every rendered frame (0 = fixed 10 Hz, 1 = every frame)."));

static TAutoConsoleVariable<int32> CVarReloadDevelopmentWaterRoutes(
	TEXT("ac.environment.ReloadWaterRoutes"), 0,
	TEXT("Set to 1 to validate and activate Classic routes from WaterArtifactDirectory."));

static float CurrentFootClearanceRadiusCm()
{
	const float Scale = FMath::Clamp(
		CVarSnowDisplacementScale.GetValueOnGameThread(), 0.0f, 10.0f);
	return FootClearanceRadiusCm + Scale * SnowHeightCmPerDisplacementScale *
		FootClearanceSlopeRadiusPerHeight;
}

static float CurrentTrackCenterBlend()
{
	const float HeightCm = FMath::Clamp(
		CVarSnowDisplacementScale.GetValueOnGameThread(), 0.0f, 10.0f) *
		SnowHeightCmPerDisplacementScale;
	return FMath::GetMappedRangeValueClamped(
		FVector2D(DeepSnowTrackCenterStartCm, DeepSnowTrackCenterFullCm),
		FVector2D(0.0f, DeepSnowTrackCenterMaxBlend), HeightCm);
}

void UAcSurfaceResponseDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	EnvironmentStatePublisher.Initialize();
	EnvironmentSpatialService.BeginFrame(
		EnvironmentStatePublisher.GetState().EnvironmentStateGeneration, 0, false);
	Subsystem = &Owner;
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Weather = Owner.GetDomain<UAcWeatherDomain>();
	RenditionSubsystem = Owner.GetWorld() && Owner.GetWorld()->GetGameInstance()
		? Owner.GetWorld()->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>()
		: nullptr;
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	CharacterPresentation = Owner.GetDomain<UAcCharacterPresentationDomain>();
	EnvironmentInteraction = Owner.GetDomain<UAcEnvironmentInteractionDomain>();
	TerrainSnowDepthHistory.Init(0.0f, 65536);
	TerrainSnowHistoryTotalIntegral.Init(0.0, 65536);
	TerrainSnowHistoryFallIntegral.Init(0.0, 65536);
	TerrainSnowHistoryDryIntegral.Init(0.0, 65536);
	bSurfaceDetailEnabled = UMattekarPlayerSettings::Get()->GetSurfaceDetailEnabled();
	UpdateContactDemand(false);
}

void UAcSurfaceResponseDomain::SetSurfaceDetailEnabled(bool bEnabled)
{
	if (bSurfaceDetailEnabled == bEnabled) { return; }
	bSurfaceDetailEnabled = bEnabled;
	if (!bSurfaceDetailEnabled)
	{
		if (Assets) { Assets->SetSurfaceShaderTier(0); }
		UpdateContactDemand(false);
		ClearDrivers();
		ReleaseSurfaceResources();
	}
}

void UAcSurfaceResponseDomain::Deinitialize()
{
	EnvironmentStatePublisher.Invalidate(true);
	bLastPublishedFrameInWorld = false;
	EnvironmentSpatialService.BeginFrame(
		EnvironmentStatePublisher.GetState().EnvironmentStateGeneration, 0, false);
	if (EnvironmentInteraction && ContactDemandLease.IsValid())
	{
		EnvironmentInteraction->ReleaseDemand(ContactDemandLease);
	}
	ContactDemandLease = {};
	ResetSnow();
	Subsystem = nullptr;
	Assets = nullptr;
	Weather = nullptr;
	RenditionSubsystem = nullptr;
	Streamer = nullptr;
	Mirror = nullptr;
	CharacterPresentation = nullptr;
	EnvironmentInteraction = nullptr;
	Wetness = 0.0f;
	SnowDepthA = nullptr;
	SnowDepthB = nullptr;
	SnowGate = nullptr;
	SnowHistorySeed = nullptr;
	SnowUpdateMID = nullptr;
	SnowGateCpu.Reset();
	TerrainSnowDepthHistory.Reset();
	TerrainSnowHistoryTotalIntegral.Reset();
	TerrainSnowHistoryFallIntegral.Reset();
	TerrainSnowHistoryDryIntegral.Reset();
	TerrainSnowTiles.Reset();
	StaticSnowHistory.Reset();
	BoundStaticSnowPlacements.Reset();
	BoundStaticSnowPlacementIndices.Reset();
	BoundStaticSnowKeys.Reset();
	StaticInactiveQueue.Reset();
	StaticInactiveHead = 0;
	StaticUpdateCursor = 0;
	StaticBindingsRevision = 0;
	StaticSnowGateCache.Reset();
	StaticSpatialRegistrationHandles.Reset();
	StaticSpatialDesiredRegistrations.Reset();
	StaticSpatialDesiredGroupReferences.Reset();
	ActiveStaticSpatialGroupKeys.Reset();
	StaticSpatialServiceGeneration = 0;
	StaticSpatialDesiredBindingsRevision = 0;
	StaticSpatialReconciledBindingsRevision = 0;
	StaticSpatialRejectionCount = 0;
	StaticSpatialCapOmissionCount = 0;
	StaticSpatialCapOmittedPlacementCount = 0;
	StaticSpatialCapOmissionLogBucket = 0;
	bStaticSpatialReconcilePending = true;
	DynamicSnowHistory.Reset();
	ActiveDynamicSnowKeys.Reset();
	DynamicInactiveQueue.Reset();
	DynamicInactiveHead = 0;
	DynamicBridgeEpoch = 0;
	DynamicUpdateRemainder = 0.0f;
	bDynamicHistoryIndoors = false;
	TrailHistory.Reset();
	WaterRainRouteCursors.Reset();
	WaterRainMasks.Reset();
	ClassicWaterRainRouteHandles.Reset();
	// Safety-net clear: Water deinitializes before SurfaceResponse (reverse order) and has
	// already unregistered its handles, so this is normally empty.
	WaterSurfaceRegistrations.Reset();
	++WaterRainCursorWindowRevision;
	NextWaterSurfaceRegistrationSerial = 1;
	NextWaterRainRouteGeneration = 1;
	LastWaterRainRouteWeatherSeconds = 0.0;
	bWaterRainRoutesNeedRegistration = false;
}

void UAcSurfaceResponseDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const bool bShaderTierReady = Assets && Assets->IsSurfaceShaderTierReady();
	const AcSurfaceResponsePrivate::FQualityPolicy QualityPolicy =
		AcSurfaceResponsePrivate::FQualityPolicy::Resolve(bSurfaceDetailEnabled && bShaderTierReady,
			CVarSurfaceEnabled.GetValueOnGameThread() != 0,
			Weather ? Weather->GetEffectiveQuality() : 0);
	TickWaterRainRoutes();
	if (CVarResetSnowHistory.GetValueOnGameThread() != 0)
	{
		CVarResetSnowHistory.AsVariable()->Set(0, ECVF_SetByConsole);
		ClearSnowHistoryForTesting();
		UE_LOG(LogAcWeather, Log, TEXT("AC surface snow: history cleared by developer override"));
	}
	if (CharacterPresentation)
	{
		CharacterPresentation->SetDynamicSurfaceWeatherEnabled(
			QualityPolicy.bEnabled &&
			(!Ctx.bInWorld || !Ctx.WorldPresentation().bSuppressOverworld));
	}

	// Anchored to the mirrored world; no-op (and reset to dry) on the out-of-world/stall ticks.
	const bool bCoverageValid = Streamer && Streamer->IsCoverageWorldValid();
	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	const FWorldPresentationContextV1& WorldPresentation = Ctx.WorldPresentation();
	const bool bFrameContextValid = AcSurfaceResponsePrivate::IsShaderFrameContextValid(
		Ctx.bInWorld, Ctx.Frame != nullptr, Ctx.World != nullptr,
		Presentation.bCoherent, WorldPresentation.bCoherent,
		Presentation.SourceEpoch.IsValid(),
		Presentation.SourceEpoch == WorldPresentation.SourceEpoch,
		Weather != nullptr && Weather->IsWeatherFrameValid(), bCoverageValid);
	if (Assets)
	{
		Assets->SetSurfaceShaderTier(
			AcSurfaceResponsePrivate::SelectShaderTier(QualityPolicy, bFrameContextValid));
	}
	UpdateContactDemand(QualityPolicy.ShouldHoldContactDemand(bFrameContextValid));
	if (!QualityPolicy.bEnabled)
	{
		ClearDrivers();
		ReleaseSurfaceResources();
		PublishEnvironmentState(Ctx, bCoverageValid);
		return;
	}
	if (!bFrameContextValid)
	{
		ClearDrivers();
		PublishEnvironmentState(Ctx, bCoverageValid);
		return;
	}

	// Read the smoothed ADR 0015 weather seam -- never the client directly.
	const float RainIntensity = Weather ? Weather->GetSurfaceRainIntensity() : 0.0f;
	const FVector2D Wind = Weather ? Weather->GetSurfaceWind() : FVector2D::ZeroVector;

	AdvanceWetness(RainIntensity, Dt);

	const float ForcedSnow = CVarForceSnow.GetValueOnGameThread();
	const float SnowfallRate = ForcedSnow >= 0.0f ? AcSurfaceMath::Clamp01(ForcedSnow)
		: (Weather ? Weather->GetSnowfallRate() : 0.0f);
	AdvanceSnowHistoryClock(Ctx, Dt, SnowfallRate);
	MaintainTrailHistory();
	const bool bUltra = QualityPolicy.bTracksAndDisplacement;
	constexpr float SnowActivityEpsilon = 0.0001f;
	const bool bSnowfallActive = SnowfallRate >= SnowActivityEpsilon;
	const bool bSnowSimulationActive = bSnowfallActive || SnowDepthUpperBound > 0.0f;
	if (bSnowSimulationActive && !bSnowSimulationAwake)
	{
		bSnowSimulationAwake = true;
		UE_LOG(LogAcWeather, Log, TEXT("AC surface snow: accumulation simulation awake"));
	}
	UpdatePlayerSnowContacts(Ctx, bUltra, bSnowSimulationActive);
	if (QualityPolicy.bGroundBuffer && bSnowSimulationActive &&
		Ctx.PresentationFrame().bHavePlayerLandblock &&
		EnsureSnowResources(Ctx.World, bUltra))
	{
		if (SnowStartupScrubRemaining > 0.0f)
		{
			// See EnsureSnowResources: fresh targets are poisoned during the first PIE seconds.
			// Hold anchoring and accumulation until the window closes, then scrub both targets so
			// the first real draw provably starts from black.
			SnowStartupScrubRemaining -= FMath::Max(Dt, 0.0f);
			if (SnowStartupScrubRemaining <= 0.0f)
			{
				UKismetRenderingLibrary::ClearRenderTarget2D(Ctx.World, SnowDepthA, FLinearColor::Black);
				UKismetRenderingLibrary::ClearRenderTarget2D(Ctx.World, SnowDepthB, FLinearColor::Black);
				bSnowUsesA = true;
			}
			WriteDrivers(Ctx.World, RainIntensity, SnowfallRate, Wind,
				QualityPolicy.bRainImpacts);
			PublishEnvironmentState(Ctx, bCoverageValid);
			return;
		}
		AdvanceSnowGroundBuffer(Ctx, Dt, bUltra, bSnowfallActive, SnowfallRate);
	}
	else if (!QualityPolicy.bGroundBuffer)
	{
		ReleaseSurfaceResources();
		AdvanceDirectSnowCoverDepth(Ctx, Dt, bSnowfallActive, SnowfallRate);
	}
	UpdateStaticSnowHistory();
	UpdateDynamicSnowHistory(Ctx);
	Streamer->SetSnowShellWindow(bUltra && bHaveSnowAnchor && Ctx.PresentationFrame().bHavePlayerLandblock &&
		(bSnowfallActive || SnowDepthUpperBound > 0.0f), Ctx.PresentationFrame().PlayerLandblock, AcSurfaceResponsePrivate::SnowWindowRadius);
	WriteDrivers(Ctx.World, RainIntensity, SnowfallRate, Wind,
		QualityPolicy.bRainImpacts);
	PublishEnvironmentState(Ctx, bCoverageValid);
}

void UAcSurfaceResponseDomain::TickWaterRainRoutes()
{
	MaintainWaterRainRouteCursors(Weather
		? static_cast<double>(Weather->GetWeatherClockSeconds())
		: LastWaterRainRouteWeatherSeconds);
	if (CVarReloadDevelopmentWaterRoutes.GetValueOnGameThread() != 0)
	{
		CVarReloadDevelopmentWaterRoutes.AsVariable()->Set(0, ECVF_SetByConsole);
		ReloadDevelopmentWaterRainRoutes();
	}
	if (bWaterRainRoutesNeedRegistration)
	{
		FString Error;
		if (!RegisterConfiguredClassicWaterRainRoutes(Error))
		{
			UE_LOG(LogAcWeather, Error, TEXT("AC water route registration failed: %s"), *Error);
		}
	}
}

void UAcSurfaceResponseDomain::AdvanceWetness(float RainIntensity, float Dt)
{
	const float Force = CVarForceWetness.GetValueOnGameThread();
	if (Force >= 0.0f)
	{
		Wetness = AcSurfaceMath::Clamp01(Force);
	}
	else
	{
		// P1 replaced the player-local EnvCell interim with a per-pixel baked coverage gate in
		// MF_AcSurfaceWeather. The durable state is therefore global: entering an interior must not
		// make every exposed surface in the streamed world dry. Coverage gates the state at shading
		// time, while open terrain continues trending toward the authored rain intensity.
		const float Target = AcSurfaceMath::WetnessTarget(RainIntensity, 1.0f);
		// The scalar approach is rate * elapsed time and clamps at Target, so it needs no
		// fixed-size substep. Do not cap per-frame Dt here: discarding elapsed time makes the
		// weather-scale curve run slower below 10 FPS.
		Wetness = AcSurfaceMath::ApproachAsym(Wetness, Target, FMath::Max(Dt, 0.0f),
			AcSurfaceMath::WetPerSec, AcSurfaceMath::DryPerSec);
	}
}

void UAcSurfaceResponseDomain::AdvanceSnowHistoryClock(
	const FAcFrameContextV2& Ctx, float Dt, float SnowfallRate)
{
	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	const float RawClimateOverride = CVarForceSnowClimate.GetValueOnGameThread();
	const float SnowClimateOverride = RawClimateOverride >= 0.0f
		? AcSurfaceMath::Clamp01(RawClimateOverride) : -1.0f;
	if (!FMath::IsNearlyEqual(SnowClimateOverride, LastSnowClimateOverride))
	{
		CommitTerrainSnowWindowHistory();
		// Climate changes are frame-driven while static and dynamic histories update on bounded
		// cadences. Preserve existing depth, but do not settle the prior climate interval through
		// the new gate at the next scheduled record update.
		RebaseStaticSnowHistoryIntegrals();
		RebaseDynamicSnowHistoryIntegrals();
		LastSnowClimateOverride = SnowClimateOverride;
		StaticSnowGateCache.Reset();
		SnowSettlementGateCache.Reset();
		bHaveSnowAnchor = false;
	}
	const double HistoryDt = static_cast<double>(FMath::Max(Dt, 0.0f));
	// Advance world snow time only when the player's landblock -- and thus the climate the global
	// snowfall driver reflects (#1074) -- is known. On a coherent in-world transition frame with no
	// player location, freeze the integrals (neither accumulate nor melt) rather than counting the
	// unknown as dry time and melting persistent snow. The active GPU window and reanchor are
	// likewise skipped without an anchor, so this keeps the durable and live paths coherent.
	if (Presentation.bHavePlayerLandblock)
	{
		TerrainSnowTotalIntegral += HistoryDt;
		TerrainSnowFallIntegral += static_cast<double>(AcSurfaceMath::Clamp01(SnowfallRate)) * HistoryDt;
		if (SnowfallRate <= 0.0f) { TerrainSnowDryIntegral += HistoryDt; }
	}
	if (bDynamicHistoryIndoors != Ctx.WorldPresentation().bSuppressOverworld)
	{
		// The dynamic updater runs at 4 Hz, but enclosure transitions are frame-driven. Rebase
		// every cached record at both edges so even an enter/exit pair within one cadence cannot
		// fold enclosed time into the next exterior accumulation or melt delta.
		RebaseDynamicSnowHistoryIntegrals();
		bDynamicHistoryIndoors = Ctx.WorldPresentation().bSuppressOverworld;
	}
}

void UAcSurfaceResponseDomain::UpdatePlayerSnowContacts(
	const FAcFrameContextV2& Ctx, bool bUltra, bool bSnowSimulationActive)
{
	PlayerSnowFootL = FLinearColor::Transparent;
	PlayerSnowFootR = FLinearColor::Transparent;
	PlayerSnowKneeL = FLinearColor::Transparent;
	PlayerSnowKneeR = FLinearColor::Transparent;
	PlayerSnowTrailStartL = FLinearColor::Transparent;
	PlayerSnowTrailEndL = FLinearColor::Transparent;
	PlayerSnowTrailStartR = FLinearColor::Transparent;
	PlayerSnowTrailEndR = FLinearColor::Transparent;
	const FAcEnvironmentContactFrame* ContactFrame = EnvironmentInteraction
		? &EnvironmentInteraction->GetContactFrame() : nullptr;
	if (bUltra && bSnowSimulationActive && Ctx.PresentationFrame().bHavePlayerPose &&
		ContactFrame && ContactFrame->bValid &&
		ContactFrame->SourceFrameIndex == Ctx.PresentationFrame().SourceFrameIndex &&
		ContactFrame->PlayerFeet.Num() == 2)
	{
		const FIntVector Origin = Ctx.World->OriginLocation;
		const FVector2D Center(
			static_cast<float>(Ctx.PresentationFrame().PlayerUeLocation.X + Origin.X),
			static_cast<float>(Ctx.PresentationFrame().PlayerUeLocation.Y + Origin.Y));
		const FAcEnvironmentFootContactV1* LeftContact = nullptr;
		const FAcEnvironmentFootContactV1* RightContact = nullptr;
		for (const FAcEnvironmentFootContactV1& Contact : ContactFrame->PlayerFeet)
		{
			if (Contact.bRight) { RightContact = &Contact; }
			else { LeftContact = &Contact; }
		}
		if (LeftContact == nullptr || RightContact == nullptr)
		{
			PendingPlayerFootContacts.Reset();
			LastSnowContactSourceEpoch = {};
			LastSnowContactGeneration = 0;
		}
		else
		{
			const FVector2D LeftFoot(LeftContact->FootAbsoluteCm.X, LeftContact->FootAbsoluteCm.Y);
			const FVector2D RightFoot(RightContact->FootAbsoluteCm.X, RightContact->FootAbsoluteCm.Y);
			const FVector2D LeftKnee(LeftContact->KneeAbsoluteCm.X, LeftContact->KneeAbsoluteCm.Y);
			const FVector2D RightKnee(RightContact->KneeAbsoluteCm.X, RightContact->KneeAbsoluteCm.Y);
			const double LowestFootZ = FMath::Min(
				LeftContact->FootAbsoluteCm.Z, RightContact->FootAbsoluteCm.Z);
			const bool bLeftContact = LeftContact->FootAbsoluteCm.Z <=
				LowestFootZ + FootContactHeightToleranceCm;
			const bool bRightContact = RightContact->FootAbsoluteCm.Z <=
				LowestFootZ + FootContactHeightToleranceCm;
			const float ClearanceRadiusCm = CurrentFootClearanceRadiusCm();
			// Both animated lower legs temporarily displace the live shell. Ground-contact gating is
			// retained below for durable tracks, so an airborne foot does not leave a footprint.
			PlayerSnowFootL = FLinearColor(LeftFoot.X, LeftFoot.Y, ClearanceRadiusCm, 1.0f);
			PlayerSnowFootR = FLinearColor(RightFoot.X, RightFoot.Y, ClearanceRadiusCm, 1.0f);
			PlayerSnowKneeL = FLinearColor(LeftKnee.X, LeftKnee.Y, 0.0f, 1.0f);
			PlayerSnowKneeR = FLinearColor(RightKnee.X, RightKnee.Y, 0.0f, 1.0f);
			// Deep snow is plowed by the character's passage, but animated knee midpoints oscillate
			// through the gait and turn that passage into a heading-dependent sawtooth. Ground contact
			// still comes from the evaluated feet; only the deep-snow stamp position converges on the
			// authoritative movement centerline.
			const FVector2D PassageCenter = Center;
			const float TrackCenterBlend = CurrentTrackCenterBlend();
			const FVector2D LeftTrack = FMath::Lerp(LeftFoot, PassageCenter, TrackCenterBlend);
			const FVector2D RightTrack = FMath::Lerp(RightFoot, PassageCenter, TrackCenterBlend);
			if (bLeftContact)
			{
				const FVector2D Start = bHaveLastCommittedTrackL ? LastCommittedTrackL : LeftTrack;
				PlayerSnowTrailStartL = FLinearColor(Start.X, Start.Y, AcSurfaceResponsePrivate::FootTrackRadiusCm, 1.0f);
				PlayerSnowTrailEndL = FLinearColor(LeftTrack.X, LeftTrack.Y, 0.0f, 1.0f);
			}
			if (bRightContact)
			{
				const FVector2D Start = bHaveLastCommittedTrackR ? LastCommittedTrackR : RightTrack;
				PlayerSnowTrailStartR = FLinearColor(Start.X, Start.Y, AcSurfaceResponsePrivate::FootTrackRadiusCm, 1.0f);
				PlayerSnowTrailEndR = FLinearColor(RightTrack.X, RightTrack.Y, 0.0f, 1.0f);
			}

			const FAcEnvironmentMoverContactV1* PlayerBody = nullptr;
			for (const FAcEnvironmentMoverContactV1& Mover : ContactFrame->Movers)
			{
				if (Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody)
				{
					PlayerBody = &Mover;
					break;
				}
			}
			const bool bContinuousConsumer = LastSnowContactGeneration != 0 &&
				LastSnowContactSourceEpoch == ContactFrame->SourceEpoch &&
				LastSnowContactGeneration + 1 == ContactFrame->ContactGeneration;
			const bool bHavePreviousPose = bContinuousConsumer && LeftContact->bHasSweep &&
				RightContact->bHasSweep && PlayerBody != nullptr && PlayerBody->bHasSweep;
			const double PreviousLowestFootZ = bHavePreviousPose ? FMath::Min(
				LeftContact->SweepStartAbsoluteCm.Z,
				RightContact->SweepStartAbsoluteCm.Z) : 0.0;
			const bool bPreviousLeftContact = bHavePreviousPose &&
				LeftContact->SweepStartAbsoluteCm.Z <=
					PreviousLowestFootZ + FootContactHeightToleranceCm;
			const bool bPreviousRightContact = bHavePreviousPose &&
				RightContact->SweepStartAbsoluteCm.Z <=
					PreviousLowestFootZ + FootContactHeightToleranceCm;
			const FVector2D PreviousCenter = bHavePreviousPose
				? FVector2D(PlayerBody->StartAbsoluteCm.X, PlayerBody->StartAbsoluteCm.Y)
				: PassageCenter;
			const FVector2D PreviousLeftTrack = FMath::Lerp(
				FVector2D(LeftContact->SweepStartAbsoluteCm.X,
					LeftContact->SweepStartAbsoluteCm.Y), PreviousCenter, TrackCenterBlend);
			const FVector2D PreviousRightTrack = FMath::Lerp(
				FVector2D(RightContact->SweepStartAbsoluteCm.X,
					RightContact->SweepStartAbsoluteCm.Y), PreviousCenter, TrackCenterBlend);

			auto QueueContact = [&](const FVector2D& Foot, bool bRight,
				bool bPreviousContact, const FVector2D& PreviousFoot)
			{
				const float Distance = bPreviousContact
					? FVector2D::Distance(PreviousFoot, Foot) : 0.0f;
				const bool bSweep = bPreviousContact && Distance <= MaxFootContactSweepCm;
				const int32 SampleCount = bSweep ? FMath::Clamp(
					FMath::CeilToInt(Distance / FootContactSweepSpacingCm), 1,
					MaxFootContactSweepSamples) : 1;
				for (int32 SampleIndex = 1; SampleIndex <= SampleCount; ++SampleIndex)
				{
					const float Alpha = bSweep ? static_cast<float>(SampleIndex) / SampleCount : 1.0f;
					const FVector2D Sample = FMath::Lerp(PreviousFoot, Foot, Alpha);
					bool bDuplicate = false;
					for (int32 Index = PendingPlayerFootContacts.Num() - 1; Index >= 0; --Index)
					{
						const FAcPendingSnowFootContact& Existing = PendingPlayerFootContacts[Index];
						if (Existing.bRight == bRight)
						{
							bDuplicate = FVector2D::Distance(Existing.Position, Sample) < FootContactDedupeCm;
							break;
						}
					}
					if (bDuplicate) { continue; }
					if (PendingPlayerFootContacts.Num() >= AcSurfaceResponsePrivate::MaxTrackSamples)
					{
						PendingPlayerFootContacts.RemoveAt(0, 1, EAllowShrinking::No);
					}
					PendingPlayerFootContacts.Emplace(Sample, bRight);
				}
			};
			if (bLeftContact)
			{
				QueueContact(LeftTrack, false, bPreviousLeftContact, PreviousLeftTrack);
			}
			if (bRightContact)
			{
				QueueContact(RightTrack, true, bPreviousRightContact, PreviousRightTrack);
			}
			LastSnowContactSourceEpoch = ContactFrame->SourceEpoch;
			LastSnowContactGeneration = ContactFrame->ContactGeneration;
		}
	}
	else
	{
		PendingPlayerFootContacts.Reset();
		LastSnowContactSourceEpoch = {};
		LastSnowContactGeneration = 0;
	}
}

void UAcSurfaceResponseDomain::AdvanceSnowGroundBuffer(const FAcFrameContextV2& Ctx,
	float Dt, bool bUltra, bool bSnowfallActive, float SnowfallRate)
{
	if (!bHaveSnowAnchor || SnowAnchorWord != Ctx.PresentationFrame().PlayerLandblock)
	{
		ReanchorSnowWindow(Ctx.World, Ctx.PresentationFrame().PlayerLandblock, SnowfallRate);
	}
	PrewarmSnowSettlementGate(Ctx.PresentationFrame().PlayerLandblock,
		Ctx.PresentationFrame().PlayerAcLocalOrigin);
	const float PlayerSnowGate = SamplePlayerSnowGate(Ctx);
	// ReanchorSnowWindow fails while coverage/control planes are still streaming (common in
	// the first PIE seconds). Without an anchor the gate and seed textures have never been
	// written for this window, so accumulation steps would integrate their raw creation
	// contents; skip until the anchor lands. AdvanceSnow itself never publishes anchorless.
	const bool bEveryFrame = bHaveSnowAnchor && bUltra &&
		CVarUltraSnowEveryFrame.GetValueOnGameThread() != 0;
	if (!bHaveSnowAnchor)
	{
		SnowStepRemainder = 0.0f;
	}
	else if (bEveryFrame)
	{
		TArray<FLinearColor> TrackSamples;
		CollectTrackSamples(Ctx, TrackSamples);
		const float FrameDt = FMath::Max(Dt, 0.0f);
		AdvanceSnow(Ctx.World, SnowfallRate, FrameDt, FVector2D::ZeroVector,
			TrackSamples);
		SnowCoverDepth = AcSurfaceMath::AdvanceSnowDepthWeighted(SnowCoverDepth,
			SnowfallRate, PlayerSnowGate, FrameDt);
		SnowDepthUpperBound = AcSurfaceMath::AdvanceSnowDepthWeighted(SnowDepthUpperBound,
			bSnowfallActive ? SnowfallRate : 0.0f, 1.0f, FrameDt);
		SnowStepRemainder = 0.0f;
	}
	else
	{
		SnowStepRemainder += FMath::Max(Dt, 0.0f);
		int32 Steps = 0;
		while (SnowStepRemainder >= SnowFixedStep && Steps < 8)
		{
			TArray<FLinearColor> TrackSamples;
			if (bUltra) { CollectTrackSamples(Ctx, TrackSamples); }
			AdvanceSnow(Ctx.World, SnowfallRate, SnowFixedStep, FVector2D::ZeroVector,
				TrackSamples);
			SnowCoverDepth = AcSurfaceMath::AdvanceSnowDepthWeighted(SnowCoverDepth,
				SnowfallRate, PlayerSnowGate, SnowFixedStep);
			SnowDepthUpperBound = AcSurfaceMath::AdvanceSnowDepthWeighted(
				SnowDepthUpperBound, bSnowfallActive ? SnowfallRate : 0.0f, 1.0f,
				SnowFixedStep);
			SnowStepRemainder -= SnowFixedStep;
			++Steps;
		}
	}
	TerrainHistoryCommitRemainder += FMath::Max(Dt, 0.0f);
	if (TerrainHistoryCommitRemainder >= TerrainHistoryCommitSeconds)
	{
		CommitTerrainSnowWindowHistory();
	}
	if (!bSnowfallActive && SnowDepthUpperBound <= 0.0f)
	{
		// Depth is now provably zero throughout the window. Clear the hidden compaction
		// channel once so a later snowfall starts clean, then submit no more full-buffer
		// draws until snowfall wakes the simulation again.
		CommitTerrainSnowWindowHistory();
		UKismetRenderingLibrary::ClearRenderTarget2D(Ctx.World, SnowDepthA, FLinearColor::Black);
		UKismetRenderingLibrary::ClearRenderTarget2D(Ctx.World, SnowDepthB, FLinearColor::Black);
		bSnowUsesA = true;
		SnowCoverDepth = 0.0f;
		SnowStepRemainder = 0.0f;
		PendingPlayerFootContacts.Reset();
		bHaveLastCommittedTrackL = false;
		bHaveLastCommittedTrackR = false;
		bSnowSimulationAwake = false;
		PublishSnowBuffer();
		UE_LOG(LogAcWeather, Log, TEXT("AC surface snow: accumulation simulation dormant"));
	}
}

void UAcSurfaceResponseDomain::AdvanceDirectSnowCoverDepth(const FAcFrameContextV2& Ctx,
	float Dt, bool bSnowfallActive, float SnowfallRate)
{
	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	// The ground-buffer path above is gated on bHavePlayerLandblock; this Tier-1 direct
	// cover-depth advance must match it. SamplePlayerSnowGate returns 0 with no player landblock,
	// which the pure math reads as melt, so advancing here on a no-location frame would erode
	// persistent snow while the driver's climate is unknown (#1074). Freeze instead.
	if (Presentation.bHavePlayerLandblock)
	{
		const float FrameDt = FMath::Max(Dt, 0.0f);
		const float PlayerSnowGate = SamplePlayerSnowGate(Ctx);
		SnowCoverDepth = AcSurfaceMath::AdvanceSnowDepthWeighted(
			SnowCoverDepth, SnowfallRate, PlayerSnowGate, FrameDt);
		SnowDepthUpperBound = AcSurfaceMath::AdvanceSnowDepthWeighted(
			SnowDepthUpperBound, bSnowfallActive ? SnowfallRate : 0.0f, 1.0f, FrameDt);
	}
}

void UAcSurfaceResponseDomain::PublishEnvironmentState(
	const FAcFrameContextV2& Ctx, bool bCoverageValid)
{
	FAcEnvironmentPresentationInputsV1 Inputs;
	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	const FWorldPresentationContextV1& WorldPresentation = Ctx.WorldPresentation();
	Inputs.bFrameValid = Ctx.bInWorld && Ctx.Frame != nullptr && Ctx.World != nullptr &&
		Presentation.bCoherent && WorldPresentation.bCoherent &&
		Presentation.SourceEpoch.IsValid() &&
		Presentation.SourceEpoch == WorldPresentation.SourceEpoch;
	Inputs.bWeatherValid = Inputs.bFrameValid && Weather != nullptr &&
		Weather->IsWeatherFrameValid();
	Inputs.bSurfaceDetailEnabled = AcSurfaceResponsePrivate::FQualityPolicy::Resolve(
		bSurfaceDetailEnabled, CVarSurfaceEnabled.GetValueOnGameThread() != 0,
		Weather ? Weather->GetEffectiveQuality() : 0).bEnabled;
	Inputs.bCoverageValid = bCoverageValid;
	Inputs.bSnowBufferValid = SnowDepthA != nullptr && SnowDepthB != nullptr;
	Inputs.bSpatialServicesValid = Inputs.bFrameValid && Inputs.bCoverageValid &&
		Inputs.bSurfaceDetailEnabled;
	Inputs.WorldOrigin = Ctx.World ? Ctx.World->OriginLocation : FIntVector::ZeroValue;
	if (Inputs.bFrameValid)
	{
		Inputs.BridgeEpoch = Presentation.SourceEpoch.BridgeEpoch;
		Inputs.WorldEpoch = Presentation.SourceEpoch.WorldEpoch;
		Inputs.TeleportSequence = Presentation.SourceEpoch.LastAcceptedTeleportSequence;
		Inputs.SourceFrameSerial = Presentation.SourceFrameIndex;
		Inputs.PresentationGeneration = RenditionSubsystem
			? RenditionSubsystem->GetStatusSnapshotRef().CommittedGeneration : 0;
	}
	if (Weather)
	{
		Inputs.WeatherClockSeconds = Weather->GetWeatherClockSeconds();
		Inputs.Precipitation = Weather->GetPrecipitationFamily();
		Inputs.RainIntensity = Weather->GetSurfaceRainIntensity();
		Inputs.SnowfallRate = Weather->GetSnowfallRate();
		Inputs.SurfaceWind = Weather->GetSurfaceWind();
		Inputs.ShelterAmount = Weather->GetShelterAmount();
		Inputs.ExteriorExposure = 1.0f - Inputs.ShelterAmount;
		Inputs.WeatherEffectsQuality = EnvironmentWeatherQuality(Weather->GetEffectiveQuality());
	}
	Inputs.Wetness = Wetness;
	Inputs.SnowCoverDepth = SnowCoverDepth;
	Inputs.bIndoors = WorldPresentation.bSuppressOverworld;
	Inputs.bDungeonBreeze = WorldPresentation.bEnclosedInteriorKnown;
	const bool bOutOfWorldTransition = bLastPublishedFrameInWorld && !Ctx.bInWorld;
	bLastPublishedFrameInWorld = Ctx.bInWorld;
	if (bOutOfWorldTransition)
	{
		// An unsettled read may already have neutralized the publisher. Preserve the distinct
		// out-of-world contract boundary before publishing the coherent neutral frame.
		EnvironmentStatePublisher.Invalidate(true);
	}
	EnvironmentStatePublisher.Publish(Inputs);
	const FAcEnvironmentPresentationState& Published = EnvironmentStatePublisher.GetState();
	// This publication opens the bounded service window for domains ordered after
	// SurfaceResponse; the next SurfaceResponse publication closes and resets it.
	EnvironmentSpatialService.BeginFrame(Published.EnvironmentStateGeneration,
		Published.PresentationGeneration, Published.bSpatialServicesValid);
	// Reconcile legacy scenery only after BeginFrame so every registration is tagged with the
	// snapshot just published, never the previous presentation generation.
	ReconcileStaticSpatialRegistrations();
}

void UAcSurfaceResponseDomain::OnBridgeFrameUnsettled()
{
	if (Assets) { Assets->SetSurfaceShaderTier(0); }
	EnvironmentStatePublisher.Invalidate();
	const FAcEnvironmentPresentationState& Invalid = EnvironmentStatePublisher.GetState();
	EnvironmentSpatialService.BeginFrame(
		Invalid.EnvironmentStateGeneration, 0, false);
}

void UAcSurfaceResponseDomain::OnBridgeDisconnected()
{
	if (Assets) { Assets->SetSurfaceShaderTier(0); }
	EnvironmentStatePublisher.Invalidate(true);
	bLastPublishedFrameInWorld = false;
	const FAcEnvironmentPresentationState& Invalid = EnvironmentStatePublisher.GetState();
	EnvironmentSpatialService.BeginFrame(
		Invalid.EnvironmentStateGeneration, 0, false);
}

bool UAcSurfaceResponseDomain::RegisterEnvironmentSpatialPlacement(
	const FAcEnvironmentSpatialRegistrationV1& Registration,
	FAcEnvironmentSpatialRegistrationHandleV1& OutHandle)
{
	return EnvironmentSpatialService.Register(Registration, OutHandle);
}

bool UAcSurfaceResponseDomain::UnregisterEnvironmentSpatialPlacement(
	const FAcEnvironmentSpatialRegistrationHandleV1& Handle)
{
	return EnvironmentSpatialService.Unregister(Handle);
}

bool UAcSurfaceResponseDomain::QueryEnvironmentSpatialSample(FName OwnerId,
	uint64 EnvironmentStateGeneration, const FVector& AbsoluteWorldCm,
	FAcEnvironmentSpatialSampleV1& OutSample)
{
	OutSample = {};
	if (!EnvironmentSpatialService.AdmitSemanticQuery(OwnerId, EnvironmentStateGeneration) ||
		!Streamer)
	{
		return false;
	}
	uint32 LandblockWord = 0;
	FVector AcLocalOrigin = FVector::ZeroVector;
	if (!FAcEnvironmentSpatialServiceV1::ResolveAbsoluteSample(
		AbsoluteWorldCm, LandblockWord, AcLocalOrigin))
	{
		return false;
	}
	float SnowClimate = 0.0f;
	float SkyExposure = 0.0f;
	float RoadWeight = 0.0f;
	uint8 TerrainType = 0xff;
	if (!Streamer->TrySampleEnvironmentSurface(LandblockWord, AcLocalOrigin,
		LastSnowClimateOverride, SnowClimate, SkyExposure, RoadWeight, TerrainType))
	{
		return false;
	}
	// Absolute UE X/Y are AC centimetres with Y mirrored (see ResolveAbsoluteSample).
	float TerrainHeightCm = 0.0f;
	OutSample.bTerrainHeightValid = Streamer->GetTerrainHeightAtAcCm(
		AbsoluteWorldCm.X, -AbsoluteWorldCm.Y, TerrainHeightCm);
	OutSample.TerrainHeightAbsoluteCm = TerrainHeightCm;
	if (OutSample.bTerrainHeightValid)
	{
		// Central differences across the bilinear heightfield; AC Y is UE -Y.
		constexpr double NormalProbeCm = 60.0;
		const double AcX = AbsoluteWorldCm.X;
		const double AcY = -AbsoluteWorldCm.Y;
		float East = 0.0f, West = 0.0f, North = 0.0f, South = 0.0f;
		if (Streamer->GetTerrainHeightAtAcCm(AcX + NormalProbeCm, AcY, East) &&
			Streamer->GetTerrainHeightAtAcCm(AcX - NormalProbeCm, AcY, West) &&
			Streamer->GetTerrainHeightAtAcCm(AcX, AcY + NormalProbeCm, North) &&
			Streamer->GetTerrainHeightAtAcCm(AcX, AcY - NormalProbeCm, South))
		{
			const float SlopeUeX = (East - West) / static_cast<float>(2.0 * NormalProbeCm);
			const float SlopeUeY = -(North - South) / static_cast<float>(2.0 * NormalProbeCm);
			OutSample.TerrainNormal = FVector3f(-SlopeUeX, -SlopeUeY, 1.0f).GetSafeNormal(
				UE_SMALL_NUMBER, FVector3f::UpVector);
		}
	}
	float WaterSurfaceCm = 0.0f;
	OutSample.bWaterSurfaceValid = Streamer->GetWaterSurfaceHeightAtAcCm(
		AbsoluteWorldCm.X, -AbsoluteWorldCm.Y, WaterSurfaceCm);
	OutSample.WaterSurfaceAbsoluteCm = WaterSurfaceCm;
	OutSample.TerrainType = TerrainType;
	OutSample.EnvironmentStateGeneration = EnvironmentStateGeneration;
	OutSample.LandblockWord = LandblockWord;
	OutSample.AcLocalOrigin = AcLocalOrigin;
	OutSample.SnowClimate = AcSurfaceMath::Clamp01(SnowClimate);
	OutSample.SkyExposure = AcSurfaceMath::Clamp01(SkyExposure);
	OutSample.RoadWeight = AcSurfaceMath::Clamp01(RoadWeight);
	OutSample.WetnessDriver = AcSurfaceMath::Clamp01(Wetness);
	OutSample.TerrainSnowDepthM = SampleTerrainSnowHistory(LandblockWord, AcLocalOrigin);
	OutSample.bValid = true;
	return true;
}

float UAcSurfaceResponseDomain::GetSnowCameraCollisionHeightCm(
	const FVector2D& AbsoluteWorldXY) const
{
	if (!bSnowUltra || SnowCoverDepth <= 0.0f) { return 0.0f; }
	const float HeightScale = FMath::Clamp(
		CVarSnowDisplacementScale.GetValueOnGameThread(), 0.0f, 10.0f);
	if (HeightScale <= 0.0f) { return 0.0f; }

	const float GeometryDepth = AcSurfaceMath::Clamp01(SnowCoverDepth / 0.22f);
	FVector2D Wind = Weather ? Weather->GetSurfaceWind() : FVector2D::ZeroVector;
	Wind = Wind.SquaredLength() > 0.0001f ? Wind.GetSafeNormal() : FVector2D(0.83f, 0.55f).GetSafeNormal();
	const FVector2D Cross(-Wind.Y, Wind.X);
	const float U = FVector2D::DotProduct(AbsoluteWorldXY, Wind);
	const float V = FVector2D::DotProduct(AbsoluteWorldXY, Cross);
	const float LongDrift = 0.5f + 0.5f * FMath::Sin(U * 0.00055f + FMath::Sin(V * 0.0017f) * 1.15f);
	const float CrossDrift = 0.5f + 0.5f * FMath::Sin(V * 0.00105f + U * 0.00019f);
	const float Fine = 0.5f + 0.5f * FMath::Sin(
		FVector2D::DotProduct(AbsoluteWorldXY, FVector2D(0.0037f, -0.0029f)) +
		FMath::Sin(U * 0.0008f));
	const float Field = AcSurfaceMath::Clamp01(LongDrift * 0.52f + CrossDrift * 0.30f + Fine * 0.18f);
	const float Threshold = FMath::Lerp(0.82f, 0.36f, GeometryDepth);
	const float T = AcSurfaceMath::Clamp01((Field - (Threshold - 0.10f)) /
		(1.02f - (Threshold - 0.10f)));
	const float SmoothBank = T * T * (3.0f - 2.0f * T);
	return SmoothBank * GeometryDepth * HeightScale * SnowHeightCmPerDisplacementScale;
}

void UAcSurfaceResponseDomain::WriteDrivers(UWorld* World, float RainIntensity, float SnowfallRate,
	FVector2D Wind, bool bRainImpactsEnabled)
{
	if (!Assets || !Assets->WeatherMPC)
	{
		if (!bWarnedNoMpc)
		{
			UE_LOG(LogAcWeather, Log, TEXT("AC surface: MPC_AcWeather absent; surfaces stay dry"));
			bWarnedNoMpc = true;
		}
		return;
	}
	if (!World) { return; }
	UMaterialParameterCollectionInstance* Inst = World->GetParameterCollectionInstance(Assets->WeatherMPC);
	if (!Inst) { return; }
	Inst->SetScalarParameterValue(TEXT("Wetness"), Wetness);
	Inst->SetScalarParameterValue(TEXT("RainIntensity"), bRainImpactsEnabled
		? AcSurfaceMath::Clamp01(RainIntensity) : 0.0f);
	Inst->SetScalarParameterValue(TEXT("SnowfallRate"), AcSurfaceMath::Clamp01(SnowfallRate));
	Inst->SetScalarParameterValue(TEXT("SnowCover"),
		AcSurfaceMath::Clamp01(SnowCoverDepth / 0.22f));
	Inst->SetScalarParameterValue(TEXT("SurfaceDebugMode"), static_cast<float>(
		FMath::Clamp(CVarSurfaceDebugResponse.GetValueOnGameThread(), 0, 8)));
	// Day value is the authored sheen; the night anchor (sentinel -1 = follow day) blends in by
	// the shared night blend so only night surfaces calm the local-light wet streak.
	const float WetPresentationDay =
		FMath::Clamp(CVarWetPresentationScale.GetValueOnGameThread(), 0.0f, 3.0f);
	const float WetPresentationNight = CVarWetPresentationScaleNight.GetValueOnGameThread();
	const float WetPresentationScale = (WetPresentationNight < 0.0f)
		? WetPresentationDay
		: FMath::Lerp(WetPresentationDay,
			FMath::Clamp(WetPresentationNight, 0.0f, 3.0f),
			UAcLightingController::GetNightBlend());
	Inst->SetScalarParameterValue(TEXT("WetPresentationScale"), WetPresentationScale);
	Inst->SetScalarParameterValue(TEXT("SnowDisplacement"), bSnowUltra
		? FMath::Clamp(CVarSnowDisplacementScale.GetValueOnGameThread(), 0.0f, 10.0f) : 0.0f);
	Inst->SetVectorParameterValue(TEXT("Wind"),
		FLinearColor(static_cast<float>(Wind.X), static_cast<float>(Wind.Y), 0.0f, 0.0f));
	Inst->SetVectorParameterValue(TEXT("PlayerSnowFootL"), PlayerSnowFootL);
	Inst->SetVectorParameterValue(TEXT("PlayerSnowFootR"), PlayerSnowFootR);
	Inst->SetVectorParameterValue(TEXT("PlayerSnowKneeL"), PlayerSnowKneeL);
	Inst->SetVectorParameterValue(TEXT("PlayerSnowKneeR"), PlayerSnowKneeR);
	Inst->SetVectorParameterValue(TEXT("PlayerSnowTrailStartL"), PlayerSnowTrailStartL);
	Inst->SetVectorParameterValue(TEXT("PlayerSnowTrailEndL"), PlayerSnowTrailEndL);
	Inst->SetVectorParameterValue(TEXT("PlayerSnowTrailStartR"), PlayerSnowTrailStartR);
	Inst->SetVectorParameterValue(TEXT("PlayerSnowTrailEndR"), PlayerSnowTrailEndR);
	const double Now = Weather ? static_cast<double>(Weather->GetWeatherClockSeconds()) : 0.0;
	const FAcRainImpactFrame* ImpactFrame = bRainImpactsEnabled && Weather
		? &Weather->GetRainImpactFrame() : nullptr;
	int32 EventIndex = ImpactFrame ? ImpactFrame->Events.Num() - 1 : INDEX_NONE;
	for (int32 Index = 0; Index < 24; ++Index)
	{
		FLinearColor Value = FLinearColor::Transparent;
		while (ImpactFrame && ImpactFrame->Events.IsValidIndex(EventIndex))
		{
			const FAcRainImpactEventV1& Impact = ImpactFrame->Events[EventIndex--];
			if (Impact.bValid && Now >= Impact.LandingWeatherSeconds &&
				Now < Impact.ExpireWeatherSeconds)
			{
				if (WaterRainMasks)
				{
					FAcWaterDigest RegionId;
					if (WaterRainMasks->ResolveOwnershipRegion(
						Impact.AbsolutePositionCm, RegionId))
					{
						const FWaterRainRouteHandleV1* Handle =
							ClassicWaterRainRouteHandles.Find(RegionId);
						if (Handle != nullptr &&
							Handle->Renderer == EAcWaterRainRouteV1::DedicatedWater)
						{
							// ADR 0031: the dedicated Water renderer drains and renders this
							// region's rings. Do not consume (Water ticks after us) or render
							// it on the terrain water path. (On the single promotion frame the
							// route is still TerrainClassic here, so terrain consumes+renders
							// that frame's ring as its rightful owner-at-consume-time; the
							// dedicated surface picks up subsequent rings. Accepted one-frame edge.)
							continue;
						}
						if (Handle == nullptr ||
							(!IsWaterRainImpactSubmitted(*Handle, Impact) &&
								!TryConsumeWaterRainImpact(*WaterRainMasks, *Handle, Impact)))
						{
							// A managed landing belongs only to its active route.
							continue;
						}
					}
				}
				Value = FLinearColor(static_cast<float>(Impact.AbsolutePositionCm.X),
					static_cast<float>(Impact.AbsolutePositionCm.Y),
					static_cast<float>(Now - Impact.LandingWeatherSeconds), 1.0f);
				break;
			}
		}
		Inst->SetVectorParameterValue(*FString::Printf(TEXT("RainImpact%d"), Index), Value);
	}
}

void UAcSurfaceResponseDomain::ClearDrivers()
{
	Wetness = 0.0f;
	PlayerSnowFootL = FLinearColor::Transparent;
	PlayerSnowFootR = FLinearColor::Transparent;
	PlayerSnowKneeL = FLinearColor::Transparent;
	PlayerSnowKneeR = FLinearColor::Transparent;
	PlayerSnowTrailStartL = FLinearColor::Transparent;
	PlayerSnowTrailEndL = FLinearColor::Transparent;
	PlayerSnowTrailStartR = FLinearColor::Transparent;
	PlayerSnowTrailEndR = FLinearColor::Transparent;
	ResetSnow();
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	WriteDrivers(World, 0.0f, 0.0f, FVector2D::ZeroVector, false);
}

void UAcSurfaceResponseDomain::ReleaseSurfaceResources()
{
	if (!SnowDepthA && !SnowDepthB && !SnowGate && !SnowHistorySeed && !SnowUpdateMID)
	{
		return;
	}
	ResetSnow();
	if (Streamer)
	{
		Streamer->SetSnowAccumulationBuffer(nullptr, FLinearColor::Black,
			FLinearColor::Black);
	}
	SnowDepthA = nullptr;
	SnowDepthB = nullptr;
	SnowGate = nullptr;
	SnowHistorySeed = nullptr;
	SnowUpdateMID = nullptr;
	SnowGateCpu.Reset();
	SnowSettlementGateCache.Reset();
	SnowTexelsPerBlock = 0;
	SnowBufferResolution = 0;
	bSnowUltra = false;
}

void UAcSurfaceResponseDomain::OnBridgeLost()
{
	if (Assets) { Assets->SetSurfaceShaderTier(0); }
	UpdateContactDemand(false);
	// Weather resets the impact epoch on bridge loss. Drop the bounded per-region ledger too;
	// the monotonic allocator prevents a surviving stale handle from matching a later route.
	WaterRainRouteCursors.Reset();
	ClassicWaterRainRouteHandles.Reset();
	// Bridge loss enters ADR 0010's no-render reap fence (WorldGone); Water quiesces and
	// unregisters, but clear the registry too so no stale surface handle survives the epoch.
	WaterSurfaceRegistrations.Reset();
	++WaterRainCursorWindowRevision;
	NextWaterSurfaceRegistrationSerial = 1;
	bWaterRainRoutesNeedRegistration = WaterRainMasks.IsValid();
	LastWaterRainRouteWeatherSeconds = 0.0;
	// Dynamic object ids may be reused by the next bridge process. Terrain, statics, and trails
	// remain session-scoped, but dynamic identity is epoch-scoped and must not cross this boundary.
	DynamicSnowHistory.Reset();
	ActiveDynamicSnowKeys.Reset();
	DynamicInactiveQueue.Reset();
	DynamicInactiveHead = 0;
	DynamicBridgeEpoch = 0;
	DynamicUpdateRemainder = 0.0f;
	bDynamicHistoryIndoors = false;
	if (CharacterPresentation)
	{
		CharacterPresentation->ClearDynamicSurfaceSnowHistory();
		CharacterPresentation->SetDynamicSurfaceWeatherEnabled(bSurfaceDetailEnabled);
	}
	ClearDrivers();
	ReleaseSurfaceResources();
	EnvironmentStatePublisher.Invalidate();
	bLastPublishedFrameInWorld = false;
	EnvironmentSpatialService.BeginFrame(
		EnvironmentStatePublisher.GetState().EnvironmentStateGeneration, 0, false);
	StaticSpatialRegistrationHandles.Reset();
	ActiveStaticSpatialGroupKeys.Reset();
	StaticSpatialServiceGeneration = EnvironmentSpatialService.GetStatus().ServiceGeneration;
	StaticSpatialReconciledBindingsRevision = 0;
	bStaticSpatialReconcilePending = true;
}
