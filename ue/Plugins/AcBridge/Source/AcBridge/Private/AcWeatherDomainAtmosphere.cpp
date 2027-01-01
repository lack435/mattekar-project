// The weather-owned atmosphere rig for UAcWeatherDomain: the volumetric cloud deck (coverage and
// the sky-character look), the exponential height fog (weather, time-of-day haze, and its
// player-relative anchor) and the horizon fill past the streamed ground. UAcWeatherDomain is declared once in the public header and implemented
// across several translation units (see AcWeatherDomainInternal.h). Pure code motion split out of
// AcWeatherDomain.cpp -- behavior is unchanged.

#include "AcWeatherDomain.h"
#include "AcWeatherDomainInternal.h"

#include "AcAdminFog.h"
#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCinematicCameraDomain.h"
#include "AcFrameContext.h"
#include "AcGroundWindow.h"
#include "AcHorizonFill.h"
#include "AcRainCurtains.h"
#include "AcRainbow.h"
#include "AcGroundWindWisps.h"
#include "Util/AcClimateWeather.h"
#include "Util/AcFrameMath.h"
#include "Util/AcMeshPipelines.h"
#include "Util/AcWindGust.h"
#include "AcLightingController.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSeasonDomain.h"
#include "AcSettingsDomain.h"
#include "AcTeleportGate.h"
#include "AcWaterDomain.h"
#include "AcWaterTerrainGrid.h"
#include "AcWorldStreamer.h"
#include "Util/AcSpringAridity.h"
#include "Util/AcWeatherMath.h"

#include "Components/ExponentialHeightFogComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/OutputDevice.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

// -0.3 (#1468 night pass): -0.2 still read overcast on authored-clear day groups; -0.3 lets a
// clear sky be clear while cloudy/rain groups (0.58+) stay clouded.
static TAutoConsoleVariable<float> CVarCloudCoverage(TEXT("ac.CloudCoverage"), -0.3f,
	TEXT("Developer bias added to client-authored cloud coverage."));
// The cloud pass's main view samples, as a multiple of the stock count. Effects Quality sets it;
// DefaultScalability.ini carries the per-tier values and their measured GPU cost (#4568).
static TAutoConsoleVariable<float> CVarCloudViewSampleScale(TEXT("ac.CloudViewSampleScale"), 0.5f,
	TEXT("Volumetric cloud view sample count scale (1 = the engine's stock count)."),
	ECVF_Scalability);
static TAutoConsoleVariable<int32> CVarCloudPerSampleTransmittance(TEXT("ac.weather.CloudPerSampleTransmittance"), 1,
	TEXT("1 = evaluate atmospheric light transmittance per cloud sample for richer sunrise/sunset gradients."));
static TAutoConsoleVariable<int32> CVarCloudFastPath(TEXT("ac.weather.CloudFastPath"), 1,
	TEXT("1 = lossless early-out fast path for volumetric clouds and cloud shadows (#9944); 0 = legacy path."));

bool UAcWeatherDomain::IsCloudFastPathEnabled()
{
	return CVarCloudFastPath.GetValueOnGameThread() != 0;
}

float UAcWeatherDomain::ResolveCloudTracingStartMaxDistanceKm(bool bFastPath)
{
	// AcCloudField.ush returns 0 for HorizDistKm >= 165 km. With cloud tops <= 25 km,
	// sqrt(165^2 + 25^2) = 166.88 km < 167 km, so any ray entering past 167 km is strictly empty.
	return bFastPath ? 167.0f : 350.0f;
}
static TAutoConsoleVariable<float> CVarFogScale(TEXT("ac.weather.FogDensityScale"), 1.0f,
	TEXT("Developer multiplier for client-authored weather fog density."));
static TAutoConsoleVariable<float> CVarNightFogDensity(TEXT("ac.weather.NightFogDensity"), 0.1f,
	TEXT("Outdoor distance haze density at the night anchor (0..0.1, 0 disables). Fades out by day."));
static TAutoConsoleVariable<float> CVarNightFogStartM(TEXT("ac.weather.NightFogStartM"), 500.0f,
	TEXT("Clear-air distance in metres before night haze begins; closer weather fog keeps its own start."));
// Tunable fog layers (docs/weather.md "Fog"). The time-of-day haze blends a day and a night
// anchor by the lighting night blend; the weather layer floors the client-authored fog by
// rain and cloud cover. The day haze uses a gentle height falloff anchored at the player's
// feet (#8816) so deep canyons/plateaus (e.g. Obsidian Plains) keep readable aerial depth
// instead of blowing up exponentially below eye level.
static TAutoConsoleVariable<float> CVarDayFogDensity(TEXT("ac.weather.DayFogDensity"), 0.008f,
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
static TAutoConsoleVariable<float> CVarHazeHeightFalloff(TEXT("ac.weather.HazeHeightFalloff"), 0.045f,
	TEXT("Day/night haze height falloff (0.001..2; 0.001 is uniform, higher settles into valleys)."));
static TAutoConsoleVariable<int32> CVarFogFollowPlayer(TEXT("ac.weather.FogFollowPlayer"), 1,
	TEXT("1 = anchor the fog's height to the player (plus ac.weather.FogHeightOffsetM); 0 = world zero,\n")
	TEXT("where the falloff thins the weather fog to almost nothing on high ground."));
static TAutoConsoleVariable<float> CVarFogHeightOffsetM(TEXT("ac.weather.FogHeightOffsetM"), 0.0f,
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
				TEXT("/Game/Mattekar/Rendition/Sky/M_AcVolumetricCloud.M_AcVolumetricCloud"));
			bUsingCustomCloudMaterial = Base != nullptr;
			if (!Base)
			{
				UE_LOG(LogAcWeather, Warning,
					TEXT("AC weather: M_AcVolumetricCloud missing, falling back to stock volumetric cloud material"));
				Base = LoadObject<UMaterialInterface>(nullptr,
					TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"));
			}
			if (Base)
			{
				CloudMID = UMaterialInstanceDynamic::Create(Base, this);
				if (bUsingCustomCloudMaterial)
				{
					CloudLayoutScaleCm = 620000.0f;
					// Focus the 10 shadow-ray samples across the tightened cloud shell instead of 15 km.
					Cloud->SetShadowTracingDistance(8.0f);
				}
				else
				{
					// Disable the stock independent time-driven noise drift. Shared placement
					// below moves layout and detail together in the prevailing weather direction.
					CloudMID->SetVectorParameterValue(TEXT("Layout_WindControls"), FLinearColor(0, 0, 0, 0));
					float LayoutScaleKm = 256.0f;
					Base->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Layout_CloudGlobalScale")), LayoutScaleKm);
					CloudLayoutScaleCm = FMath::Max(LayoutScaleKm, 0.001f) * 100000.0f;
				}
				CloudTravelCm = FVector::ZeroVector;
				CloudDetailPhase = 0.0f;
				CloudInitialWorldOrigin = World->OriginLocation;
				LastAppliedCloudCoverage = -1000.0f;
				LastAppliedSkyDensity = -1.0f;
				LastAppliedSkyErosion = -1.0f;
				LastAppliedSkyLayerBottomKm = -1.0f;
				LastAppliedSkyLayerHeightKm = -1.0f;
				LastAppliedCloudViewSampleScale = -1.0f;
				LastAppliedCloudGroundAlbedo = FColor(0, 0, 0, 0);
				LastAppliedPerSampleTransmittance = -1;
				LastAppliedCloudFastPath = -1;
				LastAppliedCloudWindVelocity = FVector2D(1e30, 1e30);
				LastAppliedLightningFlash = -1.0f;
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
			Fog->SetSecondFogDensity(0.0f);
			Fog->SetSecondFogHeightFalloff(2.0f);
			Fog->SetFogHeightFalloff(0.15f);
			Fog->SetFogMaxOpacity(0.85f);
		}
	}
	if (!HorizonFill)
	{
		HorizonFill = NewObject<UAcHorizonFill>(this);
	}
	if (!RainCurtains)
	{
		RainCurtains = NewObject<UAcRainCurtains>(this);
	}
	if (!Rainbow)
	{
		Rainbow = NewObject<UAcRainbow>(this);
	}
	if (!GroundWindWisps)
	{
		GroundWindWisps = NewObject<UAcGroundWindWisps>(this);
	}
	RequestWeatherMeshPipelines();
	UE_LOG(LogAcWeather, Log, TEXT("AC weather: atmosphere presentation rig ready"));
}

