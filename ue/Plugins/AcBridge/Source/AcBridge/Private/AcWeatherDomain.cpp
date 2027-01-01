#include "AcWeatherDomain.h"
#include "AcAdminFog.h"
#include "AcSnowWeather.ush"
#include "Util/AcPrecipitationCycle.h"
#include "Util/AcClimateWeather.h"
#include "Util/AcSkyCharacter.h"

#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcFrameContext.h"
#include "AcHorizonFill.h"
#include "AcRainCurtains.h"
#include "AcRainbow.h"
#include "AcGroundWindWisps.h"
#include "AcLightingController.h"
#include "AcBridgeLog.h"
#include "AcDomainProfile.h"
#include "AcScreenshot.h"
#include "AcTeleportGate.h"
#include "AcWeatherUserSettings.h"
#include "MattekarSettingsSubsystem.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "Util/AcWeatherMath.h"
#include "Util/AcSurfaceMath.h"
#include "Util/AcWeatherVolumeMath.h"
#include "ac_bridge_protocol.h"
#include "AcWeatherDomainInternal.h"

#include "Components/AudioComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundWaveProcedural.h"

/** How hard it snows behind character select where the place has snow: a few flakes. */
static constexpr float CharacterSceneSnowfall = 0.35f;

namespace
{
	DECLARE_STATS_GROUP(TEXT("AcWeather"), STATGROUP_AcWeather, STATCAT_Advanced);
	DECLARE_CYCLE_STAT(TEXT("Weather Tick"), STAT_AcWeatherTick, STATGROUP_AcWeather);
	TAutoConsoleVariable<int32> CVarClouds(TEXT("ac.Clouds"), 1,
		TEXT("Enable client-authored volumetric clouds (0 = hide cloud rig)."));
	// Sky character (AcSkyCharacter.h): the client's day groups carry only four cloud
	// coverages and drive nothing else about the clouds, so every clear sky was the same cloud
	// field slid by the wind. Two slow game-clock signals add variance on non-precipitating
	// days: a coverage drift around the authored value, and a cloud TYPE that moves the field
	// between low broken cumulus and a high thin sheet (density, erosion, layer altitude and
	// thickness). Both are deterministic from the client's GameTime, like the precipitation
	// cycle, so the same in-game moment shows the same sky everywhere.
	// 0.5: the clouding side adds up to this to the authored coverage (Cloudy 0.7 tops out at
	// 0.9, the rain look with no rain); the clearing side lerps every non-raining group toward
	// AcSkyCharacter::ClearCoverage (-0.2 authored, -0.5 after the -0.3 bias, where the stock
	// material empties out), so a Sunny, Clear, Cloudy or dry Rainy day all reach an empty sky
	// at full negative drift, and the saturated drift holds them there for real spells.
	TAutoConsoleVariable<float> CVarSkyDriftAmplitude(TEXT("ac.weather.SkyDriftAmplitude"), 0.5f,
		TEXT("Cloud coverage drift on non-precipitating day groups, from the game clock: adds up\n")
		TEXT("to this on the clouding side; the clearing side reaches an empty sky at 0.5 and\n")
		TEXT("scales down below it. 0 = authored coverage only (the pre-drift sky)."));
	TAutoConsoleVariable<float> CVarSkyTypeAmount(TEXT("ac.weather.SkyTypeAmount"), 1.0f,
		TEXT("0..1: how far the cloud type (density, erosion, layer altitude/thickness) departs\n")
		TEXT("from the stock look on the game-clock character; faded out by rain. 0 = stock."));
	// Test-only: pin the two clock signals so a calibration pass can see both ends of the
	// range without waiting hours of game time.
	TAutoConsoleVariable<float> CVarForceSkyCharacter(TEXT("ac.weather.ForceSkyCharacter"), -1.0f,
		TEXT("Test only: -1 = game clock, else 0..1 cloud type (0 low broken cumulus, 1 high thin sheet)."));
	TAutoConsoleVariable<float> CVarForceSkyDrift(TEXT("ac.weather.ForceSkyDrift"), -2.0f,
		TEXT("Test only: -2 = game clock, else -1..1 coverage drift (scaled by ac.weather.SkyDriftAmplitude)."));
	TAutoConsoleVariable<int32> CVarVolcanicAtmosphere(TEXT("ac.weather.VolcanicAtmosphere"), 1,
		TEXT("Enable the bounded Remastered caldera haze in the volcanic beautiful-corner study."));
	TAutoConsoleVariable<int32> CVarWeatherQuality(TEXT("ac.weather.Quality"), -1,
		TEXT("Weather quality override (-1 = player setting, 0 = off, 1 = low, 2 = high, 3 = ultra)."));
	TAutoConsoleVariable<int32> CVarReducedFlashes(TEXT("ac.weather.ReduceFlashes"), -1,
		TEXT("Lightning accessibility override (-1 = player setting, 0 = full, 1 = reduced)."));
	TAutoConsoleVariable<int32> CVarAudio(TEXT("ac.weather.Audio"), 1,
		TEXT("Enable rain and thunder audio."));
	TAutoConsoleVariable<int32> CVarCaptureMotionFrames(TEXT("ac.weather.CaptureMotionFrames"), 0,
		TEXT("Capture 16 in-process weather verification frames at 4 Hz (0 = off, 1 = armed)."));

	struct FWeatherCVarSetting
	{
		const TCHAR* Name;
		const TCHAR* Value;
	};

	// Keep this exhaustive across the AcBridge plugin: every ac.weather.*, ac.Clouds and
	// ac.CloudCoverage cvar. ac.weather.ResetOverrides clears the console's value on exactly these,
	// so a cvar missing here silently survives a reset. Nothing checks it automatically.
	const TCHAR* const GWeatherOverridableCVars[] = {
		TEXT("ac.weather.Enabled"),
		TEXT("ac.Clouds"),
		TEXT("ac.CloudCoverage"),
		TEXT("ac.weather.TransitionSeconds"),
		TEXT("ac.weather.SkyDriftAmplitude"),
		TEXT("ac.weather.SkyTypeAmount"),
		TEXT("ac.weather.ForceSkyCharacter"),
		TEXT("ac.weather.ForceSkyDrift"), TEXT("ac.weather.CalmCloudSpeed"),
		TEXT("ac.weather.CloudPerSampleTransmittance"), TEXT("ac.weather.CloudFastPath"),
		TEXT("ac.weather.FogDensityScale"),
		TEXT("ac.weather.NightFogDensity"),
		TEXT("ac.weather.NightFogStartM"),
		TEXT("ac.weather.DayFogDensity"),
		TEXT("ac.weather.DayFogStartM"),
		TEXT("ac.weather.DayFogBrightness"),
		TEXT("ac.weather.NightMistBrightness"),
		TEXT("ac.weather.NightMistTintR"),
		TEXT("ac.weather.NightMistTintG"),
		TEXT("ac.weather.NightMistTintB"),
		TEXT("ac.weather.RainFogDensity"),
		TEXT("ac.weather.OvercastFogDensity"),
		TEXT("ac.weather.WeatherFogBrightness"),
		TEXT("ac.weather.FogHeightFalloff"),
		TEXT("ac.weather.HazeHeightFalloff"),
		TEXT("ac.weather.FogFollowPlayer"),
		TEXT("ac.weather.FogHeightOffsetM"),
		TEXT("ac.weather.VolcanicAtmosphere"),
		TEXT("ac.weather.Quality"),
		TEXT("ac.weather.ReduceFlashes"),
		TEXT("ac.weather.Precipitation"),
		TEXT("ac.weather.Lightning"),
		TEXT("ac.weather.Audio"),
		TEXT("ac.weather.ForcePrecipitation"),
		TEXT("ac.weather.ForceIntensity"),
		TEXT("ac.weather.ForceLightning"),
		TEXT("ac.weather.ForceLightningType"),
		TEXT("ac.weather.LightningBoltBrightness"),
		TEXT("ac.weather.LightningCloudGlow"),
		TEXT("ac.weather.LightningSceneIntensity"),
		TEXT("ac.weather.RainCurtains"),
		TEXT("ac.weather.RainCurtainOpacity"),
		TEXT("ac.weather.Rainbow"),
		TEXT("ac.weather.ForceRainbow"),
		TEXT("ac.weather.RainbowOpacity"),
		TEXT("ac.weather.ThunderVolume"),
		TEXT("ac.weather.WindVolume"),
		TEXT("ac.weather.WindGround"),
		TEXT("ac.weather.WindGroundOpacity"),
		TEXT("ac.weather.DebugThunder"),
		TEXT("ac.weather.PrecipNightEmissive"),
		TEXT("ac.weather.ForceState"),
		TEXT("ac.weather.ForceWindHeading"),
		TEXT("ac.weather.ForceWindStrength"),
		TEXT("ac.weather.DungeonWindStrength"),
		TEXT("ac.weather.DebugWind"),
		TEXT("ac.weather.DebugShelter"),
		TEXT("ac.weather.CaptureNextLightning"),
		TEXT("ac.weather.CaptureMotionFrames"),
		TEXT("ac.weather.surface.Enabled"),
		TEXT("ac.weather.surface.ForceWetness"),
		TEXT("ac.weather.surface.ForceSnow"),
		TEXT("ac.weather.surface.ForceSnowClimate"),
		TEXT("ac.weather.surface.ResetSnowHistory"),
		TEXT("ac.weather.surface.DebugResponse"),
		TEXT("ac.weather.surface.DebugOpenObjects"),
		TEXT("ac.weather.surface.WetPresentationScale"),
		TEXT("ac.weather.surface.WetPresentationScaleNight"),
		TEXT("ac.weather.surface.SnowDisplacementScale"),
		TEXT("ac.weather.surface.DebugFootContacts"),
		// P6C reference profiling keeps the persistent buffer at its deterministic 10 Hz fixed step.
		// Per-frame submission remains an opt-in diagnostic because it exceeds the 0.25 ms GT budget.
		TEXT("ac.weather.surface.UltraSnowEveryFrame"),
	};

	const FWeatherCVarSetting GWeatherRainPreset[] = {
		{ TEXT("ac.weather.TransitionSeconds"), TEXT("0.1") },
		{ TEXT("ac.weather.Quality"), TEXT("3") },
		{ TEXT("ac.weather.ForcePrecipitation"), TEXT("1") },
		{ TEXT("ac.weather.ForceIntensity"), TEXT("1") },
		{ TEXT("ac.weather.ForceState"), TEXT("2") },
		{ TEXT("ac.weather.surface.ForceWetness"), TEXT("1") },
		{ TEXT("ac.weather.surface.ForceSnow"), TEXT("0") },
		{ TEXT("ac.weather.surface.ForceSnowClimate"), TEXT("0") },
		{ TEXT("ac.weather.surface.ResetSnowHistory"), TEXT("1") },
	};

