// The weather-owned atmosphere rig for UAcWeatherDomain: the volumetric cloud deck (coverage and
// the sky-character look), the exponential height fog (weather, time-of-day haze, and its
// player-relative anchor) and the horizon fill past the streamed ground. UAcWeatherDomain is declared once in the public header and implemented
// across several translation units (see AcWeatherDomainInternal.h). Pure code motion split out of
// AcWeatherDomain.cpp -- behavior is unchanged.

#include "AcWeatherDomain.h"
#include "AcWeatherDomainInternal.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcGroundWindow.h"
#include "AcHorizonFill.h"
#include "AcLightingController.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsDomain.h"
#include "Util/AcWeatherMath.h"

#include "Components/ExponentialHeightFogComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

// -0.3 (#1468 night pass): -0.2 still read overcast on authored-clear day groups; -0.3 lets a
// clear sky be clear while cloudy/rain groups (0.58+) stay clouded.
static TAutoConsoleVariable<float> CVarCloudCoverage(TEXT("ac.CloudCoverage"), -0.3f,
	TEXT("Developer bias added to client-authored cloud coverage."));
// The cloud pass's main view samples, as a multiple of the stock count. Effects Quality sets it;
// DefaultScalability.ini carries the per-tier values and their measured GPU cost (#4568).
static TAutoConsoleVariable<float> CVarCloudViewSampleScale(TEXT("ac.CloudViewSampleScale"), 0.5f,
	TEXT("Volumetric cloud view sample count scale (1 = the engine's stock count)."),
	ECVF_Scalability);
static TAutoConsoleVariable<float> CVarFogScale(TEXT("ac.weather.FogDensityScale"), 1.0f,
	TEXT("Developer multiplier for client-authored weather fog density."));
static TAutoConsoleVariable<float> CVarNightFogDensity(TEXT("ac.weather.NightFogDensity"), 0.1f,
	TEXT("Outdoor distance haze density at the night anchor (0..0.1, 0 disables). Fades out by day."));
static TAutoConsoleVariable<float> CVarNightFogStartM(TEXT("ac.weather.NightFogStartM"), 500.0f,
	TEXT("Clear-air distance in metres before night haze begins; closer weather fog keeps its own start."));
// Tunable fog layers (docs/weather.md "Fog"). The time-of-day haze blends a day and a night
// anchor by the lighting night blend; the weather layer floors the client-authored fog by
// rain and cloud cover. The haze and anchor defaults are the 2026-09 retune; the rain/overcast
// floors and the moonlit mist default off.
static TAutoConsoleVariable<float> CVarDayFogDensity(TEXT("ac.weather.DayFogDensity"), 0.015f,
	TEXT("Outdoor distance haze density at the day anchor (0..0.1, 0 disables). Fades out by night."));
static TAutoConsoleVariable<float> CVarDayFogStartM(TEXT("ac.weather.DayFogStartM"), 700.0f,
	TEXT("Clear-air distance in metres before day haze begins."));
static TAutoConsoleVariable<float> CVarDayFogBrightness(TEXT("ac.weather.DayFogBrightness"), 1.0f,
	TEXT("Day haze inscattering as a multiple of the weather fog color (0 = absorbing, 1 = authored)."));
static TAutoConsoleVariable<float> CVarNightMistBrightness(TEXT("ac.weather.NightMistBrightness"), 0.0f,
	TEXT("Night haze glow in the mist tint (0 = absorbs distant land to black, >0 = moonlit mist)."));
static TAutoConsoleVariable<float> CVarNightMistTintR(TEXT("ac.weather.NightMistTintR"), 0.55f,
	TEXT("Night mist tint, red (the moonlight tint by default)."));
static TAutoConsoleVariable<float> CVarNightMistTintG(TEXT("ac.weather.NightMistTintG"), 0.68f,
	TEXT("Night mist tint, green."));