void UAcWeatherDomain::RequestWeatherMeshPipelines()
{
	// The rain and snow sprites are Niagara's, which asks for its own. These are procedural meshes, which do not, and they
	// first appear in the middle of play. All are movable and cast no shadow.
	WeatherMeshMaterials.Reset();
	const auto Request = [this](TConstArrayView<const TCHAR*> Paths, bool bAffectDynamicIndirectLighting)
	{
		FPSOPrecacheParams Params;
		Params.bCastShadow = false;
		Params.bAffectDynamicIndirectLighting = bAffectDynamicIndirectLighting;
		Params.SetMobility(EComponentMobility::Movable);
		for (const TCHAR* Path : Paths)
		{
			// A missing material is reported by the effect that draws it.
			if (UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, Path))
			{
				AcUtil::RequestMeshPipelines(*Material, Params, EPSOPrecachePriority::Medium);
				WeatherMeshMaterials.Add(Material);
			}
		}
	};
	Request({
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcRainCurtain.M_AcRainCurtain"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcGroundWindWisp.M_AcGroundWindWisp"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcRainbow.M_AcRainbow"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcLightningBolt.M_AcLightningBolt")}, false);
	// The night sky and the desert's noon heat (#9442). Both looks' stars and moons: the player can switch at any time.
	Request({
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcStars.M_AcStars"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcSkyStarsRemastered.M_AcSkyStarsRemastered"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcSkyDust.M_AcSkyDust"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcSkyMeteor.M_AcSkyMeteor"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoon.M_AcMoon"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonGlow.M_AcMoonGlow"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonHalo.M_AcMoonHalo"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonAtmosphere.M_AcMoonAtmosphere"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonRemastered.M_AcMoonRemastered"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcWinterAurora.M_AcWinterAurora"),
		TEXT("/Game/Mattekar/Weather/M_AcDesertHeat.M_AcDesertHeat")}, true);
}

void UAcWeatherDomain::ApplyClouds(float Coverage, bool bVisible, bool bSkyOutOfSight)
{
	if (!VolumetricCloud) { return; }
	// A cinematic path or the free camera can leave the player's sealed room and see the sky.
	const UAcCinematicCameraDomain* Cinematic = Subsystem ? Subsystem->GetDomain<UAcCinematicCameraDomain>() : nullptr;
	FAcCinematicPose DetachedView;
	const bool bViewFollowsPlayer = !Cinematic || !Cinematic->GetViewPose(DetachedView);
	VolumetricCloud->SetActorHiddenInGame(!bVisible || (bSkyOutOfSight && bViewFollowsPlayer));
	if (!bVisible)
	{
		ApplyCloudWindVelocity(FVector2D::ZeroVector);
		CloudFieldState.bVisible = false;
		CloudFieldState.AppliedCoverage = 0.0f;
	}
	if (!CloudMID) { return; }
	if (bUsingCustomCloudMaterial)
	{
		// DefaultGame.ini persists ac.CloudCoverage=-0.3 as the historical neutral point for the
		// stock material; treat -0.3 as zero bias on M_AcVolumetricCloud so existing configs stay neutral.
		const float Bias = CVarCloudCoverage.GetValueOnGameThread() + 0.3f;
		const float MaterialCoverage = FMath::Clamp(Coverage + Bias, 0.0f, 1.0f);
		CloudFieldState.bVisible = bVisible;
		CloudFieldState.AppliedCoverage = bVisible ? MaterialCoverage : 0.0f;
		if (!FMath::IsNearlyEqual(MaterialCoverage, LastAppliedCloudCoverage, 0.001f))
		{
			LastAppliedCloudCoverage = MaterialCoverage;
			CloudMID->SetScalarParameterValue(TEXT("Coverage"), MaterialCoverage);
		}
		return;
	}
	CloudFieldState.bVisible = false;
	CloudFieldState.AppliedCoverage = 0.0f;
	const float MaterialCoverage = FMath::Clamp(
		Coverage + CVarCloudCoverage.GetValueOnGameThread(), -1.0f, 1.0f);
	if (!FMath::IsNearlyEqual(MaterialCoverage, LastAppliedCloudCoverage, 0.001f))
	{
		LastAppliedCloudCoverage = MaterialCoverage;
		CloudMID->SetScalarParameterValue(TEXT("Cloud_GlobalCoverage"), MaterialCoverage);
	}
}