	const FWeatherCVarSetting GWeatherSnowPreset[] = {
		{ TEXT("ac.weather.TransitionSeconds"), TEXT("0.1") },
		{ TEXT("ac.weather.Quality"), TEXT("3") },
		{ TEXT("ac.weather.ForcePrecipitation"), TEXT("2") },
		{ TEXT("ac.weather.ForceIntensity"), TEXT("1") },
		{ TEXT("ac.weather.ForceState"), TEXT("3") },
		{ TEXT("ac.weather.surface.ForceWetness"), TEXT("0") },
		{ TEXT("ac.weather.surface.ForceSnow"), TEXT("1") },
		{ TEXT("ac.weather.surface.ForceSnowClimate"), TEXT("1") },
		{ TEXT("ac.weather.surface.ResetSnowHistory"), TEXT("1") },
	};

	template <SIZE_T Count>
	void ApplyWeatherCVarSettings(const FWeatherCVarSetting (&Settings)[Count])
	{
		for (const FWeatherCVarSetting& Setting : Settings)
		{
			IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Setting.Name);
			if (!Variable)
			{
				UE_LOG(LogAcWeather, Warning, TEXT("AC weather preset: missing CVar %s"), Setting.Name);
				continue;
			}
			Variable->Set(Setting.Value, ECVF_SetByConsole);
		}
	}

	void ClearWeatherConsoleValues()
	{
		// Hand each cvar back to what set it before the console -- its declared default, a project
		// setting, or the player's night mode (AcNightMode) -- rather than writing the declared
		// default at console priority, which would outrank those until the editor restarts.
		for (const TCHAR* Name : GWeatherOverridableCVars)
		{
			if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
			{
				Variable->Unset(ECVF_SetByConsole);
			}
			else
			{
				UE_LOG(LogAcWeather, Warning, TEXT("AC weather preset: missing CVar %s"), Name);
			}
		}
	}

	void ResetWeatherOverrides()
	{
		ClearWeatherConsoleValues();
		UE_LOG(LogAcWeather, Display,
			TEXT("AC weather preset: console overrides cleared (snow history preserved)"));
	}

	void ApplyRainTestPreset()
	{
		ClearWeatherConsoleValues();
		ApplyWeatherCVarSettings(GWeatherRainPreset);
		UE_LOG(LogAcWeather, Display,
			TEXT("AC weather preset: forced rain (snow history cleared)"));
	}

	void ApplySnowTestPreset()
	{
		ClearWeatherConsoleValues();
		ApplyWeatherCVarSettings(GWeatherSnowPreset);
		UE_LOG(LogAcWeather, Display,
			TEXT("AC weather preset: forced snow (world climate opened; road and shelter gates retained)"));
	}

	FAutoConsoleCommand GAcWeatherResetOverridesCmd(
		TEXT("ac.weather.ResetOverrides"),
		TEXT("Clear the console's value on every Mattekar weather/surface CVar, handing each back to its authored\n")
		TEXT("default, a project setting or the player's night mode; preserve snow history."),
		FConsoleCommandDelegate::CreateStatic(&ResetWeatherOverrides));
	FAutoConsoleCommand GAcWeatherTestRainCmd(
		TEXT("ac.weather.TestRain"),
		TEXT("Apply the complete high-contrast rain verification preset and clear snow history."),
		FConsoleCommandDelegate::CreateStatic(&ApplyRainTestPreset));
	FAutoConsoleCommand GAcWeatherTestSnowCmd(
		TEXT("ac.weather.TestSnow"),
		TEXT("Apply the complete snow verification preset; world climate opens while road/shelter gates remain."),
		FConsoleCommandDelegate::CreateStatic(&ApplySnowTestPreset));

	FLinearColor ArgbToLinear(uint32 Color)
	{
		return FLinearColor(
			static_cast<float>((Color >> 16) & 0xff) / 255.0f,
			static_cast<float>((Color >> 8) & 0xff) / 255.0f,
			static_cast<float>(Color & 0xff) / 255.0f, 1.0f);
	}

	FLinearColor ToLinearRgb(const AcSkyCharacter::FCloudRgb& C)
	{
		return FLinearColor(C.R, C.G, C.B, 1.0f);
	}

	void InterpCloudState(FAcCloudFieldState& State, const AcSkyCharacter::FCloudVisualProfile& Target,
		float Dt, float Speed, bool bSnap)
	{
		if (bSnap)
		{
			State.Coverage = Target.Coverage;
			State.CloudType = Target.CloudType;
			State.Density = Target.Density;
			State.Erosion = Target.Erosion;
			State.LowerTopFrac = Target.LowerTopFrac;
			State.AnvilStrength = Target.AnvilStrength;
			State.CirrusAmount = Target.CirrusAmount;
			State.LayerBottomKm = Target.LayerBottomKm;
			State.LayerHeightKm = Target.LayerHeightKm;
			State.BaseAlbedo = ToLinearRgb(Target.BaseAlbedo);
			State.TopAlbedo = ToLinearRgb(Target.TopAlbedo);
			State.UndersideAO = Target.UndersideAO;
			State.PhaseG = Target.PhaseG;
			State.PhaseG2 = Target.PhaseG2;
			State.PhaseBlend = Target.PhaseBlend;
			State.MultiScatterContribution = Target.MultiScatterContribution;
			State.MultiScatterOcclusion = Target.MultiScatterOcclusion;
			State.MultiScatterEccentricity = Target.MultiScatterEccentricity;
			State.GroundAlbedo = ToLinearRgb(Target.GroundAlbedo);
			return;
		}
		State.Coverage = FMath::FInterpTo(State.Coverage, Target.Coverage, Dt, Speed);
		State.CloudType = FMath::FInterpTo(State.CloudType, Target.CloudType, Dt, Speed);
		State.Density = FMath::FInterpTo(State.Density, Target.Density, Dt, Speed);
		State.Erosion = FMath::FInterpTo(State.Erosion, Target.Erosion, Dt, Speed);
		State.LowerTopFrac = FMath::FInterpTo(State.LowerTopFrac, Target.LowerTopFrac, Dt, Speed);
		State.AnvilStrength = FMath::FInterpTo(State.AnvilStrength, Target.AnvilStrength, Dt, Speed);
		State.CirrusAmount = FMath::FInterpTo(State.CirrusAmount, Target.CirrusAmount, Dt, Speed);
		State.LayerBottomKm = FMath::FInterpTo(State.LayerBottomKm, Target.LayerBottomKm, Dt, Speed);
		State.LayerHeightKm = FMath::FInterpTo(State.LayerHeightKm, Target.LayerHeightKm, Dt, Speed);
		State.BaseAlbedo = FMath::CInterpTo(State.BaseAlbedo, ToLinearRgb(Target.BaseAlbedo), Dt, Speed);
		State.TopAlbedo = FMath::CInterpTo(State.TopAlbedo, ToLinearRgb(Target.TopAlbedo), Dt, Speed);
		State.UndersideAO = FMath::FInterpTo(State.UndersideAO, Target.UndersideAO, Dt, Speed);
		State.PhaseG = FMath::FInterpTo(State.PhaseG, Target.PhaseG, Dt, Speed);
		State.PhaseG2 = FMath::FInterpTo(State.PhaseG2, Target.PhaseG2, Dt, Speed);
		State.PhaseBlend = FMath::FInterpTo(State.PhaseBlend, Target.PhaseBlend, Dt, Speed);
		State.MultiScatterContribution = FMath::FInterpTo(
			State.MultiScatterContribution, Target.MultiScatterContribution, Dt, Speed);
		State.MultiScatterOcclusion = FMath::FInterpTo(
			State.MultiScatterOcclusion, Target.MultiScatterOcclusion, Dt, Speed);
		State.MultiScatterEccentricity = FMath::FInterpTo(
			State.MultiScatterEccentricity, Target.MultiScatterEccentricity, Dt, Speed);
		State.GroundAlbedo = FMath::CInterpTo(State.GroundAlbedo, ToLinearRgb(Target.GroundAlbedo), Dt, Speed);
	}

}

namespace AcWeatherDomainInternal
{
	TAutoConsoleVariable<int32> CVarWeatherEnabled(TEXT("ac.weather.Enabled"), 1,
		TEXT("Master modern weather presentation gate (0 = ordinary clear atmosphere only)."));
	TAutoConsoleVariable<int32> CVarPrecipitation(TEXT("ac.weather.Precipitation"), 1,
		TEXT("Enable player-relative Niagara precipitation."));
	TAutoConsoleVariable<int32> CVarForceState(TEXT("ac.weather.ForceState"), -1,
		TEXT("Force complete rendered weather (-1 = authored, 0 = clear, 1 = cloudy, 2 = rain, 3 = storm)."));
	TAutoConsoleVariable<float> CVarTransitionSeconds(TEXT("ac.weather.TransitionSeconds"), 8.0f,
		TEXT("Seconds used to smooth client weather profile transitions."));
}

void UAcWeatherDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Assets = Owner.GetDomain<UAcAssetLibrary>();
}

void UAcWeatherDomain::Deinitialize()
{
	ClearFireflies();
	MeadowActivity = 0.0f;
	FireflySystem = nullptr;
	FireflyPulseSystem = nullptr;
	ResetDesertHeat();
	ResetVolcanicSteam();
	bWeatherFrameValid = false;
	Subsystem = nullptr;
	Assets = nullptr;
	VolumetricCloud = nullptr;
	CloudMID = nullptr;
	bUsingCustomCloudMaterial = false;
	bCloudFieldInitialized = false;
	CloudDetailPhase = 0.0f;
	CloudFieldState.WindVelocityCmPerSec = FVector2D::ZeroVector;
	ApplyCloudWindVelocity(FVector2D::ZeroVector);
	HeightFog = nullptr;
	if (EffectsActor) { EffectsActor->Destroy(); }
	WeatherMeshMaterials.Reset();
	EffectsActor = nullptr;
	PrecipitationComponents.Reset();
	PrecipitationComponentsB.Reset();
	PrecipitationSystems.Reset();
	RainImpactSystem = nullptr;
	RainDropComponents.Reset();
	RainImpactFrame = {};
	RainDropLandings.Reset();
	RainDropLandingTimes.Reset();
	RainDropActive.Reset();
	PrecipitationMIDs.Reset();
	PrecipitationMIDsB.Reset();
	PrecipitationAnchors.Reset();
	PrecipitationAnchorValid.Reset();
	PrecipitationLiveSlot.Reset();
	PrecipitationOpacity.Reset();
	PrecipitationOpacityB.Reset();
	RoofDepthTarget = nullptr;
	RoofDepthCapture = nullptr;
	RainDepthTarget = nullptr;
	RainDepthCapture = nullptr;
	bRainDepthValid = false;
	PrecipitationMaterial = nullptr;
	RoofCaptureLandblock = 0;
	bRoofCaptureAwaitingRealization = false;
	bRoofMaskValid = false;
	LightningLight = nullptr;
	LightningBoltMesh = nullptr;
	LightningBoltMID = nullptr;
	bLightningBoltVisible = false;
	bManualLightningRequested = false;
	bLightningCapturePending = false;
	LightningCloudCoreIntensity = 0.0f;
	LightningCloudWideIntensity = 0.0f;
	ThunderTriggers.Reset();
	ThunderTriggerSeq = 0;
	bLightningActive = false;
	LastForcedLightningSeconds = -1000.0f;
	if (Rainbow)
	{
		Rainbow->Reset();
		Rainbow = nullptr;
	}
	if (GroundWindWisps)
	{
		GroundWindWisps->Reset();
		GroundWindWisps = nullptr;
	}
	RecentRainTail = 0.0f;
}