static TAutoConsoleVariable<float> CVarNightMistTintB(TEXT("ac.weather.NightMistTintB"), 0.95f,
	TEXT("Night mist tint, blue."));
static TAutoConsoleVariable<float> CVarRainFogDensity(TEXT("ac.weather.RainFogDensity"), 0.0f,
	TEXT("Weather fog density floor at full rain intensity (0..0.1, scales with intensity; 0 disables)."));
static TAutoConsoleVariable<float> CVarOvercastFogDensity(TEXT("ac.weather.OvercastFogDensity"), 0.0f,
	TEXT("Weather fog density floor at full cloud cover (0..0.1, scales with coverage; 0 disables)."));
static TAutoConsoleVariable<float> CVarWeatherFogBrightness(TEXT("ac.weather.WeatherFogBrightness"), 1.0f,
	TEXT("Weather fog inscattering as a multiple of the client-authored fog color."));
static TAutoConsoleVariable<float> CVarFogHeightFalloff(TEXT("ac.weather.FogHeightFalloff"), 0.15f,
	TEXT("Weather fog height falloff (0.001..2; higher hugs the ground, lower fills the air)."));
static TAutoConsoleVariable<float> CVarHazeHeightFalloff(TEXT("ac.weather.HazeHeightFalloff"), 0.25f,
	TEXT("Day/night haze height falloff (0.001..2; 0.001 is uniform, higher settles into valleys)."));
static TAutoConsoleVariable<int32> CVarFogFollowPlayer(TEXT("ac.weather.FogFollowPlayer"), 1,
	TEXT("1 = anchor the fog's height to the player (plus ac.weather.FogHeightOffsetM); 0 = world zero,\n")
	TEXT("where the falloff thins the weather fog to almost nothing on high ground."));
static TAutoConsoleVariable<float> CVarFogHeightOffsetM(TEXT("ac.weather.FogHeightOffsetM"), 40.0f,
	TEXT("With ac.weather.FogFollowPlayer, the fog base height in metres relative to the player's feet."));
// Volumetric god rays (the lighting controller's UpdateLightShafts owns which suns light the
// fog). Real haze scatters mostly forward, so the light reads strongest looking toward the sun
// instead of as a uniform veil everywhere; 0.2 is the engine's near-isotropic default. 0.4 (live
// A/B at a Holtburg sunset): a warm sun-side glow while near trees keep their contrast; 0.6
// washed them out. The fog's range stays the engine's 60 m: at 100-200 m the coarser grid went
// blocky around trees and the near haze turned into a veil.
static TAutoConsoleVariable<float> CVarFogForwardScatter(TEXT("ac.weather.FogForwardScatter"), 0.4f,
	TEXT("Volumetric fog scattering anisotropy (0 = even in every direction, 0.9 = almost all toward\n")
	TEXT("the light; 0.2 = engine default). Higher concentrates god rays around the sun."));
// Volumetric fog scatters the sky light and Lumen's translucency lighting evenly between the camera and
// everything distant. At night that lit the rain and overcast fog brighter than the dark sky behind it, a
// pale veil over trees and roofs (#5352). The engine has no fog-only switch for Lumen's share, so the fog's
// albedo blends down by the night blend instead and night fog mostly absorbs.
static TAutoConsoleVariable<float> CVarNightFogAlbedo(TEXT("ac.weather.NightFogAlbedo"), 0.3f,
	TEXT("Volumetric fog albedo at full night as a multiple of the day albedo, blended by the night blend.\n")
	TEXT("0.3 default; 1 = scatters as by day; 0 = night fog only absorbs."));