void UAcWeatherDomain::ApplySkyLook()
{
	if (!VolumetricCloud) { return; }
	const float ViewSampleScale = FMath::Clamp(CVarCloudViewSampleScale.GetValueOnGameThread(), 0.05f, 4.0f);
	if (bUsingCustomCloudMaterial)
	{
		if (CloudMID)
		{
			CloudMID->SetVectorParameterValue(TEXT("CloudTravel"),
				FLinearColor(CloudFieldState.MacroTravelUV.X, CloudFieldState.MacroTravelUV.Y,
					CloudFieldState.MacroScaleCm, 0.0f));
			CloudMID->SetVectorParameterValue(TEXT("WindDirection"),
				FLinearColor(CloudFieldState.WindDir.X, CloudFieldState.WindDir.Y,
					CloudFieldState.DetailPhase, 0.0f));
			CloudMID->SetScalarParameterValue(TEXT("CloudType"), CloudFieldState.CloudType);
			// The height fog leaves the clouds alone (r.VolumetricCloud.HeightFog 0), so under a fog
			// mode they dissolve here instead, early enough not to stand white in a coloured sky.
			const float CloudShare = AdminFog ? FMath::Cube(1.0f - AdminFog->GetStrength()) : 1.0f;
			CloudMID->SetScalarParameterValue(TEXT("Density"), CloudFieldState.Density * CloudShare);
			CloudMID->SetScalarParameterValue(TEXT("Erosion"), CloudFieldState.Erosion);
			CloudMID->SetScalarParameterValue(TEXT("LowerTopFrac"), CloudFieldState.LowerTopFrac);
			CloudMID->SetScalarParameterValue(TEXT("AnvilStrength"), CloudFieldState.AnvilStrength);
			CloudMID->SetScalarParameterValue(TEXT("CirrusAmount"), CloudFieldState.CirrusAmount * CloudShare);
			CloudMID->SetVectorParameterValue(TEXT("BaseAlbedo"), CloudFieldState.BaseAlbedo);
			CloudMID->SetVectorParameterValue(TEXT("TopAlbedo"), CloudFieldState.TopAlbedo);
			CloudMID->SetScalarParameterValue(TEXT("UndersideAO"), CloudFieldState.UndersideAO);
			CloudMID->SetScalarParameterValue(TEXT("PhaseG"), CloudFieldState.PhaseG);
			CloudMID->SetScalarParameterValue(TEXT("PhaseG2"), CloudFieldState.PhaseG2);
			CloudMID->SetScalarParameterValue(TEXT("PhaseBlend"), CloudFieldState.PhaseBlend);
			CloudMID->SetScalarParameterValue(TEXT("MultiScatterContribution"),
				CloudFieldState.MultiScatterContribution);
			CloudMID->SetScalarParameterValue(TEXT("MultiScatterOcclusion"),
				CloudFieldState.MultiScatterOcclusion);
			CloudMID->SetScalarParameterValue(TEXT("MultiScatterEccentricity"),
				CloudFieldState.MultiScatterEccentricity);
			CloudMID->SetVectorParameterValue(TEXT("HorizonMistColor"), CloudFieldState.HorizonMistColor);
			CloudMID->SetScalarParameterValue(TEXT("HorizonMistStrength"), CloudFieldState.HorizonMistStrength);
			CloudMID->SetScalarParameterValue(TEXT("CloudFastPath"),
				IsCloudFastPathEnabled() ? 1.0f : 0.0f);
		}
		const int32 PerSample = CVarCloudPerSampleTransmittance.GetValueOnGameThread() != 0 ? 1 : 0;
		const int32 FastPath = IsCloudFastPathEnabled() ? 1 : 0;
		const FColor TargetGroundAlbedo = CloudFieldState.GroundAlbedo.ToFColor(true);
		const bool bGroundChanged =
			FMath::Abs(int32(TargetGroundAlbedo.R) - int32(LastAppliedCloudGroundAlbedo.R)) >= 2 ||
			FMath::Abs(int32(TargetGroundAlbedo.G) - int32(LastAppliedCloudGroundAlbedo.G)) >= 2 ||
			FMath::Abs(int32(TargetGroundAlbedo.B) - int32(LastAppliedCloudGroundAlbedo.B)) >= 2;
		// Keep altitude threshold sub-pixel smooth (0.002 km = 2 m, not 50 m) so weather transitions
		// glide vertically instead of stepping, while still doing zero proxy updates in steady state.
		if (!FMath::IsNearlyEqual(CloudFieldState.LayerBottomKm, LastAppliedSkyLayerBottomKm, 0.002f) ||
			!FMath::IsNearlyEqual(CloudFieldState.LayerHeightKm, LastAppliedSkyLayerHeightKm, 0.002f) ||
			ViewSampleScale != LastAppliedCloudViewSampleScale ||
			PerSample != LastAppliedPerSampleTransmittance ||
			FastPath != LastAppliedCloudFastPath ||
			bGroundChanged)
		{
			if (UVolumetricCloudComponent* Cloud = VolumetricCloud->FindComponentByClass<UVolumetricCloudComponent>())
			{
				LastAppliedSkyLayerBottomKm = CloudFieldState.LayerBottomKm;
				LastAppliedSkyLayerHeightKm = CloudFieldState.LayerHeightKm;
				LastAppliedCloudViewSampleScale = ViewSampleScale;
				LastAppliedPerSampleTransmittance = PerSample;
				LastAppliedCloudFastPath = FastPath;
				LastAppliedCloudGroundAlbedo = TargetGroundAlbedo;
				Cloud->SetLayerBottomAltitude(CloudFieldState.LayerBottomKm);
				Cloud->SetLayerHeight(CloudFieldState.LayerHeightKm);
				Cloud->SetTracingStartMaxDistance(ResolveCloudTracingStartMaxDistanceKm(FastPath != 0));
				Cloud->SetViewSampleCountScale(ViewSampleScale);
				Cloud->SetShadowViewSampleCountScale(FMath::Clamp(ViewSampleScale, 0.45f, 1.0f));
				Cloud->SetGroundAlbedo(TargetGroundAlbedo);
				Cloud->bUsePerSampleAtmosphericLightTransmittance = (PerSample != 0);
				Cloud->MarkRenderStateDirty();
			}
		}
		if (!VolumetricCloud->IsHidden())
		{
			ApplyCloudWindVelocity(CloudFieldState.WindVelocityCmPerSec);
		}
		return;
	}
	ApplyCloudWindVelocity(FVector2D::ZeroVector);
	// Fallback stock material path: density and primary erosion strength (Noise_Strength.r).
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

void UAcWeatherDomain::ApplyCloudWindVelocity(const FVector2D& VelocityCmPerSec)
{
	FVector2D Clamped(
		FMath::IsFinite(VelocityCmPerSec.X) ? VelocityCmPerSec.X : 0.0,
		FMath::IsFinite(VelocityCmPerSec.Y) ? VelocityCmPerSec.Y : 0.0);
	// Snap sub-millimetre/s tails to exact zero so ForceWindStrength 0 cleanly turns off VolCloudWriteVelocity.
	if (Clamped.IsNearlyZero(0.1))
	{
		Clamped = FVector2D::ZeroVector;
	}
	const bool bUnchanged = Clamped.IsZero()
		? LastAppliedCloudWindVelocity.IsZero()
		: (FMath::IsNearlyEqual(Clamped.X, LastAppliedCloudWindVelocity.X, 0.1) &&
			FMath::IsNearlyEqual(Clamped.Y, LastAppliedCloudWindVelocity.Y, 0.1));
	if (bUnchanged)
	{
		return;
	}
	LastAppliedCloudWindVelocity = Clamped;
	if (IConsoleVariable* VelX = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.WindVelocityX")))
	{
		VelX->Set(static_cast<float>(Clamped.X), ECVF_SetByCode);
	}
	if (IConsoleVariable* VelY = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.WindVelocityY")))
	{
		VelY->Set(static_cast<float>(Clamped.Y), ECVF_SetByCode);
	}
}

static TAutoConsoleVariable<float> CVarLightningCloudGlow(
	TEXT("ac.weather.LightningCloudGlow"), 1.0f,
	TEXT("Scale multiplier for localized in-cloud lightning illumination (#8958)."));

void UAcWeatherDomain::ApplyCloudLightning(const FAcFrameContextV2& Ctx)
{
	if (!bUsingCustomCloudMaterial || !CloudMID) { return; }
	// Compensate auto-exposure brightening at dusk/night so localized cloud flashes preserve
	// sculpted dark storm billows instead of blowing out the upper sky to solid white.
	const float Night = FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f);
	const float ExposureScale = FMath::Lerp(1.0f, 0.22f, Night);
	const float GlowScale = FMath::Max(0.0f, CVarLightningCloudGlow.GetValueOnGameThread()) * ExposureScale;
	const float WideIntensity = bLightningActive ? FMath::Max(0.0f, LightningCloudWideIntensity) * GlowScale : 0.0f;
	const float CoreIntensity = bLightningActive ? FMath::Max(0.0f, LightningCloudCoreIntensity) * GlowScale : 0.0f;
	if (WideIntensity <= 0.001f && CoreIntensity <= 0.001f &&
		LastAppliedLightningFlash <= 0.001f && LastAppliedLightningCloudCore <= 0.001f)
	{
		return;
	}
	LastAppliedLightningFlash = WideIntensity;
	LastAppliedLightningCloudCore = CoreIntensity;
	CloudMID->SetScalarParameterValue(TEXT("LightningFlashIntensity"), WideIntensity);
	CloudMID->SetScalarParameterValue(TEXT("LightningFlashCore"), CoreIntensity);
	if (WideIntensity > 0.001f || CoreIntensity > 0.001f)
	{
		// Cloud anchor is already in UE origin-relative world space (matches WorldPosCm in AcCloudField.ush).
		const FVector AnchorKm = LightningCloudAnchorWorld * 0.00001;
		CloudMID->SetVectorParameterValue(TEXT("LightningFlashPosKm"),
			FLinearColor(AnchorKm.X, AnchorKm.Y, AnchorKm.Z, 0.0f));
		CloudMID->SetVectorParameterValue(TEXT("LightningFlashAxis"),
			FLinearColor(LightningFlashAxisKm.X, LightningFlashAxisKm.Y, LightningFlashAxisKm.Z, 0.0f));
	}
}

void UAcWeatherDomain::UpdateRainCurtains(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, bool bVisible)
{
	if (!RainCurtains)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !bVisible || !CloudFieldState.bVisible || CurrentPrecipitation == EPrecipitation::Snow ||
		CurrentPrecipitation == EPrecipitation::Dust || CurrentPrecipitation == EPrecipitation::Ash)
	{
		RainCurtains->Hide();
		return;
	}
	// Drive rain curtains smoothly from active rain intensity (works in both ordinary rain and storms).
	const float RainLevel = FMath::Max(SurfaceRainIntensity,
		CurrentPrecipitation == EPrecipitation::Rain ? CurrentPrecipitationIntensity : 0.0f);
	const float EffectiveRain = FMath::Max(RainLevel, Profile.Kind == EAcWeatherKind::Rain ? Profile.RainIntensity * 0.75f : 0.0f);
	if (EffectiveRain <= 0.01f)
	{
		RainCurtains->Hide();
		return;
	}
	FAcRainCurtainParams Params;
	Params.bVisible = true;
	Params.MacroTravelUV = CloudFieldState.MacroTravelUV;
	Params.MacroScaleCm = CloudFieldState.MacroScaleCm;
	Params.WindDir = CloudFieldState.WindDir;
	Params.WindStrength = FMath::Clamp(WeatherWind.Size(), 0.0f, 1.0f);
	Params.Coverage = CloudFieldState.AppliedCoverage;
	Params.CloudType = CloudFieldState.CloudType;
	Params.LayerBottomKm = CloudFieldState.LayerBottomKm;
	Params.RainIntensity = FMath::Clamp(EffectiveRain, 0.0f, 1.0f);
	Params.StormBlend = Profile.bStormCapable
		? FMath::Clamp((EffectiveRain - 0.35f) / 0.55f, 0.25f, 1.0f)
		: FMath::Clamp((EffectiveRain - 0.65f) / 0.35f, 0.0f, 0.35f);
	Params.NightBlend = FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f);
	Params.DeltaSeconds = World->GetDeltaSeconds();
	Params.FogTint = CloudFieldState.HorizonMistColor;
	if (Ctx.Frame)
	{
		const AcLighting& Lighting = Ctx.Frame->header.lighting;
		FVector ToSun(Lighting.sun_direction.x, -Lighting.sun_direction.y, Lighting.sun_direction.z);
		if (ToSun.SizeSquared() > KINDA_SMALL_NUMBER)
		{
			Params.SunDirection = ToSun.GetSafeNormal();
		}
	}
	if (bLightningActive && LightningCloudWideIntensity > 0.005f)
	{
		Params.LightningPosKm = LightningCloudAnchorWorld * 0.00001;
		Params.LightningIntensity = FMath::Clamp(LightningCloudWideIntensity, 0.0f, 2.5f);
	}
	RainCurtains->Update(*World, Params);
}