void UAcWeatherDomain::SetHiddenFromDepthCaptures(AActor& Actor, bool bHidden)
{
	for (USceneCaptureComponent2D* Capture : {RoofDepthCapture.Get(), RainDepthCapture.Get()})
	{
		if (!Capture)
		{
			continue;
		}
		if (bHidden)
		{
			Capture->HiddenActors.AddUnique(&Actor);
		}
		else
		{
			Capture->HiddenActors.Remove(&Actor);
		}
	}
}

void UAcWeatherDomain::OnBridgeLost()
{
	ClearFireflies();
	MeadowActivity = 0.0f;
	ResetDesertHeat();
	ResetVolcanicSteam();
	bWeatherFrameValid = false;
	ApplyClouds(0.0f, false);
	bRoofMaskValid = false;
	bRoofCaptureAwaitingRealization = false;
	RoofCaptureLandblock = 0;
	if (HeightFog)
	{
		if (UExponentialHeightFogComponent* Fog = HeightFog->GetComponent())
		{
			Fog->SetFogDensity(0.0f);
			Fog->SetSecondFogDensity(0.0f);
		}
	}
	MistSource.Reset();
	NextMistSearch = 0.0f;
	CurrentFogFloor = 0.0f; // ApplyFog does not run out of world; a stale floor would cut the sky
	if (HorizonFill)
	{
		HorizonFill->Hide();
	}
	if (RainCurtains)
	{
		RainCurtains->Hide();
	}
	if (Rainbow)
	{
		Rainbow->Hide();
	}
	if (GroundWindWisps)
	{
		GroundWindWisps->Hide();
	}
	LastWeatherEpoch = 0;
	CurrentPrecipitation = EAcEnvironmentPrecipitationFamilyV1::None;
	CurrentPrecipitationIntensity = 0.0f;
	SurfaceRainIntensity = 0.0f;
	RecentRainTail = 0.0f;
	SurfaceSnowIntensity = 0.0f;
	CurrentSnowStormAtmosphere = 0.0f;
	CurrentDustHaze = 0.0f;
	CurrentAshHaze = 0.0f;
	SnowfallRate = 0.0f;
	bPlayerRegionSnowClimate = false;
	SettledTerrainClimate = EAcTerrainClimate::None;
	SurfaceWind = FVector2D::ZeroVector;
	WeatherWind = FVector2D::ZeroVector;
	CloudWind = FVector2D::ZeroVector;
	EasedLightingOverlay = FAcWeatherLightingOverlay();
	LightingOverlay = FAcWeatherLightingOverlay();
	AdminFog.Reset();
	LightningEnvelope = 0.0f;
	CurrentWeatherExposureOffset = 0.0f;
	ResetPrecipitationField(0.0f);
	ResetRainImpacts();
	bHavePrecipitationAnchor = false;
	if (LightningLight) { LightningLight->SetIntensity(0.0f); }
	ClearLightningBolt();
	LightningRemaining = 0.0f;
	LightningDuration = 0.0f;
	bManualLightningRequested = false;
	bLightningCapturePending = false;
	bLightningActive = false; // PR-F
	LastForcedLightningSeconds = -1000.0f;
	ThunderTriggers.Reset(); // PR-F: drop pending thunder on teardown (Audio stops its rig separately)
	ThunderTriggerSeq = 0;
	LightningDistanceMeters = 0.0f;
	LightningEventIndex = 0;
	LightningScheduleIndex = 0;
	NextLightningSeconds = 0.0f;
	bStormActiveLastFrame = false;
	bProfileStormCapable = false;
	WeatherClock = 0.0f;
	bForceLightningConsumed = false;
	CaptureMotionFrameIndex = 0;
	CaptureMotionCountdown = 0.0f;
	bHaveEasedValues = false;
	bCloudFieldInitialized = false;
	CloudDetailPhase = 0.0f;
	CloudFieldState.WindVelocityCmPerSec = FVector2D::ZeroVector;
	ApplyCloudWindVelocity(FVector2D::ZeroVector);
	TransitionResidual = 1.0f;
}

void UAcWeatherDomain::OnWorldPresentationHibernated()
{
	OnBridgeLost();
	if (EffectsActor)
	{
		EffectsActor->Destroy();
	}
	EffectsActor = nullptr;
	PrecipitationComponents.Reset();
	PrecipitationComponentsB.Reset();
	PrecipitationSystems.Reset();
	RainImpactSystem = nullptr;
	RainDropComponents.Reset();
	RainImpactFrame = {};
	RainDropLandings.Reset();
	RainDropLandingTimes.Reset();
	RainDropActive.Reset();
	PrecipitationMIDs.Reset();
	PrecipitationMIDsB.Reset();
	PrecipitationAnchors.Reset();
	PrecipitationAnchorValid.Reset();
	PrecipitationLiveSlot.Reset();
	PrecipitationOpacity.Reset();
	PrecipitationOpacityB.Reset();
	RoofDepthTarget = nullptr;
	RoofDepthCapture = nullptr;
	RainDepthTarget = nullptr;
	RainDepthCapture = nullptr;
	bRainDepthValid = false;
	PrecipitationMaterial = nullptr;
	LightningLight = nullptr;
	LightningBoltMesh = nullptr;
	LightningBoltMID = nullptr;
	bLightningBoltVisible = false;
	CloudMID = nullptr;
	if (RainCurtains)
	{
		RainCurtains->Reset();
	}
	if (Rainbow)
	{
		Rainbow->Reset();
	}
	if (GroundWindWisps)
	{
		GroundWindWisps->Reset();
	}
	RecentRainTail = 0.0f;
	bConfigured = false;
}

void UAcWeatherDomain::UpdateTransitionSeconds(bool bCharacterScene)
{
	// A character scene cuts from town to town: each has the whole of its sky at once. So does the place
	// a portal opens onto, which would otherwise go on changing from the last one's weather in view (#9791).
	const UAcTeleportGate* Gate = Subsystem ? Subsystem->GetTeleportGate() : nullptr;
	TransitionSeconds = bCharacterScene || (Gate && Gate->HidesArrival()) ? 0.001f
		: FMath::Max(0.01f, AcWeatherDomainInternal::CVarTransitionSeconds.GetValueOnGameThread());
}

void UAcWeatherDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	SCOPE_CYCLE_COUNTER(STAT_AcWeatherTick);
	if (!Ctx.bInWorld || Ctx.Frame == nullptr)
	{
		OnBridgeLost();
		return;
	}
	if (!bConfigured)
	{
		SetupAtmosphere();
		SetupEffects();
		bConfigured = true;
	}
	UpdateTransitionSeconds(Ctx.bCharacterScene);

	AdvanceAdminFog(Dt);
	const AcWeather& Weather = Ctx.Frame->weather;
	const bool bValid = (Weather.flags & AC_WEATHER_VALID) != 0;
	bWeatherFrameValid = bValid;
	const bool bMaster = AcWeatherDomainInternal::CVarWeatherEnabled.GetValueOnGameThread() != 0;
	// The gap past the streamed ground is there in any weather, so the fill follows only the
	// overworld, not the weather frame or master switch.
	if (UWorld* World = HorizonFill ? Subsystem->GetWorld() : nullptr)
	{
		HorizonFill->Update(*World, !Ctx.WorldPresentation().bSuppressOverworld &&
			Ctx.PresentationFrame().bHavePlayerPose, Ctx.PresentationFrame().PlayerUeLocation);
	}
	if (!bValid)
	{
		ClearFireflies();
		MeadowActivity = 0.0f;
		ResetDesertHeat();
		ResetVolcanicSteam();
		ApplyClouds(0.0f, false);
		if (RainCurtains)
		{
			RainCurtains->Hide();
		}
		if (Rainbow)
		{
			Rainbow->Hide();
		}
		if (GroundWindWisps)
		{
			GroundWindWisps->Hide();
		}
		FAcWeatherProfile Clear;
		UpdateWind(Ctx, Clear, false, false, false, Dt);
		ApplyFog(Ctx, Clear, false, Dt);
		ResetPrecipitationField(0.0f);
		ResetRainImpacts();
		CurrentPrecipitation = EAcEnvironmentPrecipitationFamilyV1::None;
		CurrentPrecipitationIntensity = 0.0f;
		SurfaceRainIntensity = 0.0f; // rain audio (Audio domain) follows this seam to silence
		RecentRainTail = 0.0f;
		SurfaceSnowIntensity = 0.0f;
		CurrentSnowStormAtmosphere = 0.0f;
		CurrentDustHaze = 0.0f;
		CurrentAshHaze = 0.0f;
		SnowfallRate = 0.0f;
		SurfaceWind = FVector2D::ZeroVector;
		WeatherWind = FVector2D::ZeroVector;
		CloudWind = FVector2D::ZeroVector;
		bPlayerRegionSnowClimate = false;
		SettledTerrainClimate = EAcTerrainClimate::None;
		if (LightningLight) { LightningLight->SetIntensity(0.0f); }
		ClearLightningBolt();
		LightningRemaining = 0.0f;
		LightningDuration = 0.0f;
		bManualLightningRequested = false;
		bLightningCapturePending = false;
		bLightningActive = false; // PR-F: audio owner cancels in-flight thunder while weather is invalid
		bProfileStormCapable = false;
		ThunderTriggers.Reset(); // PR-F: no thunder while weather data is invalid
		EasedLightingOverlay = FAcWeatherLightingOverlay();
		LightingOverlay = FAcWeatherLightingOverlay();
		LightningEnvelope = 0.0f;
		CurrentWeatherExposureOffset = 0.0f;
		// The eased values were just reset, so the next valid frame seeds a new baseline.
		bHaveEasedValues = false;
		bCloudFieldInitialized = false;
		CloudDetailPhase = 0.0f;
		TransitionResidual = 1.0f;
		return;
	}

	const bool bProfile = AcDomainProfile::IsEnabled();
	double MsClimate = 0.0, MsResolve = 0.0, MsSteam = 0.0, MsWind = 0.0, MsClouds = 0.0,
		MsShelter = 0.0, MsPrecip = 0.0, MsFog = 0.0, MsLightning = 0.0, MsOverlay = 0.0;
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsClimate);
		UpdateTerrainClimate(Ctx);
	}
	const AcLighting& Lighting = Ctx.Frame->header.lighting;
	const double ResolveStart = bProfile ? FPlatformTime::Seconds() : 0.0;
	const FAcWeatherProfile Profile = ResolveRenderedProfile(Weather,
		(Lighting.flags & AC_LIGHTING_STATE_VALID) != 0 ? Lighting.game_time : -1.0);
	if (Ctx.bCharacterScene && bPlayerRegionSnowClimate)
	{
		// A few flakes under the evening sky the scene holds, whatever the hour's own snowfall is (#9476).
		SnowCycleIntensity = CharacterSceneSnowfall;
	}
	bProfileStormCapable = Profile.bStormCapable;
	if (bProfile) { MsResolve = (FPlatformTime::Seconds() - ResolveStart) * 1000.0; }
	const float Speed = 1.0f / TransitionSeconds;
	const bool bLightingValid = (Lighting.flags & AC_LIGHTING_STATE_VALID) != 0;
	const double SkySeconds = bLightingValid ? Lighting.game_time : -1.0;
	const float ForcedCharacter = CVarForceSkyCharacter.GetValueOnGameThread();
	const float ForcedDrift = CVarForceSkyDrift.GetValueOnGameThread();
	if (!bUsingCustomCloudMaterial)
	{
		const bool bDriftAllowed = bMaster && AcSkyCharacter::IsDriftAllowed(
			Profile.Kind != EAcWeatherKind::Rain && Profile.RainIntensity <= 0.0f,
			CurrentPrecipitation, CurrentPrecipitationIntensity);
		const AcSkyCharacter::FSkyLook SkyLook = AcSkyCharacter::Resolve(SkySeconds,
			Profile.CloudCoverage,
			bDriftAllowed ? CVarSkyDriftAmplitude.GetValueOnGameThread() : 0.0f,
			bMaster ? FMath::Clamp(CVarSkyTypeAmount.GetValueOnGameThread(), 0.0f, 1.0f) *
				(1.0f - FMath::Clamp(Profile.RainIntensity, 0.0f, 1.0f)) : 0.0f,
			ForcedCharacter >= 0.0f ? &ForcedCharacter : nullptr,
			ForcedDrift >= -1.0f ? &ForcedDrift : nullptr);
		CurrentCloudCoverage = FMath::FInterpTo(CurrentCloudCoverage, SkyLook.Coverage, Dt, Speed);
		CurrentSkyDensity = FMath::FInterpTo(CurrentSkyDensity, SkyLook.Density, Dt, Speed);
		CurrentSkyErosion = FMath::FInterpTo(CurrentSkyErosion, SkyLook.Erosion, Dt, Speed);
		CurrentSkyLayerBottomKm = FMath::FInterpTo(CurrentSkyLayerBottomKm, SkyLook.LayerBottomKm, Dt, Speed);
		CurrentSkyLayerHeightKm = FMath::FInterpTo(CurrentSkyLayerHeightKm, SkyLook.LayerHeightKm, Dt, Speed);
		CurrentCloudStormBreakup = FMath::FInterpTo(CurrentCloudStormBreakup,
			AcWeatherMath::CloudStormBreakup(Profile.RainIntensity, Profile.bStormCapable), Dt, Speed);
	}
	// Keep clouds and lightning alive for views through EnvCell openings, but do not inject
	// exterior height fog into a fully enclosed dungeon interior. The selected caldera gets a
	// restrained clear-weather ash haze in Remastered World Art. It uses the Weather-owned fog
	// rig, blends through the ordinary weather transition, and never leaks past the island study.
	FAcWeatherProfile AtmosphereProfile = Profile;
	const bool bVolcanicAtmosphere = bMaster &&
		CVarVolcanicAtmosphere.GetValueOnGameThread() != 0 && Assets &&
		Assets->GetRequestedWorldArtTerrainRendition() == 2 &&
		Ctx.PresentationFrame().bHavePlayerLandblock &&
		AcWorldStreamerPrivate::IsVolcanicStudyLandblock(
			Ctx.PresentationFrame().PlayerLandblock) &&
		!Ctx.WorldPresentation().bSuppressOverworld;
	if (bVolcanicAtmosphere)
	{
		constexpr float CalderaFogNearM = 60.0f;
		constexpr float CalderaFogFarM = 3000.0f;
		const FLinearColor CalderaFogColor(0.24f, 0.34f, 0.50f, 1.0f);
		if (AtmosphereProfile.FogFarM <= 0.0f || AtmosphereProfile.FogFarM > CalderaFogFarM)
		{
			AtmosphereProfile.FogNearM = CalderaFogNearM;
			AtmosphereProfile.FogFarM = CalderaFogFarM;
		}
		AtmosphereProfile.FogColor = AtmosphereProfile.FogColor.A > 0.0f
			? AtmosphereProfile.FogColor * 0.20f + CalderaFogColor * 0.80f
			: CalderaFogColor;
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsSteam);
		UpdateVolcanicSteam(Ctx, bVolcanicAtmosphere && EffectiveQuality() >= 2, Dt);
	}
	WeatherClock += Dt;
	const bool bCloudsVisible = bMaster && CVarClouds.GetValueOnGameThread() != 0;
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsWind);
		// Dungeon breeze and visible clouds ignore the EnableWeather gate (#10621).
		const bool bWindAllowed = bMaster && EffectiveQuality() > 0;
		const bool bWeatherWind = bWindAllowed && ((Weather.flags & AC_WEATHER_ENABLED) != 0 ||
			AcWeatherDomainInternal::CVarForceState.GetValueOnGameThread() >= 0);
		UpdateWind(Ctx, Profile, bWeatherWind, bWindAllowed, bCloudsVisible, Dt);
	}
	if (CloudMID && Subsystem && Subsystem->GetWorld())
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsClouds);
		// Integrating displacement avoids the time * current-velocity jump during heading changes.
		const float WindStrength = CloudWind.Size();
		const float TravelScale = AcWeatherMath::CloudTravelScale(WindStrength,
			AcWeatherDomainInternal::CVarCalmCloudSpeed.GetValueOnGameThread());
		const FVector2D CloudWindVelCmPerSec = CloudWind * TravelScale;
		CloudTravelCm += FVector(CloudWindVelCmPerSec.X, CloudWindVelCmPerSec.Y, 0.0) * FMath::Max(Dt, 0.0f);
		// Subtle wind-scaled boiling/shear phase; pauses when ForceWindStrength=0 for static captures.
		CloudDetailPhase += AcWeatherMath::CloudDetailRate(WindStrength) * FMath::Max(Dt, 0.0f);
		const FVector OriginDelta = FVector(Subsystem->GetWorld()->OriginLocation) - FVector(CloudInitialWorldOrigin);
		const FVector Placement = (CloudTravelCm - OriginDelta) / CloudLayoutScaleCm;
		CloudFieldState.MacroTravelUV = FVector2D(Placement.X, Placement.Y);
		CloudFieldState.MacroScaleCm = CloudLayoutScaleCm;
		CloudFieldState.WindVelocityCmPerSec = CloudWindVelCmPerSec;
		CloudFieldState.DetailPhase = CloudDetailPhase;
		if (WindStrength > 0.001f)
		{
			CloudFieldState.WindDir = CloudWind / WindStrength;
		}
		if (!bUsingCustomCloudMaterial)
		{
			// The stock material samples WorldPosition / scale - placement, including
			// all three noise layers. Compensate rebasing without moving the cloud bank.
			CloudMID->SetVectorParameterValue(TEXT("Layout_GlobalTexturePlacement"),
				FLinearColor(Placement.X, Placement.Y, Placement.Z, 0.0f));
		}
	}
	{ AcDomainProfile::FScopedMs Scope(bProfile, MsShelter); UpdateShelter(Ctx, Dt); }
	{ AcDomainProfile::FScopedMs Scope(bProfile, MsPrecip); UpdatePrecipitation(Ctx, Profile, Dt); }
	// Snow's resolved family/intensity supplies its own blizzard look. Warm-region
	// rain, dust and ash resolve zero snow intensity and retain their existing sky.
	CurrentSnowStormAtmosphere = FMath::FInterpTo(CurrentSnowStormAtmosphere,
		AcWeatherMath::SnowStormAtmosphere(SurfaceSnowIntensity), Dt, Speed);
	CurrentDustHaze = FMath::FInterpTo(CurrentDustHaze, CurrentPrecipitation == EPrecipitation::Dust
		? AcClimateWeather::DustStorm(WeatherWind.Size()) : 0.0f, Dt, Speed);
	CurrentAshHaze = FMath::FInterpTo(CurrentAshHaze, CurrentPrecipitation == EPrecipitation::Ash
		? FMath::Clamp((CurrentPrecipitationIntensity - 0.4f) / 0.6f, 0.0f, 1.0f) : 0.0f, Dt, Speed);
	if (bUsingCustomCloudMaterial)
	{
		// Resolve per-phase cloud visual profile after UpdatePrecipitation so snow, rain, storm,
		// dust and volcanic ash all reflect this frame's exact precipitation family with zero lag.
		const bool bProfileDry = Profile.Kind != EAcWeatherKind::Rain && Profile.RainIntensity <= 0.0f;
		const bool bDriftAllowed = bMaster && AcSkyCharacter::IsDriftAllowed(
			bProfileDry, CurrentPrecipitation, CurrentPrecipitationIntensity);
		AcSkyCharacter::FCloudPhaseInput PhaseInput;
		PhaseInput.GameSeconds = SkySeconds;
		PhaseInput.AuthoredCoverage = Profile.CloudCoverage;
		PhaseInput.DriftAmplitude = CVarSkyDriftAmplitude.GetValueOnGameThread();
		PhaseInput.TypeAmount = bMaster ? FMath::Clamp(CVarSkyTypeAmount.GetValueOnGameThread(), 0.0f, 1.0f) : 0.0f;
		PhaseInput.bDriftAllowed = bDriftAllowed;
		PhaseInput.bCloudyKind = Profile.Kind == EAcWeatherKind::Cloudy;
		PhaseInput.bStormCapable = Profile.bStormCapable;
		PhaseInput.RainIntensity = CurrentPrecipitation == EPrecipitation::Snow ? 0.0f : Profile.RainIntensity;
		PhaseInput.SnowIntensity = CurrentPrecipitation == EPrecipitation::Snow
			? FMath::Max(SurfaceSnowIntensity, CurrentPrecipitationIntensity) : SurfaceSnowIntensity;
		PhaseInput.BlizzardBlend = FMath::Max(CurrentSnowStormAtmosphere,
			AcWeatherMath::SnowStormAtmosphere(PhaseInput.SnowIntensity));
		PhaseInput.DustActivity = CurrentPrecipitation == EPrecipitation::Dust
			? FMath::Max(CurrentDustHaze, 0.35f) : 0.0f;
		PhaseInput.AshActivity = CurrentPrecipitation == EPrecipitation::Ash
			? FMath::Max(AshActivity, 0.45f) : (bVolcanicAtmosphere ? 0.35f : 0.0f);
		if (Ctx.bCharacterScene)
		{
			PhaseInput = AcSkyCharacter::MakeSceneSky(PhaseInput);
		}
		PhaseInput.ForceCharacter = ForcedCharacter >= 0.0f ? &ForcedCharacter : nullptr;
		PhaseInput.ForceDrift = ForcedDrift >= -1.0f ? &ForcedDrift : nullptr;

		const AcSkyCharacter::FCloudVisualProfile TargetCloud = AcSkyCharacter::ResolveCloudProfile(PhaseInput);
		InterpCloudState(CloudFieldState, TargetCloud, Dt, Speed, !bCloudFieldInitialized);
		bCloudFieldInitialized = true;
		CurrentCloudCoverage = CloudFieldState.Coverage;
		CurrentSkyDensity = CloudFieldState.Density;
		CurrentSkyErosion = CloudFieldState.Erosion;
		CurrentSkyLayerBottomKm = CloudFieldState.LayerBottomKm;
		CurrentSkyLayerHeightKm = CloudFieldState.LayerHeightKm;
		CurrentCloudStormBreakup = 0.0f;
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsFog);
		UpdateFogAnchor(Ctx.PresentationFrame().bHavePlayerPose, Ctx.PresentationFrame().PlayerUeLocation.Z);
		ApplyFog(Ctx, AtmosphereProfile, bMaster && !Ctx.WorldPresentation().bSuppressOverworld, Dt, bVolcanicAtmosphere);
	}
	// Light snowfall leaves more open sky; the blizzard still closes all gaps.
	const float SnowCloudOpening = 0.65f * FMath::Clamp(SurfaceSnowIntensity * 5.0f, 0.0f, 1.0f);
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsClouds);
		const float EffectiveCloudCoverage = bUsingCustomCloudMaterial
			? CloudFieldState.Coverage
			: FMath::Lerp(CurrentCloudCoverage - CurrentCloudStormBreakup - SnowCloudOpening,
				1.1f, CurrentSnowStormAtmosphere);
		ApplyClouds(EffectiveCloudCoverage, bCloudsVisible, Ctx.WorldPresentation().bCoherent && Ctx.WorldPresentation().bSkyOutOfSight);
		ApplySkyLook();
	}
	// UpdatePrecipitation has just resolved this frame's exterior snow-climate at the player's
	// landblock (bPlayerRegionSnowClimate), independent of EnvCell enclosure. The global snowfall
	// driver only spins up in a snow climate: rain (or dust/ash) in any warm region leaves it at 0,
	// so a long warm-region rainstorm can never integrate depth on a leaky gate-boundary texel
	// (#1074), while a player who steps into a snow-region building does not zero the driver and
	// melt the exterior snow. Cloud/storm state still only SHAPES an active snowfall, and WHERE it
	// settles remains the per-texel gate; ForceSnow still overrides the rate downstream in the
	// surface domain. A future "winter mode" reclassifies a temperate region's climate, so it
	// flows through this same gate as snow rather than arriving as rain.
	const bool bSnowDriverEnabled = bMaster && EffectiveQuality() > 0 &&
		AcWeatherDomainInternal::CVarPrecipitation.GetValueOnGameThread() != 0 &&
		(((Weather.flags & AC_WEATHER_ENABLED) != 0) || AcWeatherDomainInternal::CVarForceState.GetValueOnGameThread() >= 0);
	SnowfallRate = bSnowDriverEnabled
		? AcSurfaceMath::SnowfallRate(Profile.RainIntensity, CurrentCloudCoverage, Profile.bStormCapable,
			bPlayerRegionSnowClimate)
		: 0.0f;
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsLightning);
		UpdateLightning(Ctx, Profile, Dt);
		ApplyCloudLightning(Ctx);
		UpdateRainCurtains(Ctx, Profile, bMaster && !Ctx.WorldPresentation().bSuppressOverworld && bUsingCustomCloudMaterial);
		UpdateRainbow(Ctx, Profile, bMaster && !Ctx.WorldPresentation().bSuppressOverworld && bUsingCustomCloudMaterial, Dt);
		UpdateGroundWindWisps(Ctx, bMaster && EffectiveQuality() > 0 && !Ctx.WorldPresentation().bSuppressOverworld &&
			!Ctx.WorldPresentation().bInEnvCell, Dt);
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsOverlay);
		UpdateLightingOverlay(Profile, bMaster, bVolcanicAtmosphere, Dt);
	}
	UpdateTransitionResidual(Dt, Speed);
	const bool bClearWeather = bMaster && EffectiveQuality() > 0 &&
		Profile.Kind == EAcWeatherKind::Clear && Profile.RainIntensity <= 0.0f;
	UpdateMeadow(Ctx, bClearWeather, Dt);
	UpdateDesertHeat(Ctx, bClearWeather, Dt);
	UpdateCaptureMotionFrames(Dt);
	if (bProfile)
	{
		UE_LOG(LogAcWeather, Log,
			TEXT("[weather-prof] climate %.3f | resolve %.3f | steam %.3f | wind %.3f | clouds %.3f | shelter %.3f | precip %.3f | fog %.3f | lightning %.3f | overlay %.3f"),
			MsClimate, MsResolve, MsSteam, MsWind, MsClouds, MsShelter, MsPrecip, MsFog,
			MsLightning, MsOverlay);
	}

	if (Weather.weather_epoch != LastWeatherEpoch)
	{
		LastWeatherEpoch = Weather.weather_epoch;
		UE_LOG(LogAcWeather, Log,
			TEXT("AC weather: epoch %u profile %u '%s' kind %d rain %.2f clouds %.2f fog %.0fm"),
			Weather.weather_epoch, Weather.day_group_index, *Profile.Name,
			static_cast<int32>(Profile.Kind), Profile.RainIntensity,
			Profile.CloudCoverage, Profile.FogFarM);
	}
}