void UAcWeatherDomain::SetupAtmosphere()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World) { return; }

	for (TActorIterator<AVolumetricCloud> It(World); It; ++It)
	{
		VolumetricCloud = *It;
		break;
	}
	if (!VolumetricCloud)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		VolumetricCloud = World->SpawnActor<AVolumetricCloud>(
			AVolumetricCloud::StaticClass(), FTransform::Identity, Params);
		if (VolumetricCloud) { VolumetricCloud->Tags.Add(FName(TEXT("AcCloudRig"))); }
	}
	if (VolumetricCloud)
	{
		if (UVolumetricCloudComponent* Cloud = VolumetricCloud->FindComponentByClass<UVolumetricCloudComponent>())
		{
			UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"));
			if (Base)
			{
				CloudMID = UMaterialInstanceDynamic::Create(Base, this);
				// Disable the stock independent time-driven noise drift. Shared placement
				// below moves layout and detail together in the prevailing weather direction.
				CloudMID->SetVectorParameterValue(TEXT("Layout_WindControls"), FLinearColor(0, 0, 0, 0));
				float LayoutScaleKm = 256.0f;
				Base->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Layout_CloudGlobalScale")), LayoutScaleKm);
				CloudLayoutScaleCm = FMath::Max(LayoutScaleKm, 0.001f) * 100000.0f;
				CloudTravelCm = FVector::ZeroVector;
				CloudInitialWorldOrigin = World->OriginLocation;
				Cloud->SetMaterial(CloudMID);
			}
		}
	}

	for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
	{
		if (It->ActorHasTag(FName(TEXT("AcWeatherFog"))))
		{
			HeightFog = *It;
			break;
		}
	}
	if (!HeightFog)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		HeightFog = World->SpawnActor<AExponentialHeightFog>(
			AExponentialHeightFog::StaticClass(), FTransform::Identity, Params);
		if (HeightFog) { HeightFog->Tags.Add(FName(TEXT("AcWeatherFog"))); }
	}
	if (HeightFog)
	{
		if (UExponentialHeightFogComponent* Fog = HeightFog->GetComponent())
		{
			Fog->SetMobility(EComponentMobility::Movable);
			Fog->SetVolumetricFog(true);
			Fog->SetFogDensity(0.0f);
			Fog->SetFogHeightFalloff(0.15f);
			Fog->SetFogMaxOpacity(0.85f);
		}
	}
	HorizonFill = NewObject<UAcHorizonFill>(this);
	UE_LOG(LogAcWeather, Log, TEXT("AC weather: atmosphere presentation rig ready"));
}

void UAcWeatherDomain::ApplyClouds(float Coverage, bool bVisible)
{
	if (!VolumetricCloud) { return; }
	VolumetricCloud->SetActorHiddenInGame(!bVisible);
	const float MaterialCoverage = FMath::Clamp(
		Coverage + CVarCloudCoverage.GetValueOnGameThread(), -1.0f, 1.0f);
	if (CloudMID && !FMath::IsNearlyEqual(MaterialCoverage, LastAppliedCloudCoverage, 0.001f))
	{
		LastAppliedCloudCoverage = MaterialCoverage;
		CloudMID->SetScalarParameterValue(TEXT("Cloud_GlobalCoverage"), MaterialCoverage);
	}
}