void UAcWeatherDomain::UpdateRainbow(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, bool bVisible, float Dt)
{
	if (!Rainbow)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const bool bDryOrColdClimate = CurrentPrecipitation == EPrecipitation::Snow ||
		CurrentPrecipitation == EPrecipitation::Dust || CurrentPrecipitation == EPrecipitation::Ash ||
		bPlayerRegionSnowClimate || CurrentTerrainClimate == EAcTerrainClimate::Snow ||
		CurrentTerrainClimate == EAcTerrainClimate::Ash;

	const float RainLevel = FMath::Max(SurfaceRainIntensity,
		CurrentPrecipitation == EPrecipitation::Rain ? CurrentPrecipitationIntensity : 0.0f);
	const float EffectiveRain = bDryOrColdClimate
		? 0.0f
		: FMath::Max(RainLevel, Profile.Kind == EAcWeatherKind::Rain ? Profile.RainIntensity * 0.75f : 0.0f);
	const float SafeDt = FMath::Clamp(Dt, 0.0f, 0.25f);
	if (bDryOrColdClimate)
	{
		RecentRainTail = 0.0f;
	}
	else if (EffectiveRain > 0.08f)
	{
		const float TargetTail = FMath::Clamp(EffectiveRain * 1.25f, 0.0f, 1.0f);
		RecentRainTail = FMath::FInterpTo(RecentRainTail, TargetTail, SafeDt, 0.12f);
	}
	else if (RecentRainTail > 0.0f)
	{
		// Keep aging even while the rainbow is hidden (e.g. inside a dungeon or with clouds off)
		// so a stale clearing tail never survives indefinitely across dry spells.
		RecentRainTail = FMath::Max(0.0f, RecentRainTail - SafeDt / 120.0f);
	}

	if (!World || !bVisible || !CloudFieldState.bVisible || bDryOrColdClimate)
	{
		Rainbow->Hide();
		return;
	}

	FAcRainbowParams Params;
	Params.bVisible = true;
	Params.MacroTravelUV = CloudFieldState.MacroTravelUV;
	Params.MacroScaleCm = CloudFieldState.MacroScaleCm;
	Params.WindDir = CloudFieldState.WindDir;
	Params.DetailPhase = CloudFieldState.DetailPhase;
	Params.Coverage = CloudFieldState.AppliedCoverage;
	Params.CloudType = CloudFieldState.CloudType;
	Params.LayerBottomKm = CloudFieldState.LayerBottomKm;
	Params.RainIntensity = FMath::Clamp(EffectiveRain, 0.0f, 1.0f);
	Params.RecentRainTail = RecentRainTail;
	Params.NightBlend = FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f);
	Params.bStormCapable = Profile.bStormCapable;
	if (!Ctx.Frame || (Ctx.Frame->header.lighting.flags & AC_LIGHTING_STATE_VALID) == 0)
	{
		Rainbow->Hide();
		return;
	}
	const AcLighting& Lighting = Ctx.Frame->header.lighting;
	FVector ToSun(Lighting.sun_direction.x, -Lighting.sun_direction.y, Lighting.sun_direction.z);
	if (ToSun.SizeSquared() <= KINDA_SMALL_NUMBER)
	{
		Rainbow->Hide();
		return;
	}
	Params.SunDirection = ToSun.GetSafeNormal();
	const FColor SunPacked(Lighting.sun_color);
	Params.SunColor = FLinearColor(SunPacked.R / 255.0f, SunPacked.G / 255.0f, SunPacked.B / 255.0f, 1.0f);
	Rainbow->Update(*World, Params);
}