void UAcWeatherDomain::UpdateCaptureMotionFrames(float Dt)
{
	if (CVarCaptureMotionFrames.GetValueOnGameThread() == 0)
	{
		CaptureMotionFrameIndex = 0;
		CaptureMotionCountdown = 0.0f;
		return;
	}
	// A command-line arm is evaluated before the streamed mirror is complete. Match
	// the lightning diagnostic's realization guard so verification never records the
	// transient empty world.
	if (WeatherClock < 8.0f) { return; }
	CaptureMotionCountdown -= Dt;
	if (CaptureMotionCountdown > 0.0f) { return; }
	CaptureMotionCountdown = 0.25f;
	if (const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(TEXT("ui")))
	{
		const FString Stem = FString::Printf(TEXT("adr0015_p7_motion_%02d"), CaptureMotionFrameIndex);
		AcScreenshot::Request(*Mode, Stem);
	}
	if (++CaptureMotionFrameIndex >= 16)
	{
		CVarCaptureMotionFrames.AsVariable()->Set(0, ECVF_SetByConsole);
		UE_LOG(LogAcWeather, Display, TEXT("AC weather: motion verification sequence complete (16 frames)"));
	}
}

// Within this share of every eased value's range, the sky reads as the held weather. The sky
// character's game-clock drift keeps coverage up to ~0.02 behind its moving target at the default
// 8 s transition (AcSkyCharacter.h: at most ~0.0023/s x 8 s), so the threshold sits above that.
static TAutoConsoleVariable<float> CVarSettledResidual(TEXT("ac.weather.SettledResidual"), 0.05f,
	TEXT("ac.weather.Status reports settled once every eased sky, fog and lighting value is within this\n")
	TEXT("share of its range of the current weather (#7339)."));

void UAcWeatherDomain::UpdateTransitionResidual(float Dt, float Speed)
{
	// Each value over the span it moves across, so one threshold suits them all (AcSkyCharacter.h
	// for the cloud type; the rest are shares, multipliers or EV).
	const float Values[TransitionValueCount] = {
		CurrentCloudCoverage,
		CurrentSkyDensity / (bUsingCustomCloudMaterial ? 0.04f : 0.008f),
		CurrentSkyErosion,
		CurrentSkyLayerBottomKm / 4.0f,
		CurrentSkyLayerHeightKm / 6.0f,
		CloudFieldState.CloudType,
		CloudFieldState.CirrusAmount,
		CloudFieldState.BaseAlbedo.R,
		CurrentCloudStormBreakup,
		CurrentSnowStormAtmosphere,
		CurrentDustHaze,
		CurrentAshHaze,
		EasedLightingOverlay.CloudShadow,
		EasedLightingOverlay.SkylightMultiplier,
		EasedLightingOverlay.SunIntensityMultiplier,
		EasedLightingOverlay.SunDesaturation,
		EasedLightingOverlay.FogContribution,
		EasedLightingOverlay.ColorGradeWeight,
		CurrentWeatherExposureOffset,
	};
	const float Alpha = FMath::Clamp(Dt * Speed, 0.0f, 1.0f);
	if (bHaveEasedValues && Alpha > 0.0f)
	{
		float Residual = 0.0f;
		for (int32 Index = 0; Index < TransitionValueCount; ++Index)
		{
			Residual = FMath::Max(Residual, FMath::Abs(Values[Index] - LastEasedValues[Index]) / Alpha);
		}
		TransitionResidual = Residual;
		// Only a frame that measured the residual is a sample (a zero-time frame left it as it was).
		++TransitionSamples;
	}
	else if (!bHaveEasedValues)
	{
		TransitionResidual = 1.0f;
	}
	FMemory::Memcpy(LastEasedValues, Values, sizeof(Values));
	bHaveEasedValues = true;
}