void UAcWeatherDomain::ApplySkyLook()
{
	if (!VolumetricCloud) { return; }
	// Material side: density and the primary erosion strength (Noise_Strength.r; g/b/a keep the
	// stock instance values). Component side: layer bottom altitude and thickness, in km.
	// Change-gated like coverage: the smoothed values move every frame by tiny amounts, and a
	// component altitude write dirties the cloud's render state.
	const bool bMaterialChanged = CloudMID &&
		(!FMath::IsNearlyEqual(CurrentSkyDensity, LastAppliedSkyDensity, 0.00005f) ||
			!FMath::IsNearlyEqual(CurrentSkyErosion, LastAppliedSkyErosion, 0.002f));
	if (bMaterialChanged)
	{
		LastAppliedSkyDensity = CurrentSkyDensity;
		LastAppliedSkyErosion = CurrentSkyErosion;
		CloudMID->SetScalarParameterValue(TEXT("Cloud_GlobalDensity"), CurrentSkyDensity);
		CloudMID->SetVectorParameterValue(TEXT("Noise_Strength"),
			FLinearColor(CurrentSkyErosion, 0.08f, 0.03f, 2.5f));
	}
	const float ViewSampleScale = FMath::Clamp(CVarCloudViewSampleScale.GetValueOnGameThread(), 0.05f, 4.0f);
	if (!FMath::IsNearlyEqual(CurrentSkyLayerBottomKm, LastAppliedSkyLayerBottomKm, 0.01f) ||
		!FMath::IsNearlyEqual(CurrentSkyLayerHeightKm, LastAppliedSkyLayerHeightKm, 0.01f) ||
		ViewSampleScale != LastAppliedCloudViewSampleScale)
	{
		if (UVolumetricCloudComponent* Cloud = VolumetricCloud->FindComponentByClass<UVolumetricCloudComponent>())
		{
			LastAppliedSkyLayerBottomKm = CurrentSkyLayerBottomKm;
			LastAppliedSkyLayerHeightKm = CurrentSkyLayerHeightKm;
			LastAppliedCloudViewSampleScale = ViewSampleScale;
			Cloud->SetLayerBottomAltitude(CurrentSkyLayerBottomKm);
			Cloud->SetLayerHeight(CurrentSkyLayerHeightKm);
			Cloud->SetViewSampleCountScale(ViewSampleScale);
		}
	}
}