void UAcWeatherDomain::UpdateGroundWindWisps(const FAcFrameContextV2& Ctx, bool bVisible, float Dt)
{
	if (!GroundWindWisps)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!World || !Streamer || !bVisible || !Ctx.PresentationFrame().bHavePlayerPose)
	{
		GroundWindWisps->Hide();
		return;
	}

	const float WindStrength = static_cast<float>(WeatherWind.Size());
	if (WindStrength <= 0.18f)
	{
		GroundWindWisps->Hide();
		return;
	}

	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	const bool bWinterSnowSeason = Season && Season->GetSnowClimateSeason() == EAcSeason::Winter;
	const IConsoleVariable* ForcePrecipVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.weather.ForcePrecipitation"));
	const IConsoleVariable* ForceSnowClimateVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.weather.surface.ForceSnowClimate"));
	const int32 ForcedPrecip = ForcePrecipVar ? ForcePrecipVar->GetInt() : -1;
	const bool bForcedSnow = ForcedPrecip == 2 || (ForceSnowClimateVar && ForceSnowClimateVar->GetInt() > 0);
	const bool bForcedDust = ForcedPrecip == 3;

	const bool bInDesertArea = Ctx.PresentationFrame().bHavePlayerLandblock &&
		AcClimateWeather::IsDesertWeatherArea(Ctx.PresentationFrame().PlayerLandblock);
	const bool bSnowRegion = bPlayerRegionSnowClimate || CurrentTerrainClimate == EAcTerrainClimate::Snow ||
		CurrentPrecipitation == EPrecipitation::Snow || bWinterSnowSeason || bForcedSnow;
	const bool bDesertRegion = CurrentTerrainClimate == EAcTerrainClimate::Dust ||
		CurrentPrecipitation == EPrecipitation::Dust || bInDesertArea || bForcedDust;
	if (!bSnowRegion && !bDesertRegion)
	{
		GroundWindWisps->Hide();
		return;
	}

	const FVector PlayerLoc = Ctx.PresentationFrame().PlayerUeLocation;
	const FVector AbsPos = PlayerLoc + FVector(World->OriginLocation);
	const AcWindGust::FState GustState{ WeatherWind, WindPhaseOffset, CurrentSnowWindBlend };
	const float AirSpeed = static_cast<float>(
		AcWindGust::AirVelocity(GustState, FVector2D(AbsPos.X, AbsPos.Y), World->GetTimeSeconds()).Size());
	constexpr float PeakAirSpeed = AcWindGust::SteadyAirCmPerSecond + AcWindGust::GustAirCmPerSecond;
	const float GustFactor = FMath::Clamp(AirSpeed / PeakAirSpeed, 0.0f, 1.0f);

	// Wet, rain-soaked ground cannot lift dry sand wisps or dry snow spindrift; suppress both while
	// rain is falling or the surface is still freshly drenched from a passing storm.
	const float RainLevel = FMath::Max3(
		SurfaceRainIntensity,
		CurrentPrecipitation == EPrecipitation::Rain ? CurrentPrecipitationIntensity : 0.0f,
		RecentRainTail * 0.75f);
	const float DryGroundFactor = 1.0f - FMath::SmoothStep(0.02f, 0.25f, RainLevel);

	const float SnowActivity = bSnowRegion
		? FMath::Max(FMath::SmoothStep(0.18f, 0.85f, FMath::Max(SurfaceSnowIntensity, CurrentSnowStormAtmosphere)),
			FMath::SmoothStep(0.42f, 0.92f, WindStrength) * 0.75f) * (bForcedSnow ? 1.0f : DryGroundFactor)
		: 0.0f;
	const float SandActivity = bDesertRegion
		? FMath::Max(FMath::SmoothStep(0.12f, 0.80f, CurrentDustHaze),
			FMath::SmoothStep(0.40f, 0.92f, WindStrength) * 0.85f) * (bForcedDust ? 1.0f : DryGroundFactor)
		: 0.0f;
	if (SnowActivity <= 0.02f && SandActivity <= 0.02f)
	{
		GroundWindWisps->Hide();
		return;
	}

	// Only let dev precipitation forces bypass real terrain sourcing when the player is outside a real
	// desert/snow area (e.g., testing dust in Holtburg); inside desert or snow biomes, every ribbon
	// still respects real sand/snow terrain vs water, grass oases, and stone town roads.
	const bool bAllowAnyLandForForcedSnow = bForcedSnow && !bWinterSnowSeason &&
		CurrentTerrainClimate != EAcTerrainClimate::Snow;
	const bool bAllowAnyLandForForcedDust = bForcedDust && !bInDesertArea &&
		CurrentTerrainClimate != EAcTerrainClimate::Dust;
	const UAcAssetLibrary* LocalAssets = Assets;

	const auto ClassifyTerrain = [Streamer, LocalAssets, Season, bWinterSnowSeason,
		SnowActivity, SandActivity, bAllowAnyLandForForcedSnow, bAllowAnyLandForForcedDust](
		double AbsAcXcm, double AbsAcYcm) -> EAcGroundWispSource
	{
		constexpr double BlockCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
		const int32 LbX = FMath::FloorToInt(AbsAcXcm / BlockCm);
		const int32 LbY = FMath::FloorToInt(AbsAcYcm / BlockCm);
		if (LbX < 0 || LbY < 0 || LbX >= AcUtil::AcExteriorLandblockCount || LbY >= AcUtil::AcExteriorLandblockCount)
		{
			return EAcGroundWispSource::None;
		}
		const uint32 Block = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
		const FVector LocalMeters(
			(AbsAcXcm - LbX * BlockCm) / AcUtil::AcToUe,
			(AbsAcYcm - LbY * BlockCm) / AcUtil::AcToUe, 0.0);
		uint16 Word = 0;
		if (!Streamer->SampleTerrainWord(Block, LocalMeters, Word))
		{
			return EAcGroundWispSource::None;
		}
		const uint8 Type = static_cast<uint8>((Word >> 2) & 0x1Fu);
		if (AcWaterTerrainGrid::IsWaterTerrainType(Type))
		{
			return EAcGroundWispSource::None;
		}
		const EAcTerrainClimate Authored = LocalAssets ? LocalAssets->FindTerrainClimate(Type) : EAcTerrainClimate::None;
		const bool bRoad = (Word & 3u) != 0;

		if (SnowActivity > 0.02f)
		{
			const bool bSeasonalSnow = bWinterSnowSeason && Authored == EAcTerrainClimate::None &&
				!Streamer->IsWinterClimateProtected(Block) && Season &&
				Season->IsSeasonalSnowClimate(Type, Block);
			const bool bSnowSite = !bRoad && (Authored == EAcTerrainClimate::Snow || bSeasonalSnow);
			if (bSnowSite || bAllowAnyLandForForcedSnow)
			{
				return EAcGroundWispSource::Snow;
			}
		}
		if (SandActivity > 0.02f)
		{
			const bool bDesertSite = !bRoad && (Authored == EAcTerrainClimate::Dust ||
				(AcSpringAridity::IsAridType(Type) && (AcClimateWeather::IsDesertWeatherArea(Block) ||
					Streamer->SampleSpringAridity(AbsAcXcm / AcUtil::AcToUe, AbsAcYcm / AcUtil::AcToUe) >= 0.5f)));
			if (bDesertSite || bAllowAnyLandForForcedDust)
			{
				return EAcGroundWispSource::Sand;
			}
		}
		return EAcGroundWispSource::None;
	};

	FAcGroundWindWispParams Params(ClassifyTerrain);
	Params.bVisible = true;
	Params.PlayerLocation = PlayerLoc;
	Params.WorldOrigin = World->OriginLocation;
	Params.WindDir = WeatherWind.SizeSquared() > 1e-6 ? WeatherWind.GetSafeNormal() : FVector2D(0.819, 0.574);
	Params.WindStrength = FMath::Clamp(WindStrength, 0.0f, 1.0f);
	Params.GustFactor = GustFactor;
	Params.SnowWispIntensity = SnowActivity;
	Params.SandWispIntensity = SandActivity;
	Params.Shelter = ShelterAmount;
	Params.NightBlend = FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f);
	Params.DeltaSeconds = Dt;
	Params.FogTint = CloudFieldState.HorizonMistColor;
	Params.Streamer = Streamer;
	if (Ctx.Frame && (Ctx.Frame->header.lighting.flags & AC_LIGHTING_STATE_VALID) != 0)
	{
		const AcLighting& Lighting = Ctx.Frame->header.lighting;
		FVector ToSun(Lighting.sun_direction.x, -Lighting.sun_direction.y, Lighting.sun_direction.z);
		if (ToSun.SizeSquared() > KINDA_SMALL_NUMBER)
		{
			Params.SunDirection = ToSun.GetSafeNormal();
		}
		const FColor SunPacked(Lighting.sun_color);
		Params.SunColor = FLinearColor(SunPacked.R / 255.0f, SunPacked.G / 255.0f, SunPacked.B / 255.0f, 1.0f);
	}
	GroundWindWisps->Update(*World, Params);
}