bool UAcWeatherDomain::IsTransitionSettled() const
{
	return bHaveEasedValues && TransitionResidual <= CVarSettledResidual.GetValueOnGameThread();
}

void UAcWeatherDomain::SetupEffects()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World) { return; }
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	EffectsActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!EffectsActor) { return; }
	EffectsActor->Tags.Add(FName(TEXT("AcWeatherEffects")));
	USceneComponent* Root = NewObject<USceneComponent>(EffectsActor, TEXT("AcWeatherRoot"));
	Root->SetMobility(EComponentMobility::Movable);
	Root->RegisterComponent();
	EffectsActor->SetRootComponent(Root);

	RoofDepthTarget = NewObject<UTextureRenderTarget2D>(this, TEXT("AcWeatherRoofDepth"));
	if (RoofDepthTarget)
	{
		RoofDepthTarget->ClearColor = FLinearColor(AcWeatherDomainInternal::RoofCaptureHeight * 2.0f, 0.0f, 0.0f, 0.0f);
		RoofDepthTarget->Filter = TF_Bilinear;
		RoofDepthTarget->AddressX = TA_Clamp;
		RoofDepthTarget->AddressY = TA_Clamp;
		RoofDepthTarget->InitCustomFormat(
			AcWeatherDomainInternal::RoofMaskResolution, AcWeatherDomainInternal::RoofMaskResolution, PF_R32_FLOAT, false);
		RoofDepthTarget->UpdateResourceImmediate(true);

		RoofDepthCapture = NewObject<USceneCaptureComponent2D>(EffectsActor, TEXT("AcWeatherRoofDepthCapture"));
		RoofDepthCapture->SetupAttachment(EffectsActor->GetRootComponent());
		RoofDepthCapture->SetMobility(EComponentMobility::Movable);
		RoofDepthCapture->SetAbsolute(true, true, true);
		RoofDepthCapture->ProjectionType = ECameraProjectionMode::Orthographic;
		RoofDepthCapture->OrthoWidth = AcWeatherDomainInternal::RoofMaskExtent;
		RoofDepthCapture->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
		RoofDepthCapture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;
		// Only depth is read, and a capture draws these with pipelines nothing prepares (#10109).
		RoofDepthCapture->SetShowFlagSettings({FEngineShowFlagsSetting{TEXT("Translucency"), false}});
		RoofDepthCapture->bCaptureEveryFrame = false;
		RoofDepthCapture->bCaptureOnMovement = false;
		RoofDepthCapture->TextureTarget = RoofDepthTarget;
		RoofDepthCapture->RegisterComponent();
	}
	// Rain has its own directional depth view; other precipitation retains overhead coverage.
	RainDepthTarget = NewObject<UTextureRenderTarget2D>(this, TEXT("AcWeatherRainDepth"));
	RainDepthTarget->ClearColor = FLinearColor(AcWeatherDomainInternal::RoofCaptureHeight * 2.0f, 0, 0, 0);
	RainDepthTarget->Filter = TF_Bilinear;
	RainDepthTarget->AddressX = TA_Clamp;
	RainDepthTarget->AddressY = TA_Clamp;
	RainDepthTarget->InitCustomFormat(AcWeatherDomainInternal::RoofMaskResolution,
		AcWeatherDomainInternal::RoofMaskResolution, PF_R32_FLOAT, false);
	RainDepthTarget->UpdateResourceImmediate(true);
	RainDepthCapture = NewObject<USceneCaptureComponent2D>(EffectsActor, TEXT("AcWeatherRainDepthCapture"));
	RainDepthCapture->SetupAttachment(EffectsActor->GetRootComponent());
	RainDepthCapture->SetMobility(EComponentMobility::Movable);
	RainDepthCapture->SetAbsolute(true, true, true);
	RainDepthCapture->ProjectionType = ECameraProjectionMode::Orthographic;
	RainDepthCapture->OrthoWidth = AcWeatherDomainInternal::RoofMaskExtent;
	RainDepthCapture->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
	// Reuse the main renderer's depth-only custom pass instead of rendering a
	// separate scene with base pass, lighting and translucency for this mask.
	RainDepthCapture->bRenderInMainRenderer = true;
	RainDepthCapture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;
	RainDepthCapture->bCaptureEveryFrame = false;
	RainDepthCapture->bCaptureOnMovement = false;
	RainDepthCapture->TextureTarget = RainDepthTarget;
	RainDepthCapture->RegisterComponent();
	UMaterialInterface* WeatherMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Weather/M_AcWeatherOccludedSprite.M_AcWeatherOccludedSprite"));
	UMaterialInterface* RainWeatherMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Weather/M_AcWeatherRainSprite.M_AcWeatherRainSprite"));
	UMaterialInterface* RainOrSharedMaterial = RainWeatherMaterial ? RainWeatherMaterial : WeatherMaterial;
	UMaterialInterface* SnowWeatherMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Weather/M_AcWeatherSnowSprite.M_AcWeatherSnowSprite"));
	UMaterialInterface* SnowOrSharedMaterial = SnowWeatherMaterial ? SnowWeatherMaterial : WeatherMaterial;
	UMaterialInterface* DustWeatherMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Weather/M_AcWeatherDustSprite.M_AcWeatherDustSprite"));
	UMaterialInterface* DustOrSharedMaterial = DustWeatherMaterial ? DustWeatherMaterial : WeatherMaterial;
	if (!SnowWeatherMaterial && WeatherMaterial)
	{
		UE_LOG(LogAcWeather, Warning,
			TEXT("AC weather: snow material unavailable; using shared precipitation material"));
	}
	if (!DustWeatherMaterial && WeatherMaterial)
	{
		UE_LOG(LogAcWeather, Warning,
			TEXT("AC weather: dust material unavailable; using shared precipitation material"));
	}
	if (!RainWeatherMaterial && WeatherMaterial)
	{
		UE_LOG(LogAcWeather, Warning,
			TEXT("AC weather: rain material unavailable; using shared precipitation material"));
	}
	if (RainOrSharedMaterial && RoofDepthTarget && RoofDepthCapture)
	{
		PrecipitationMaterial = UMaterialInstanceDynamic::Create(RainOrSharedMaterial, EffectsActor);
		PrecipitationMaterial->SetTextureParameterValue(TEXT("RoofHeightMask"), RoofDepthTarget);
		PrecipitationMaterial->SetScalarParameterValue(TEXT("LayerOpacity"), 1.0f);
		// Keep the mask outside every world position until the first depth capture.
		PrecipitationMaterial->SetVectorParameterValue(TEXT("RoofMaskMinInvExtent"),
			FLinearColor(-1000000000.0f, -1000000000.0f, 1.0f, 1.0f));
	}
	else
	{
		UE_LOG(LogAcWeather, Warning,
			TEXT("AC weather: roof-occlusion material or depth capture unavailable"));
	}

	static const TCHAR* SystemPaths[] =
	{
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherRain.NS_AcWeatherRain"),
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherSnow.NS_AcWeatherSnow"),
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherDust.NS_AcWeatherDust"),
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherAsh.NS_AcWeatherAsh"),
	};
	// SystemPaths and the runtime weather-family enum both keep rain in slot zero.
	constexpr int32 RainFamilyIndex = 0;
	for (const TCHAR* Path : SystemPaths)
	{
		PrecipitationSystems.Add(LoadObject<UNiagaraSystem>(nullptr, Path));
	}
	RainImpactSystem = LoadObject<UNiagaraSystem>(nullptr,
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherRainCollision.NS_AcWeatherRainCollision"));
	FireflySystem = LoadObject<UNiagaraSystem>(nullptr,
		TEXT("/Game/Mattekar/Weather/NS_AcFireflies.NS_AcFireflies"));
	FireflyPulseSystem = LoadObject<UNiagaraSystem>(nullptr,
		TEXT("/Game/Mattekar/Weather/NS_AcFireflyPulse.NS_AcFireflyPulse"));
	auto MakeLayerComponent = [this, WeatherMaterial, RainOrSharedMaterial, SnowOrSharedMaterial, DustOrSharedMaterial](UNiagaraSystem* System, int32 FamilyIndex, int32 LayerIndex, int32 Slot)
	{
		UNiagaraComponent* Layer = NewObject<UNiagaraComponent>(EffectsActor,
			*FString::Printf(TEXT("AcWeatherPrecipitation%d_%d_%d"), FamilyIndex, LayerIndex, Slot));
		Layer->SetupAttachment(EffectsActor->GetRootComponent());
		Layer->SetAsset(System);
		// Each slot owns its own dynamic material so it can cross-fade independently through
		// LayerOpacity; the roof mask is shared but pushed onto every instance.
		UMaterialInterface* LayerMaterial = FamilyIndex == RainFamilyIndex
			? RainOrSharedMaterial
			: (FamilyIndex == 1 ? SnowOrSharedMaterial : (FamilyIndex == 2 ? DustOrSharedMaterial : WeatherMaterial));
		UMaterialInstanceDynamic* Mid = LayerMaterial
			? UMaterialInstanceDynamic::Create(LayerMaterial, EffectsActor) : nullptr;
		if (Mid)
		{
			if (RoofDepthTarget)
			{
				Mid->SetTextureParameterValue(TEXT("RoofHeightMask"), RoofDepthTarget);
			}
			Mid->SetVectorParameterValue(TEXT("RoofMaskMinInvExtent"),
				FLinearColor(-1000000000.0f, -1000000000.0f, 1.0f, 1.0f));
			Mid->SetScalarParameterValue(TEXT("LayerOpacity"), 0.0f);
			Mid->SetScalarParameterValue(TEXT("ClimateFamily"),
				FamilyIndex == 1 ? 3.0f : (FamilyIndex >= 2 ? static_cast<float>(FamilyIndex - 1) : 0.0f));
			Layer->SetVariableMaterial(TEXT("User.WeatherMaterial"), Mid);
		}
		Layer->SetAutoActivate(false);
		// Lightning moves the shared effects actor high above the camera. Keep the
		// bounded spawn field fully absolute so that move cannot drag live particles.
		Layer->SetAbsolute(true, true, true);
		Layer->RegisterComponent();
		if (Slot == 0)
		{
			PrecipitationComponents.Add(Layer);
			PrecipitationMIDs.Add(Mid);
			PrecipitationOpacity.Add(0.0f);
		}
		else
		{
			PrecipitationComponentsB.Add(Layer);
			PrecipitationMIDsB.Add(Mid);
			PrecipitationOpacityB.Add(0.0f);
		}
	};
	for (int32 FamilyIndex = 0; FamilyIndex < PrecipitationSystems.Num(); ++FamilyIndex)
	{
		UNiagaraSystem* System = PrecipitationSystems[FamilyIndex];
		if (!System)
		{
			UE_LOG(LogAcWeather, Warning, TEXT("AC weather: missing dedicated precipitation system %s"),
				SystemPaths[FamilyIndex]);
			for (int32 LayerIndex = 0; LayerIndex < 3; ++LayerIndex)
			{
				PrecipitationComponents.Add(nullptr);
				PrecipitationComponentsB.Add(nullptr);
				PrecipitationMIDs.Add(nullptr);
				PrecipitationMIDsB.Add(nullptr);
				PrecipitationOpacity.Add(0.0f);
				PrecipitationOpacityB.Add(0.0f);
			}
			continue;
		}
		for (int32 LayerIndex = 0; LayerIndex < 3; ++LayerIndex)
		{
			MakeLayerComponent(System, FamilyIndex, LayerIndex, 0);
			MakeLayerComponent(System, FamilyIndex, LayerIndex, 1);
		}
	}
	PrecipitationAnchors.Init(FVector::ZeroVector, PrecipitationComponents.Num());
	PrecipitationAnchorValid.Init(0, PrecipitationComponents.Num());
	PrecipitationLiveSlot.Init(0, PrecipitationComponents.Num());
	if (RainImpactSystem)
	{
		RainDropComponents.Reserve(AcWeatherDomainInternal::RainDropPoolSize);
		for (int32 Index = 0; Index < AcWeatherDomainInternal::RainDropPoolSize; ++Index)
		{
			UNiagaraComponent* Drop = NewObject<UNiagaraComponent>(EffectsActor,
				*FString::Printf(TEXT("AcRainDrop_%02d"), Index));
			Drop->SetupAttachment(EffectsActor->GetRootComponent());
			Drop->SetAsset(RainImpactSystem);
			Drop->SetAutoActivate(false);
			Drop->SetAbsolute(true, true, true);
			if (PrecipitationMaterial)
			{
				Drop->SetVariableMaterial(TEXT("User.WeatherMaterial"), PrecipitationMaterial);
			}
			Drop->RegisterComponent();
			RainDropComponents.Add(Drop);
		}
		RainDropLandings.SetNum(AcWeatherDomainInternal::RainDropPoolSize);
		RainDropLandingTimes.Init(0.0f, AcWeatherDomainInternal::RainDropPoolSize);
		RainDropActive.Init(0, AcWeatherDomainInternal::RainDropPoolSize);
	}
	else
	{
		UE_LOG(LogAcWeather, Warning, TEXT("AC weather: missing shared rain-impact Niagara system"));
	}
	// Transient directional scene flash aimed from each strike's azimuth/elevation (#8958):
	// lights terrain, water, trees, buildings, and distant ridges from the bolt's side with
	// physical lux, zero shadow-map cost, and no SkyAtmosphere/cloud interference.
	LightningLight = NewObject<UDirectionalLightComponent>(EffectsActor, TEXT("AcLightningFlash"));
	LightningLight->SetupAttachment(EffectsActor->GetRootComponent());
	LightningLight->SetMobility(EComponentMobility::Movable);
	LightningLight->SetAbsolute(true, true, true);
	LightningLight->SetCastShadows(false);
	LightningLight->SetAtmosphereSunLight(false);
	LightningLight->bEnableLightShaftOcclusion = false;
	LightningLight->bEnableLightShaftBloom = false;
	LightningLight->bCastVolumetricShadow = false;
	LightningLight->SetLightColor(FLinearColor(0.72f, 0.84f, 1.0f));
	LightningLight->SetIntensity(0.0f);
	LightningLight->RegisterComponent();

	// Procedural branching storm lightning bolt ribbon mesh (#8958).
	// Absolute world transform keeps the mesh stationary when EffectsActor moves for LightningLight.
	LightningBoltMesh = NewObject<UProceduralMeshComponent>(EffectsActor, TEXT("AcLightningBolt"));
	LightningBoltMesh->SetupAttachment(EffectsActor->GetRootComponent());
	LightningBoltMesh->SetMobility(EComponentMobility::Movable);
	LightningBoltMesh->SetAbsolute(true, true, true);
	LightningBoltMesh->SetCastShadow(false);
	LightningBoltMesh->SetCanEverAffectNavigation(false);
	LightningBoltMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	LightningBoltMesh->bReceivesDecals = false;
	LightningBoltMesh->bAffectDistanceFieldLighting = false;
	LightningBoltMesh->bAffectDynamicIndirectLighting = false;
	LightningBoltMesh->bVisibleInRayTracing = false;
	LightningBoltMesh->SetVisibility(false);
	if (UMaterialInterface* BoltMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcLightningBolt.M_AcLightningBolt")))
	{
		LightningBoltMID = UMaterialInstanceDynamic::Create(BoltMaterial, EffectsActor);
		LightningBoltMesh->SetMaterial(0, LightningBoltMID);
	}
	else
	{
		UE_LOG(LogAcWeather, Warning, TEXT("AC weather: missing M_AcLightningBolt material"));
	}
	LightningBoltMesh->RegisterComponent();
	if (RoofDepthCapture)
	{
		RoofDepthCapture->HiddenComponents.AddUnique(LightningBoltMesh);
	}
	if (RainDepthCapture)
	{
		RainDepthCapture->HiddenComponents.AddUnique(LightningBoltMesh);
	}

	// PR-F: the rain-audio rig (USoundWaveProcedural + UAudioComponent + shelter LPF) and thunder
	// rendering moved to UAcAudioDomain's Weather bus. Weather now only SCHEDULES thunder (the trigger
	// queue) and exposes the rain seam + shelter; the audio owner renders both.
	UE_LOG(LogAcWeather, Log,
		TEXT("AC weather: dedicated Niagara rain/snow/dust/ash, shelter, and lightning rig ready"));
}

int32 UAcWeatherDomain::EffectiveQuality() const
{
	const int32 Override = CVarWeatherQuality.GetValueOnGameThread();
	return Override >= 0 ? FMath::Clamp(Override, 0, 3)
		: static_cast<int32>(UAcWeatherUserSettings::Get()->GetQuality());
}

bool UAcWeatherDomain::EffectiveReducedFlashes() const
{
	const int32 Override = CVarReducedFlashes.GetValueOnGameThread();
	return Override >= 0 ? Override != 0 : UAcWeatherUserSettings::Get()->GetReduceLightningFlashes();
}

bool UAcWeatherDomain::IsWeatherAudioEnabled() const
{
	return CVarAudio.GetValueOnGameThread() != 0;
}

FAcWeatherProfile UAcWeatherDomain::ResolveProfile(const AcWeather& Weather) const
{
	if (Assets)
	{
		if (const FAcWeatherProfile* Profile = Assets->FindWeatherProfile(Weather.day_group_index))
		{
			FAcWeatherProfile Resolved = *Profile;
			// The DAT profile describes what this day group can do. The retail
			// GameSky seam describes what it is doing on this frame.
			if ((Weather.flags & AC_WEATHER_VALID) != 0)
			{
				if (Weather.kind == AC_WEATHER_KIND_RAIN)
				{
					Resolved.Kind = EAcWeatherKind::Rain;
					Resolved.RainIntensity = FMath::Clamp(Weather.rain_intensity, 0.0f, 1.0f);
				}
				else
				{
					if (Resolved.Kind == EAcWeatherKind::Rain)
					{
						Resolved.Kind = EAcWeatherKind::Cloudy;
					}
					Resolved.RainIntensity = 0.0f;
				}
			}
			return Resolved;
		}
	}

	FAcWeatherProfile Fallback;
	Fallback.DayGroupIndex = static_cast<int32>(Weather.day_group_index);
	Fallback.Name = FString::Printf(TEXT("Bridge profile %u"), Weather.day_group_index);
	Fallback.Kind = Weather.kind == AC_WEATHER_KIND_RAIN ? EAcWeatherKind::Rain
		: (Weather.kind == AC_WEATHER_KIND_CLOUDY ? EAcWeatherKind::Cloudy : EAcWeatherKind::Clear);
	Fallback.RainIntensity = Weather.rain_intensity;
	Fallback.CloudCoverage = Weather.cloud_coverage;
	Fallback.bStormCapable = (Weather.flags & AC_WEATHER_STORM_CAPABLE) != 0;
	Fallback.Wind = FVector2D(Weather.wind_x, Weather.wind_y);
	Fallback.FogNearM = Weather.fog_near;
	Fallback.FogFarM = Weather.fog_far;
	Fallback.FogColor = ArgbToLinear(Weather.fog_color);
	return Fallback;
}

FAcWeatherProfile UAcWeatherDomain::ResolveRenderedProfile(const AcWeather& Weather, double GameSeconds)
{
	FAcWeatherProfile Profile = ResolveProfile(Weather);
	SnowCycleIntensity = -1.0f;
	ClimateWindStrength = -1.0f;
	AshActivity = 0.0f;
	const int32 Forced = AcWeatherDomainInternal::CVarForceState.GetValueOnGameThread();
	const EAcTerrainClimate Climate = CurrentTerrainClimate;
	const bool bRetailRain = Weather.kind == AC_WEATHER_KIND_RAIN && Weather.rain_intensity > 0.01f;
	const float Activity = Forced >= 0 ? (Forced == 3 ? 1.0f : 0.0f)
		: AcPrecipitationCycle::Sample(GameSeconds + (Climate == EAcTerrainClimate::Ash ? 600.0 : 300.0), true).Heavy;
	if (Climate == EAcTerrainClimate::Ash)
	{
		AshActivity = Activity;
		ClimateWindStrength = 0.35f + 0.2f * Activity;
		if (Forced < 0)
		{
			Profile.RainIntensity = 0.0f;
			Profile.bStormCapable = false;
			Profile.CloudCoverage = FMath::Lerp(Profile.CloudCoverage, 0.8f, Activity);
		}
	}
	else if (Climate == EAcTerrainClimate::Dust && !(Forced >= 0 ? Forced >= 2 : bRetailRain))
	{
		ClimateWindStrength = 0.35f + 0.65f * Activity;
		Profile.CloudCoverage = FMath::Lerp(Profile.CloudCoverage, 0.6f, Activity);
	}
	const bool bRainOrSnow = Climate != EAcTerrainClimate::Ash;
	if (Forced < 0 && bRainOrSnow && (Weather.flags & AC_WEATHER_ENABLED) != 0 &&
		AcWeatherDomainInternal::CVarWeatherEnabled.GetValueOnGameThread() != 0 && EffectiveQuality() > 0)
	{
		const AcPrecipitationCycle::FWeights Cycle = AcPrecipitationCycle::Sample(GameSeconds,
			bRetailRain);
		constexpr float OrdinaryRainIntensity = 0.72f;
		if (bPlayerRegionSnowClimate)
		{
			SnowCycleIntensity = AcSnowIntensity(OrdinaryRainIntensity, false) * Cycle.Light +
				AcSnowIntensity(1.0f, true) * Cycle.Heavy;
		}
		if (Cycle.Light + Cycle.Heavy == 0.0f) { return Profile; }
		Profile.Name = bPlayerRegionSnowClimate ? TEXT("Mattekar snow weather") : TEXT("Mattekar rain weather");
		Profile.Kind = EAcWeatherKind::Rain;
		Profile.RainIntensity = OrdinaryRainIntensity * Cycle.Light + Cycle.Heavy;
		Profile.CloudCoverage = 0.82f * Cycle.Light + Cycle.Heavy;
		Profile.bStormCapable = Cycle.Heavy > 0.0f;
		Profile.FogNearM = 35.0f;
		// Blend extinction, not distance: zero-to-short fog distance would spike density.
		const float FogExtinction = Cycle.Light / 1100.0f + Cycle.Heavy / 650.0f;
		Profile.FogFarM = FogExtinction > 0.0f ? 1.0f / FogExtinction : 0.0f;
		Profile.FogColor = FLinearColor(0.48f, 0.52f, 0.58f, 1.0f);
		return Profile;
	}
	if (Forced < 0 || AcWeatherDomainInternal::CVarWeatherEnabled.GetValueOnGameThread() == 0 || EffectiveQuality() == 0)
	{
		return Profile;
	}

	const int32 State = FMath::Clamp(Forced, 0, 3);
	Profile.Name = FString::Printf(TEXT("Forced weather state %d"), State);
	Profile.Kind = State >= 2 ? EAcWeatherKind::Rain
		: (State == 1 ? EAcWeatherKind::Cloudy : EAcWeatherKind::Clear);
	Profile.CloudCoverage = State == 0 ? 0.05f : (State == 1 ? 0.58f : (State == 2 ? 0.82f : 1.0f));
	Profile.RainIntensity = State >= 2 ? (State == 2 ? 0.72f : 1.0f) : 0.0f;
	Profile.bStormCapable = State == 3;
	Profile.FogNearM = State == 0 ? 0.0f : (State == 1 ? 80.0f : 35.0f);
	Profile.FogFarM = State == 0 ? 0.0f : (State == 1 ? 2200.0f : (State == 2 ? 1100.0f : 650.0f));
	Profile.FogColor = State == 0 ? FLinearColor::Transparent
		: FLinearColor(0.48f, 0.52f, 0.58f, 1.0f);
	if (Profile.Wind.IsNearlyZero())
	{
		Profile.Wind = State >= 2 ? FVector2D(0.65f, 0.25f) : FVector2D(0.15f, 0.05f);
	}
	return Profile;
}

static TAutoConsoleVariable<float> CVarCloudShadowOnSun(TEXT("ac.weather.CloudShadowOnSun"), 1.0f,
	TEXT("Share of the weather's cloud shadow taken off the sun light by day (1 = all of it, 0 = none)."));
static TAutoConsoleVariable<float> CVarCloudShadowOnMoon(TEXT("ac.weather.CloudShadowOnMoon"), 1.0f,
	TEXT("Share of the weather's cloud shadow taken off the moonlight at night (1 = all of it, 0 = none)."));
static TAutoConsoleVariable<float> CVarWeatherExposureScale(TEXT("ac.weather.ExposureScale"), 1.0f,
	TEXT("Multiplier on the weather's exposure offset by day (0 = cloud and rain leave exposure alone)."));
static TAutoConsoleVariable<float> CVarWeatherExposureScaleNight(TEXT("ac.weather.ExposureScaleNight"), 1.0f,
	TEXT("Multiplier on the weather's exposure offset at night."));
static TAutoConsoleVariable<float> CVarWeatherGradeScale(TEXT("ac.weather.GradeScale"), 1.0f,
	TEXT("Multiplier on the weather's color grade weight by day (0 = no overcast grade)."));
static TAutoConsoleVariable<float> CVarWeatherGradeScaleNight(TEXT("ac.weather.GradeScaleNight"), 1.0f,
	TEXT("Multiplier on the weather's color grade weight at night."));

void UAcWeatherDomain::UpdateLightingOverlay(const FAcWeatherProfile& Profile, bool bVisible,
	bool bVolcanicAtmosphere, float Dt)
{
	FAcWeatherLightingOverlay Target;
	if (bVisible)
	{
		const float Coverage = FMath::Clamp(CurrentCloudCoverage, 0.0f, 1.0f);
		const float Rain = FMath::Clamp(Profile.RainIntensity, 0.0f, 1.0f);
		const float LocalExposure = 1.0f - ShelterAmount;
		Target.CloudShadow = AcWeatherMath::CloudShadow(Coverage, Rain, Profile.bStormCapable);
		Target.SkylightMultiplier = AcWeatherMath::SkylightMultiplier(Target.CloudShadow);
		Target.SunDesaturation = AcWeatherMath::SunDesaturation(Coverage, Rain);
		Target.FogContribution = FMath::Clamp(CurrentFogDensity / 0.05f, 0.0f, 1.0f);
		Target.ExposureOffset = AcWeatherMath::ExposureOffset(Coverage, Rain, Profile.bStormCapable) *
			LocalExposure;
		Target.ColorGradeWeight = AcWeatherMath::ColorGradeWeight(Coverage, Rain) * LocalExposure;
		Target.LightningEnvelope = LightningEnvelope * LocalExposure;
		// Heavy snowfall closes the cloud gaps and softens the sunny key, through
		// the existing overlay owner rather than changing shared lighting anchors.
		Target.CloudShadow = FMath::Lerp(Target.CloudShadow, 0.65f, CurrentSnowStormAtmosphere);
		Target.SunIntensityMultiplier *= FMath::Lerp(1.0f, 0.25f, CurrentSnowStormAtmosphere);
		Target.SkylightMultiplier *= FMath::Lerp(1.0f, 0.75f, CurrentSnowStormAtmosphere);
		Target.SunDesaturation = FMath::Lerp(Target.SunDesaturation, 0.65f, CurrentSnowStormAtmosphere);
		Target.ExposureOffset -= 0.45f * CurrentSnowStormAtmosphere * LocalExposure;
		if (bVolcanicAtmosphere)
		{
			// The caldera's broad world ambient was erasing both terrain relief and the
			// procedural magma-light shadows. Preserve overall readability with a harder,
			// colder directional key instead of changing the game-wide lighting anchors.
			Target.SkylightMultiplier *= 0.70f;
			Target.SunIntensityMultiplier = 1.6f;
		}
	}

	const float Speed = 1.0f / TransitionSeconds;
	FAcWeatherLightingOverlay& Eased = EasedLightingOverlay;
	Eased.CloudShadow = FMath::FInterpTo(Eased.CloudShadow, Target.CloudShadow, Dt, Speed);
	Eased.SkylightMultiplier = FMath::FInterpTo(Eased.SkylightMultiplier, Target.SkylightMultiplier, Dt, Speed);
	Eased.SunIntensityMultiplier = FMath::FInterpTo(
		Eased.SunIntensityMultiplier, Target.SunIntensityMultiplier, Dt, Speed);
	Eased.SunDesaturation = FMath::FInterpTo(Eased.SunDesaturation, Target.SunDesaturation, Dt, Speed);
	Eased.FogContribution = FMath::FInterpTo(Eased.FogContribution, Target.FogContribution, Dt, Speed);
	Eased.ColorGradeWeight = FMath::FInterpTo(Eased.ColorGradeWeight, Target.ColorGradeWeight, Dt, Speed);
	CurrentWeatherExposureOffset = FMath::FInterpTo(
		CurrentWeatherExposureOffset, Target.ExposureOffset, Dt, Speed);

	// How much of the weather's dimming each consumer takes, by day and at night (#5352). The cloud
	// shadow still drives the sky level and the sky light in full; these scale only its cut of the sun
	// or moon light, the exposure offset and the grade. They apply after the easing above, so a change
	// shows at once while the weather itself still eases between profiles.
	const float Night = FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f);
	const float LightShare = FMath::Clamp(FMath::Lerp(CVarCloudShadowOnSun.GetValueOnGameThread(),
		CVarCloudShadowOnMoon.GetValueOnGameThread(), Night), 0.0f, 1.5f);
	const float ExposureScale = FMath::Max(0.0f, FMath::Lerp(CVarWeatherExposureScale.GetValueOnGameThread(),
		CVarWeatherExposureScaleNight.GetValueOnGameThread(), Night));
	const float GradeScale = FMath::Clamp(FMath::Lerp(CVarWeatherGradeScale.GetValueOnGameThread(),
		CVarWeatherGradeScaleNight.GetValueOnGameThread(), Night), 0.0f, 2.0f);
	const float Shadow = FMath::Clamp(Eased.CloudShadow, 0.0f, 0.95f);

	// Lightning must remain a readable transient; do not smear it over the profile blend time.
	const float FlashExposure = AcWeatherMath::LightningExposure(Target.LightningEnvelope, EffectiveReducedFlashes());
	LightingOverlay = Eased;
	LightingOverlay.SunIntensityMultiplier *= FMath::Max(0.0f, 1.0f - Shadow * LightShare) / (1.0f - Shadow);
	// The grade volume has always followed the stronger of the weather's grade and its whole exposure
	// offset, the flash included (a storm's darkening outweighs its grade; a flash lifts it). Fold that
	// in here from the unscaled offset, so the default grade is unchanged and GradeScale governs it all.
	LightingOverlay.ColorGradeWeight =
		FMath::Max(Eased.ColorGradeWeight, FMath::Abs(CurrentWeatherExposureOffset + FlashExposure)) * GradeScale;
	LightingOverlay.LightningEnvelope = Target.LightningEnvelope;
	LightingOverlay.SkylightTint = FLinearColor::White;
	if (bVisible && AdminFog && AdminFog->GetStrength() > 0.0f)
	{
		LightingOverlay.SkylightTint = AdminFog->GetLightTint();
		LightingOverlay.SunIntensityMultiplier *= FMath::Lerp(1.0f, 0.5f, AdminFog->GetStrength());
	}
	LightingOverlay.ExposureOffset = CurrentWeatherExposureOffset * ExposureScale + FlashExposure;
}