void UAcWeatherDomain::ApplyFog(const FAcWeatherProfile& Profile, bool bVisible, float Dt, bool bCaldera)
{
	if (!HeightFog) { return; }
	UExponentialHeightFogComponent* Fog = HeightFog->GetComponent();
	if (!Fog) { return; }
	bool bDisableDistanceFog = false;
	if (const UAcSettingsDomain* Settings = Subsystem ? Subsystem->GetDomain<UAcSettingsDomain>() : nullptr)
	{
		Settings->ReadPlayerOption(AcPlayerOptionCatalog::DisableDistanceFogOptionId, bDisableDistanceFog);
	}
	Fog->SetVisibility(!bDisableDistanceFog);

	const float SnowHaze = bVisible ? CurrentSnowStormAtmosphere : 0.0f;
	const float DustHaze = bVisible ? CurrentDustHaze : 0.0f;
	const float AshHaze = bVisible ? CurrentAshHaze : 0.0f;
	const float ClimateHaze = FMath::Max(DustHaze, AshHaze);
	const float ProfileDensity = Profile.FogFarM > 0.0f
		? FMath::Clamp(27.0f / Profile.FogFarM, 0.0f, 0.05f) : 0.0f;
	const float ClimateDensity = FMath::Lerp(
		FMath::Lerp(ProfileDensity, FMath::Max(ProfileDensity, 0.022f), DustHaze),
		FMath::Max(ProfileDensity, 0.018f), AshHaze);
	// Weather layer: the client-authored fog, floored by rain and cloud cover when those dials are set.
	const float WeatherFloor = FMath::Max(
		FMath::Clamp(Profile.RainIntensity, 0.0f, 1.0f) * FMath::Clamp(CVarRainFogDensity.GetValueOnGameThread(), 0.0f, 0.1f),
		FMath::Clamp(CurrentCloudCoverage, 0.0f, 1.0f) * FMath::Clamp(CVarOvercastFogDensity.GetValueOnGameThread(), 0.0f, 0.1f));
	const float WeatherDensity = bVisible
		? FMath::Max(FMath::Lerp(ClimateDensity, FMath::Max(ClimateDensity, 0.018f), SnowHaze) *
		  FMath::Max(0.0f, CVarFogScale.GetValueOnGameThread()), WeatherFloor) : 0.0f;
	// Time-of-day haze layer: the day and night anchors blended by the lighting night blend.
	const float Night = FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f);
	const float DayPart = bVisible ? (1.0f - Night) * FMath::Clamp(CVarDayFogDensity.GetValueOnGameThread(), 0.0f, 0.1f) : 0.0f;
	const float NightPart = bVisible ? Night * FMath::Clamp(CVarNightFogDensity.GetValueOnGameThread(), 0.0f, 0.1f) : 0.0f;
	const float HazeDensity = DayPart + NightPart;
	// Color and start follow each anchor's share of the haze, so an unused anchor never tints it.
	const float NightShare = HazeDensity > 0.0f ? NightPart / HazeDensity : 0.0f;
	const float Seconds = FMath::Max(0.01f, AcWeatherDomainInternal::CVarTransitionSeconds.GetValueOnGameThread());
	CurrentFogDensity = FMath::FInterpTo(CurrentFogDensity, WeatherDensity, Dt, 1.0f / Seconds);
	// The floors' own smoothed share, so only they (not a client-fog fade) extend the sky cutoff.
	CurrentFogFloor = FMath::FInterpTo(CurrentFogFloor, bVisible ? WeatherFloor : 0.0f, Dt, 1.0f / Seconds);
	const float CombinedDensity = FMath::Max(CurrentFogDensity, HazeDensity);
	// Blend only the extra haze into the existing Weather-owned volume. The clock already
	// fades HazeDensity. Do not smooth it into the weather density: a residual would gain
	// weather's near start/color on entering a dungeon, and would drive the weather overlay.
	const float Haze = CombinedDensity > 0.0f ?
		FMath::Max(0.0f, HazeDensity - CurrentFogDensity) / CombinedDensity : 0.0f;
	// The night half of the haze defaults to absorbing, not scattering the sky into a veil.
	const float NightHaze = Haze * NightShare * (CVarNightMistBrightness.GetValueOnGameThread() > 0.0f ? 0.0f : 1.0f);
	Fog->SetFogDensity(CombinedDensity);
	const float WeatherStart = FMath::Lerp(FMath::Lerp(FMath::Max(0.0f, Profile.FogNearM * 100.0f),
		5000.0f, ClimateHaze), 1500.0f, SnowHaze);
	const float HazeStart = FMath::Lerp(FMath::Clamp(CVarDayFogStartM.GetValueOnGameThread(), 0.0f, 2000.0f),
		FMath::Clamp(CVarNightFogStartM.GetValueOnGameThread(), 0.0f, 2000.0f), NightShare) * 100.0f;
	Fog->SetStartDistance(AcWeatherMath::HazeFogStart(WeatherStart, HazeStart, HazeDensity, Haze));
	// Absorbing night haze should darken distant scenery, not scatter the sky's light into a
	// glowing veil: keep only the weather density in volumetric fog there.
	const UExponentialHeightFogComponent* Defaults = GetDefault<UExponentialHeightFogComponent>();
	Fog->SetVolumetricFogExtinctionScale(Defaults->VolumetricFogExtinctionScale * (1.0f - NightHaze));
	Fog->SetVolumetricFogAlbedo((Defaults->VolumetricFogAlbedo.ReinterpretAsLinear() * FMath::Lerp(1.0f,
		FMath::Clamp(CVarNightFogAlbedo.GetValueOnGameThread(), 0.0f, 1.0f), Night)).ToFColorSRGB());
	Fog->SetVolumetricFogScatteringDistribution(
		FMath::Clamp(CVarFogForwardScatter.GetValueOnGameThread(), 0.0f, 0.9f));
	Fog->SetSkyAtmosphereAmbientContributionColorScale(
		Defaults->SkyAtmosphereAmbientContributionColorScale * (1.0f - NightHaze));
	Fog->SetFogMaxOpacity(FMath::Lerp(0.85f, 0.98f, Haze));
	// Airborne snow fills mountain elevations as well as valleys. No far cutoff:
	// distant ridges must not pop clear again beyond the storm's visibility range.
	// The caldera is hundreds of metres above sea level; valley falloff leaves its
	// ridges above almost all of the haze. Keep the existing Weather-owned volume.
	const float WeatherFalloff = bCaldera ? 0.005f
		: FMath::Clamp(CVarFogHeightFalloff.GetValueOnGameThread(), 0.001f, 2.0f);
	const float HazeFalloff = FMath::Clamp(CVarHazeHeightFalloff.GetValueOnGameThread(), 0.001f, 2.0f);
	Fog->SetFogHeightFalloff(FMath::Lerp(FMath::Lerp(WeatherFalloff, 0.001f, FMath::Max(SnowHaze, ClimateHaze)),
		HazeFalloff, Haze));
	// Keep the sky excluded throughout rain onset/clearing as well as the haze.
	// Only the existing snow/climate haze intentionally covers the sky.
	// A rain/overcast floor on a profile with no authored fog_far (including its fade after the
	// rain) keeps the sky clear past the ground too; snow and climate haze still cover it below. The
	// sky cutoff stands past the horizon ring around the farthest ground, the far terrain's included
	// (#4719); the clouds stay out of the fog through r.VolumetricCloud.HeightFog 0, not the cutoff.
	const float SkyCutoff = AcGroundWindow::SkyFogCutoffCm(AcGroundWindow::GetVisibleRadius());
	const float WeatherCutoff = AcWeatherMath::WeatherFogCutoff(
		FMath::Max(0.0f, Profile.FogFarM) * 100.0f, CurrentFogFloor > 0.0001f, SkyCutoff);
	Fog->SetFogCutoffDistance(AcWeatherMath::HazeFogCutoff(WeatherCutoff, HazeDensity, Haze,
		FMath::Max(SnowHaze, ClimateHaze), SkyCutoff));
	const FLinearColor BaseColor = Profile.FogColor.A > 0.0f ? Profile.FogColor :
		GetDefault<UExponentialHeightFogComponent>()->FogInscatteringLuminance;
	const FLinearColor ClimateColor = FMath::Lerp(FMath::Lerp(BaseColor,
		FLinearColor(0.5f, 0.4f, 0.28f), DustHaze), FLinearColor(0.3f, 0.3f, 0.32f), AshHaze);
	const FLinearColor WeatherColor = FMath::Lerp(ClimateColor, FLinearColor(0.48f, 0.53f, 0.58f), SnowHaze) *
		FMath::Max(0.0f, CVarWeatherFogBrightness.GetValueOnGameThread());
	const FLinearColor MistColor = FLinearColor(
		FMath::Max(0.0f, CVarNightMistTintR.GetValueOnGameThread()),
		FMath::Max(0.0f, CVarNightMistTintG.GetValueOnGameThread()),
		FMath::Max(0.0f, CVarNightMistTintB.GetValueOnGameThread())) *
		FMath::Max(0.0f, CVarNightMistBrightness.GetValueOnGameThread());
	const FLinearColor HazeColor = FMath::Lerp(
		BaseColor * FMath::Max(0.0f, CVarDayFogBrightness.GetValueOnGameThread()), MistColor, NightShare);
	Fog->SetFogInscatteringColor(FMath::Lerp(WeatherColor, HazeColor, Haze));
}

void UAcWeatherDomain::UpdateFogAnchor(bool bHavePlayer, double PlayerZ)
{
	if (!HeightFog)
	{
		return;
	}
	// World zero is the shipped anchor; following the player keeps the height falloff relative
	// to the ground the player stands on. Move only on a real change to avoid a per-frame dirty.
	const double TargetZ = CVarFogFollowPlayer.GetValueOnGameThread() != 0 && bHavePlayer
		? PlayerZ + CVarFogHeightOffsetM.GetValueOnGameThread() * 100.0 : 0.0;
	if (FMath::Abs(HeightFog->GetActorLocation().Z - TargetZ) > 50.0)
	{
		HeightFog->SetActorLocation(FVector(0.0, 0.0, TargetZ));
	}
}