// Dereth's morning clock distinguishes the two low suns. The normal clear-weather
// breeze is 0.35, so keep the full riverbank look through that breeze.
static float MorningMistDensity(float DayFraction, float Autumn, float Wind, float Rain)
{
	const float Morning = FMath::SmoothStep(0.215f, 0.255f, DayFraction) *
		(1.0f - FMath::SmoothStep(0.27f, 0.36f, DayFraction));
	return 0.043f * Autumn * Morning * (1.0f - FMath::SmoothStep(0.35f, 0.7f, Wind)) *
		(1.0f - FMath::SmoothStep(0.0f, 0.5f, Rain));
}

// Fixed absolute probes keep a bank in place across rebases and player movement.
// A lake above the player must never put the camera deep inside the fog.
static TOptional<FVector> FindMistSource(const FVector& Player, TFunctionRef<bool(FVector2D, float&)> Sample)
{
	constexpr double Spacing = 2000.0;
	const FVector2D Centre(FMath::GridSnap(Player.X, Spacing), FMath::GridSnap(Player.Y, Spacing));
	double NearestSquared = FMath::Square(6000.0);
	TOptional<FVector> Source;
	for (int32 X = -3; X <= 3; ++X)
	{
		for (int32 Y = -3; Y <= 3; ++Y)
		{
			const FVector2D Point = Centre + FVector2D(X, Y) * Spacing;
			float Height = 0.0f;
			if (FVector2D::DistSquared(Point, FVector2D(Player)) >= NearestSquared ||
				!Sample(Point, Height) || Height > Player.Z + 100.0)
			{
				continue;
			}
			const FVector Candidate(Point, Height);
			const double DistanceSquared = FVector::DistSquared(Player, Candidate);
			if (DistanceSquared < NearestSquared)
			{
				NearestSquared = DistanceSquared;
				Source = Candidate;
			}
		}
	}
	return Source;
}

float UAcWeatherDomain::AutumnMistDensity(const FAcFrameContextV2& Context, float Rain, float& OutHeightOffset)
{
	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	const float Autumn = Season ? Season->GetAutumnWeight() : 0.0f;
	if (Autumn <= 0.0f || !Context.World || !(Context.Frame->sky.flags & AC_SKY_DAY_FRACTION_VALID) ||
		EffectiveQuality() == 0 || (!(Context.Frame->weather.flags & AC_WEATHER_ENABLED) &&
			AcWeatherDomainInternal::CVarForceState.GetValueOnGameThread() < 0))
	{
		return 0.0f;
	}
	const float Density = MorningMistDensity(Context.Frame->sky.day_fraction, Autumn, WeatherWind.Size(), Rain);
	const FAcCoherentPresentationFrameV1& Frame = Context.PresentationFrame();
	if (Density <= 0.0f || !Frame.bHavePlayerPose || !Frame.bHavePlayerLandblock ||
		CurrentTerrainClimate != EAcTerrainClimate::None || CurrentTerrainType == 0xff ||
		AcSpringAridity::IsAridType(CurrentTerrainType))
	{
		return 0.0f;
	}
	const UAcWorldStreamer* Streamer = Subsystem->GetDomain<UAcWorldStreamer>();
	const UAcWaterDomain* Water = Subsystem->GetDomain<UAcWaterDomain>();
	if (!Water || !Streamer || Streamer->UsesDatOutdoors(Frame.PlayerLandblock) ||
		Streamer->IsWinterClimateProtected(Frame.PlayerLandblock))
	{
		return 0.0f;
	}
	const FVector Player = Frame.PlayerUeLocation + FVector(Context.World->OriginLocation);
	if (WeatherClock >= NextMistSearch || FVector::DistSquared(Player, LastMistSearch) > FMath::Square(500.0) ||
		(MistSource && MistSource->Z > Player.Z + 100.0))
	{
		LastMistSearch = Player;
		NextMistSearch = WeatherClock + 0.5f;
		MistSource = FindMistSource(Player, [Water](FVector2D Point, float& OutHeight)
		{
			return Water->TryGetShelteredWaterHeight(Point, OutHeight);
		});
	}
	if (!MistSource)
	{
		return 0.0f;
	}
	// The primary fog can follow the player. Keep the second layer at the waterline.
	OutHeightOffset = MistSource->Z - Context.World->OriginLocation.Z - HeightFog->GetActorLocation().Z;
	return Density * (1.0 - FMath::SmoothStep(2000.0, 6000.0, FVector::Dist(Player, *MistSource)));
}

void UAcWeatherDomain::ApplyFog(const FAcFrameContextV2& Context, const FAcWeatherProfile& Profile,
	bool bVisible, float Dt, bool bCaldera)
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

	float MistHeightOffset = 0.0f;
	const float Mist = bVisible && !bDisableDistanceFog
		? AutumnMistDensity(Context, FMath::Max(Profile.RainIntensity, CurrentPrecipitationIntensity), MistHeightOffset)
		: 0.0f;
	if (Mist > 0.0f)
	{
		Fog->SetSecondFogHeightOffset(MistHeightOffset);
	}
	Fog->SetSecondFogDensity(Mist);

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
	CurrentFogDensity = FMath::FInterpTo(CurrentFogDensity, WeatherDensity, Dt, 1.0f / TransitionSeconds);
	// The floors' own smoothed share, so only they (not a client-fog fade) extend the sky cutoff.
	CurrentFogFloor = FMath::FInterpTo(CurrentFogFloor, bVisible ? WeatherFloor : 0.0f, Dt, 1.0f / TransitionSeconds);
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
	const float HazeMaxOpacity = FMath::Lerp(0.78f, 0.98f, NightShare);
	Fog->SetFogMaxOpacity(FMath::Lerp(0.85f, HazeMaxOpacity, Haze));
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
	const FLinearColor FinalFogColor = FMath::Lerp(WeatherColor, HazeColor, Haze);
	Fog->SetFogInscatteringColor(FinalFogColor);
	// Share active daytime weather fog with M_AcVolumetricCloud and M_AcFarTerrain so distant
	// horizon clouds dissolve naturally into rainy/snowy mist instead of cutting dark behind fogged hills.
	CloudFieldState.HorizonMistStrength = bDisableDistanceFog ? 0.0f
		: FMath::Clamp(CurrentFogDensity / 0.024f, 0.0f, 1.0f) * (1.0f - Night);
	CloudFieldState.HorizonMistColor = FinalFogColor;
	if (bVisible && AdminFog && AdminFog->GetStrength() > 0.0f)
	{
		ApplyAdminFog(*Fog, !bDisableDistanceFog);
	}
}

static TAutoConsoleVariable<float> CVarAdminFogDensity(TEXT("ac.weather.AdminFogDensity"), 0.22f,
	TEXT("Fog density of the server's fog mode (AdminEnvirons) in the Remastered look."));
static TAutoConsoleVariable<float> CVarAdminFogBrightness(TEXT("ac.weather.AdminFogBrightness"), 2.2f,
	TEXT("Brightness of the server's fog mode, day and night: exposure dims it with the rest of the night."));
static TAutoConsoleVariable<int32> CVarAdminFogForce(TEXT("ac.weather.AdminFogForce"), 0,
	TEXT("Testing: a fog mode's colour as decimal ARGB, 0 for the server's."));

void UAcWeatherDomain::AdvanceAdminFog(float Dt)
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	const FAcNativeSession* Session = Lobby ? Lobby->FindNativeInWorldSession() : nullptr;
	uint32 Color = Session ? Session->GetAdminFogColor() : 0u;
	if (const int32 Forced = CVarAdminFogForce.GetValueOnGameThread())
	{
		Color = static_cast<uint32>(Forced);
	}
	if (!AdminFog)
	{
		if (!Color)
		{
			return;
		}
		AdminFog = MakePimpl<FAcAdminFog>();
	}
	const UAcTeleportGate* Gate = Subsystem ? Subsystem->GetTeleportGate() : nullptr;
	AdminFog->Advance(Color, Gate && Gate->HidesWorld(), Dt);
}

void UAcWeatherDomain::ApplyAdminFog(UExponentialHeightFogComponent& Fog, bool bDistanceFog)
{
	const float Strength = AdminFog->GetStrength();
	const FLinearColor Color = AdminFog->GetFogColor() * CVarAdminFogBrightness.GetValueOnGameThread();
	// The haze closes in evenly when its density grows slowly first.
	const float BaseDensity = Fog.FogDensity;
	const float Density = FMath::Lerp(BaseDensity,
		FMath::Max(BaseDensity, CVarAdminFogDensity.GetValueOnGameThread()), Strength * Strength);
	Fog.SetFogDensity(Density);
	// The colour follows the share of the haze that is the mode's, so it never builds up in the weather's grey first.
	const float ColorShare = FMath::Lerp(Density > 0.0f ? 1.0f - BaseDensity / Density : 0.0f, 1.0f, Strength);
	Fog.SetStartDistance(FMath::Lerp(Fog.StartDistance, 300.0f, Strength));
	Fog.SetFogMaxOpacity(FMath::Lerp(Fog.FogMaxOpacity, 0.94f, Strength));
	Fog.SetFogHeightFalloff(FMath::Lerp(Fog.FogHeightFalloff, 0.02f, Strength));
	Fog.SetFogInscatteringColor(FMath::Lerp(Fog.FogInscatteringLuminance, Color, ColorShare));
	Fog.SetSkyAtmosphereAmbientContributionColorScale(
		FMath::Lerp(Fog.SkyAtmosphereAmbientContributionColorScale, FLinearColor::Black, ColorShare));
	// The sun and sky light scatter in the volumetric part, so its albedo carries the colour there.
	Fog.SetVolumetricFogAlbedo(FMath::Lerp(
		Fog.VolumetricFogAlbedo.ReinterpretAsLinear(), AdminFog->GetFogColor(), ColorShare).ToFColorSRGB());
	// The sky takes the fog too, as in retail.
	Fog.SetFogCutoffDistance(0.0f);
	if (bDistanceFog)
	{
		// The clouds' grey horizon mist gives way to the fog's own colour.
		CloudFieldState.HorizonMistStrength *= 1.0f - Strength;
	}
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

static void RunWeatherStatus(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWeatherDomain* Weather = Bridge ? Bridge->GetDomain<UAcWeatherDomain>() : nullptr;
	if (!Weather || !Bridge->IsBridgeConnected())
	{
		Output.Log(TEXT("AC_WEATHER connected=0 valid=0 settled=0"));
		return;
	}
	Output.Logf(TEXT("AC_WEATHER connected=1 valid=%d settled=%d epoch=%u residual=%.3f samples=%u ")
		TEXT("terrain=%u climate=%d snow_climate=%d snowfall=%.2f rain=%.2f meadow=%.2f"),
		Weather->IsWeatherFrameValid() ? 1 : 0, Weather->IsTransitionSettled() ? 1 : 0,
		Weather->GetWeatherEpoch(), Weather->GetTransitionResidual(), Weather->GetTransitionSamples(),
		Weather->GetPlayerTerrainType(), static_cast<int32>(Weather->GetTerrainClimate()),
		Weather->IsPlayerRegionSnowClimate() ? 1 : 0, Weather->GetSnowfallRate(),
		Weather->GetSurfaceRainIntensity(), Weather->GetMeadowActivity());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcWeatherStatusCommand(
	TEXT("ac.weather.Status"),
	TEXT("Report whether the rendered sky, fog and lighting have reached the current weather (AC_WEATHER settled=1)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunWeatherStatus));

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAutumnMistTest, "Mattekar.Seasons.Autumn.MorningMist",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAutumnMistTest::RunTest(const FString&)
{
	const float Dawn = MorningMistDensity(0.258f, 1.0f, 0.35f, 0.0f);
	TestTrue(TEXT("A clear morning carries mist"), Dawn > 0.0f);
	TestEqual(TEXT("Default clears the layer"), MorningMistDensity(0.258f, 0.0f, 0.0f, 0.0f), 0.0f);
	TestEqual(TEXT("Follows the season blend"), MorningMistDensity(0.258f, 0.5f, 0.35f, 0.0f), Dawn * 0.5f);
	const float Later = MorningMistDensity(0.31f, 1.0f, 0.35f, 0.0f);
	TestTrue(TEXT("Mist thins as the sun rises"), Later > 0.0f && Later < Dawn);
	TestEqual(TEXT("No second peak at dusk"), MorningMistDensity(0.87f, 1.0f, 0.0f, 0.0f), 0.0f);
	TestEqual(TEXT("Wind disperses it"), MorningMistDensity(0.258f, 1.0f, 0.8f, 0.0f), 0.0f);
	TestEqual(TEXT("Rain takes over"), MorningMistDensity(0.258f, 1.0f, 0.0f, 0.6f), 0.0f);

	const auto Shore = [](FVector2D Point, float& OutHeight)
	{
		OutHeight = 2800.0f;
		return Point.X >= 0.0;
	};
	const TOptional<FVector> Bank = FindMistSource(FVector(-500, 0, 3100), Shore);
	TestTrue(TEXT("Nearest water anchors the layer"), Bank && *Bank == FVector(0, 0, 2800));
	TestFalse(TEXT("Dry inland"), FindMistSource(FVector(-8500, 0, 3100), Shore).IsSet());
	TestFalse(TEXT("Higher lakes cannot flood a valley"), FindMistSource(FVector(0, 0, 500), Shore).IsSet());
	return true;
}
#endif
