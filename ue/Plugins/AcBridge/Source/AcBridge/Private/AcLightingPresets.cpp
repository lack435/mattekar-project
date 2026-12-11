#include "AcLightingPresets.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace AcLightingPresets
{
	static constexpr FRow Float(const TCHAR* Name, float Min, float Max, float Delta)
	{
		return FRow{Name, ERowKind::Float, Min, Max, Delta};
	}

	static constexpr FRow Check(const TCHAR* Name)
	{
		return FRow{Name, ERowKind::Check, 0.0f, 1.0f, 1.0f};
	}

	// Exposure (AcSceneExposure; docs/auto-exposure.md) and the grade. The surface meter may
	// brighten a dark view by the range and darken a bright one by the darken cap.
	static const FRow ExposureRows[] = {
		Float(TEXT("ac.ExposureEV"), -12.0f, 15.0f, 0.05f),
		Float(TEXT("ac.BloomIntensity"), 0.0f, 2.0f, 0.01f),
		Float(TEXT("ac.AutoExposureBias"), -4.0f, 4.0f, 0.05f),
		Float(TEXT("ac.AutoExposureRangeEV"), 0.0f, 4.0f, 0.05f),
		Float(TEXT("ac.AutoExposureDarkenEV"), 0.0f, 4.0f, 0.05f),
		Float(TEXT("ac.BuildingAutoExposureRangeEV"), -1.0f, 4.0f, 0.05f),
		Float(TEXT("ac.AutoExposureNightOffsetEV"), -4.0f, 4.0f, 0.05f),
		Float(TEXT("ac.AutoExposureDaylightBoostEV"), 0.0f, 2.0f, 0.05f),
		Float(TEXT("ac.AutoExposureSpeedUp"), 0.1f, 10.0f, 0.05f),
		Float(TEXT("ac.AutoExposureSpeedDown"), 0.1f, 10.0f, 0.05f),
		Float(TEXT("ac.ColorSaturation"), 0.0f, 2.0f, 0.01f),
		Float(TEXT("ac.WorldFilmToe"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.WorldFilmHuePreserve"), 0.0f, 1.0f, 0.05f),
	};

	// Ambience: the night bloom anchor (AcLightingController::UpdateSceneExposure) and the night
	// glow gain its halos come from (AcLightingController::GetGlowGain), the volumetric
	// god rays (AcLightingControllerLightShafts) and the follow camera's depth of
	// field (AcDepthOfField; the player's Depth of field setting gates it).
	static const FRow AmbienceRows[] = {
		Float(TEXT("ac.BloomIntensityNight"), -1.0f, 32.0f, 0.05f),
		Float(TEXT("ac.BloomThresholdNight"), -1.0f, 8.0f, 0.05f),
		Float(TEXT("ac.GlowGainNight"), 1.0f, 16.0f, 0.05f),
		Float(TEXT("ac.GodRayScatter"), 0.0f, 8.0f, 0.05f),
		Float(TEXT("ac.GodRayAtmosphereScatter"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.SunRays"), 0.0f, 4.0f, 0.01f),
		Float(TEXT("ac.SunRayThreshold"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.SunRayLength"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.SunRaySource"), 0.01f, 1.5f, 0.01f),
		Float(TEXT("ac.SunRayContrast"), 0.25f, 4.0f, 0.05f),
		Float(TEXT("ac.weather.FogForwardScatter"), 0.0f, 0.9f, 0.01f),
		Check(TEXT("ac.DepthOfField")),
		Float(TEXT("ac.DofBlurRadius"), -1.0f, 16.0f, 0.1f),
		Float(TEXT("ac.DofBlurKm"), -1.0f, 10.0f, 0.05f),
		Float(TEXT("ac.DofFstop"), 0.5f, 22.0f, 0.1f),
		Float(TEXT("ac.DofCinematicFstop"), 0.5f, 22.0f, 0.1f),
	};

	// The geometry sun, the flat ambient and the visual sky. The sky character rides the client's
	// game clock on periods of 22 min to 2 h, so the test overrides below walk it instead.
	static const FRow SunSkyRows[] = {
		Float(TEXT("ac.SunLux"), 0.0f, 1000.0f, 1.0f),
		Float(TEXT("ac.WorldAmbientScale"), 0.0f, 64.0f, 0.1f),
		// Outside dungeons, how much of the traced ambient each Remastered receiver takes (1 = as traced).
		Float(TEXT("ac.RemasteredWorldAmbientScale"), 0.0f, 2.0f, 0.01f),
		Float(TEXT("ac.RemasteredPropWorldAmbientScale"), -1.0f, 2.0f, 0.01f),
		Float(TEXT("ac.RemasteredWorldAmbientScaleNight"), -1.0f, 2.0f, 0.01f),
		Float(TEXT("ac.RemasteredPropWorldAmbientScaleNight"), -1.0f, 2.0f, 0.01f),
		Float(TEXT("ac.CharacterWorldAmbientScale"), 0.0f, 2.0f, 0.01f),
		Float(TEXT("ac.SkyDayScale"), 0.05f, 1.0f, 0.01f),
		Float(TEXT("ac.SkyRigAtmosphereLux"), 0.0f, 5000.0f, 10.0f),
		Float(TEXT("ac.AerialPerspectiveScale"), 0.0f, 1.0f, 0.01f),
		Check(TEXT("ac.Clouds")),
		Float(TEXT("ac.CloudCoverage"), -1.0f, 1.0f, 0.01f),
		Float(TEXT("ac.weather.SkyDriftAmplitude"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.weather.SkyTypeAmount"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.LumenSkylightLeak"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.LumenSkylightLeakBlendSeconds"), 0.0f, 10.0f, 0.05f),
		Float(TEXT("ac.LumenDiffuseBoost"), 1.0f, 4.0f, 0.05f),
	};

	// The night half of the day/night blends, moonlight, and the moon discs
	// (AcLightingControllerMoons; -1 on a boost or tri-state is the rendition default).
	static const FRow NightMoonRows[] = {
		Float(TEXT("ac.SunScaleNight"), 0.0f, 0.5f, 0.005f),
		Float(TEXT("ac.NightBlendFromElevation"), 0.0f, 1.0f, 1.0f),
		Float(TEXT("ac.NightBlendDayElevationDeg"), 0.0f, 45.0f, 0.5f),
		Float(TEXT("ac.NightBlendNightElevationDeg"), 0.0f, 45.0f, 0.5f),
		Float(TEXT("ac.ExposureEVNight"), -12.0f, 15.0f, 0.05f),
		Float(TEXT("ac.WorldAmbientScaleNight"), 0.0f, 64.0f, 0.1f),
		Float(TEXT("ac.SkyNightFloor"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.SkyNightElevationDeg"), 0.0f, 90.0f, 0.5f),
		Float(TEXT("ac.LumenSkylightLeakNight"), -1.0f, 1.0f, 0.01f),
		Float(TEXT("ac.NightCharacterAmbient"), 0.0f, 60.0f, 0.5f),
		Float(TEXT("ac.NightGrassBrightness"), 0.0f, 2.0f, 0.01f),
		Float(TEXT("ac.NightShadowGamma"), 0.25f, 4.0f, 0.01f),
		Float(TEXT("ac.NightShadowMax"), 0.005f, 0.5f, 0.005f),
		Float(TEXT("ac.NightLocalExposureShadowScale"), 0.1f, 1.0f, 0.01f),
		Float(TEXT("ac.NightCloudLuminanceScale"), 0.0f, 16.0f, 0.05f),
		Float(TEXT("ac.MoonLux"), 0.0f, 1000.0f, 1.0f),
		Float(TEXT("ac.MoonSecondaryScale"), 0.0f, 2.0f, 0.01f),
		Float(TEXT("ac.MoonPhaseLightFloor"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.MoonLightMinElevationDeg"), 0.0f, 89.0f, 0.5f),
		Check(TEXT("ac.MoonLightFromMoons")),
		Float(TEXT("ac.MoonLightBlendSeconds"), 0.0f, 20.0f, 0.1f),
		Float(TEXT("ac.MoonSpecularScale"), 0.0f, 1.0f, 0.01f),
		Check(TEXT("ac.Moons")),
		Float(TEXT("ac.MoonLitDisc"), -1.0f, 1.0f, 1.0f),
		Float(TEXT("ac.MoonAuthoredArt"), -1.0f, 1.0f, 1.0f),
		Float(TEXT("ac.MoonEmissiveBoost"), 0.0f, 200.0f, 1.0f),
		Float(TEXT("ac.MoonGlowBoost"), -1.0f, 200.0f, 0.5f),
		Float(TEXT("ac.MoonHaloBoost"), -1.0f, 50.0f, 0.1f),
		Float(TEXT("ac.MoonHaloScale"), 1.0f, 10.0f, 0.05f),
		Float(TEXT("ac.MoonAtmosphereBoost"), -1.0f, 100.0f, 0.5f),
		Float(TEXT("ac.MoonLitAtmosphere"), -1.0f, 4.0f, 0.05f),
		Float(TEXT("ac.MoonTerminatorSoftness"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.MoonEarthshine"), 0.0f, 1.0f, 0.005f),
		Float(TEXT("ac.MoonDiscRadius"), 0.5f, 1.2f, 0.005f),
		Float(TEXT("ac.MoonReliefStrength"), 0.0f, 20.0f, 0.1f),
		Float(TEXT("ac.MoonSizeScale"), 0.1f, 4.0f, 0.01f),
		Float(TEXT("ac.MoonAzimuthDeg"), -180.0f, 180.0f, 0.5f),
		Float(TEXT("ac.MoonElevationDeg"), -90.0f, 90.0f, 0.5f),
		Float(TEXT("ac.MoonSkyDistanceCm"), 2000000.0f, 50000000.0f, 100000.0f),
		Float(TEXT("ac.SunDiscNightScale"), 0.0f, 1.0f, 0.01f),
		Check(TEXT("ac.MoonStorm")),
		Float(TEXT("ac.MoonStormSpinCoreSec"), 0.0f, 1200.0f, 5.0f),
		Float(TEXT("ac.MoonStormSpinOuterSec"), 0.0f, 3600.0f, 10.0f),
		Float(TEXT("ac.MoonStormSpinFalloff"), 0.02f, 1.0f, 0.01f),
		Float(TEXT("ac.MoonStormPeriodSec"), 1.0f, 300.0f, 1.0f),
		Float(TEXT("ac.MoonStormDriftAmplitude"), 0.0f, 0.3f, 0.005f),
		Float(TEXT("ac.MoonStormDriftSec"), 1.0f, 1200.0f, 5.0f),
	};

	// The player's Bright night mode (AcNightMode, #1961): each value stands in for the night
	// control it names while Bright is in effect. ac.NightMode 1 / 0 shows Bright / Moody whatever
	// the Graphics setting; tune Moody on the controls themselves above.
	static const FRow NightBrightRows[] = {
		Float(TEXT("ac.NightMode"), -1.0f, 1.0f, 1.0f),
		Float(TEXT("ac.NightBright.AutoExposureNightOffsetEV"), -4.0f, 4.0f, 0.05f),
		Float(TEXT("ac.NightBright.WorldAmbientScaleNight"), 0.0f, 64.0f, 0.1f),
		Float(TEXT("ac.NightBright.MoonLux"), 0.0f, 400.0f, 1.0f),
		Float(TEXT("ac.NightBright.LumenSkylightLeakNight"), -1.0f, 1.0f, 0.01f),
		Float(TEXT("ac.NightBright.NightGrassBrightness"), 0.0f, 2.0f, 0.01f),
		Float(TEXT("ac.NightBright.NightCharacterAmbient"), 0.0f, 60.0f, 0.5f),
		Float(TEXT("ac.NightBright.weather.NightFogDensity"), 0.0f, 0.1f, 0.001f),
		Float(TEXT("ac.NightBright.weather.NightMistBrightness"), 0.0f, 4.0f, 0.01f),
		Float(TEXT("ac.NightBright.NightShadowGamma"), 0.25f, 4.0f, 0.01f),
		Float(TEXT("ac.NightBright.NightShadowMax"), 0.005f, 0.5f, 0.005f),
		Float(TEXT("ac.NightBright.NightLocalExposureShadowScale"), 0.1f, 1.0f, 0.01f),
	};

	// Fog (AcWeatherDomain::ApplyFog; docs/weather.md "Fog"): the weather layer is the client's fog
	// floored by rain and cover; the haze layer blends its day and night anchors by the clock.
	static const FRow FogRows[] = {
		Float(TEXT("ac.weather.FogDensityScale"), 0.0f, 8.0f, 0.05f),
		Float(TEXT("ac.weather.RainFogDensity"), 0.0f, 0.1f, 0.001f),
		Float(TEXT("ac.weather.OvercastFogDensity"), 0.0f, 0.1f, 0.001f),
		Float(TEXT("ac.weather.WeatherFogBrightness"), 0.0f, 4.0f, 0.01f),
		Float(TEXT("ac.weather.FogHeightFalloff"), 0.001f, 2.0f, 0.005f),
		Float(TEXT("ac.weather.DayFogDensity"), 0.0f, 0.1f, 0.001f),
		Float(TEXT("ac.weather.DayFogStartM"), 0.0f, 2000.0f, 10.0f),
		Float(TEXT("ac.weather.DayFogBrightness"), 0.0f, 4.0f, 0.01f),
		Float(TEXT("ac.weather.NightFogDensity"), 0.0f, 0.1f, 0.001f),
		Float(TEXT("ac.weather.NightFogStartM"), 0.0f, 2000.0f, 10.0f),
		Float(TEXT("ac.weather.NightMistBrightness"), 0.0f, 4.0f, 0.01f),
		Float(TEXT("ac.weather.NightMistTintR"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.weather.NightMistTintG"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.weather.NightMistTintB"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.weather.HazeHeightFalloff"), 0.001f, 2.0f, 0.005f),
		Check(TEXT("ac.weather.FogFollowPlayer")),
		Float(TEXT("ac.weather.FogHeightOffsetM"), -500.0f, 500.0f, 1.0f),
		Float(TEXT("ac.weather.TransitionSeconds"), 0.1f, 60.0f, 0.1f),
		Float(TEXT("ac.weather.NightFogAlbedo"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.weather.CloudShadowOnSun"), 0.0f, 1.5f, 0.01f),
		Float(TEXT("ac.weather.CloudShadowOnMoon"), 0.0f, 1.5f, 0.01f),
		Float(TEXT("ac.weather.ExposureScale"), 0.0f, 4.0f, 0.05f),
		Float(TEXT("ac.weather.ExposureScaleNight"), 0.0f, 4.0f, 0.05f),
		Float(TEXT("ac.weather.GradeScale"), 0.0f, 2.0f, 0.05f),
		Float(TEXT("ac.weather.GradeScaleNight"), 0.0f, 2.0f, 0.05f),
	};

	// Stars and the Remastered night sky (AcSkyStars / AcRemasteredSky).
	static const FRow StarRows[] = {
		Check(TEXT("ac.Stars")),
		Float(TEXT("ac.StarEmissiveBoost"), 0.0f, 200.0f, 1.0f),
		Float(TEXT("ac.SkyStarBrightness"), 0.0f, 200.0f, 0.5f),
		Float(TEXT("ac.SkyStarRadiusPixels"), 0.5f, 6.0f, 0.05f),
		Float(TEXT("ac.SkyStarContrast"), 0.2f, 1.0f, 0.01f),
		Float(TEXT("ac.SkyTwinkle"), 0.0f, 3.0f, 0.05f),
		Float(TEXT("ac.SkyDustBrightness"), 0.0f, 100.0f, 0.5f),
		Float(TEXT("ac.SkyRotationOffsetTurns"), -1.0f, 1.0f, 0.005f),
		Check(TEXT("ac.SkyMeteors")),
		Float(TEXT("ac.SkyMeteorMeanSeconds"), 1.0f, 600.0f, 1.0f),
		Float(TEXT("ac.SkyFireballChance"), 0.0f, 1.0f, 0.01f),
	};

	// Per-setup point, directional and spot lights, and building interiors: room geometry and
	// the characters and objects standing in it.
	static const FRow LightInteriorRows[] = {
		Float(TEXT("ac.LightIntensityScale"), 0.0f, 8.0f, 0.05f),
		Float(TEXT("ac.LightRadiusScale"), 0.0f, 4.0f, 0.05f),
		Float(TEXT("ac.LightFalloffExponent"), 0.0f, 8.0f, 0.05f),
		Float(TEXT("ac.LightSourceRadius"), 0.0f, 1000.0f, 5.0f),
		Float(TEXT("ac.LightSourceRadiusInterior"), -1.0f, 1000.0f, 5.0f),
		Float(TEXT("ac.InteriorCellAmbient"), 0.0f, 60.0f, 0.5f),
		Float(TEXT("ac.InteriorObjectAmbient"), -1.0f, 60.0f, 0.5f),
		Float(TEXT("ac.LumenSkylightLeakBuilding"), -1.0f, 1.0f, 0.01f),
	};

	// Dungeon-only overrides (-1 follows the global value).
	static const FRow DungeonRows[] = {
		Float(TEXT("ac.DungeonAmbientScale"), -1.0f, 128.0f, 0.1f),
		Float(TEXT("ac.RemasteredDungeonAmbientScale"), -1.0f, 128.0f, 0.1f),
		Float(TEXT("ac.RemasteredPropDungeonAmbientScale"), -1.0f, 128.0f, 0.1f),
		Float(TEXT("ac.CharacterDungeonAmbientScale"), -1.0f, 128.0f, 0.1f),
		Float(TEXT("ac.DungeonLightIntensityScale"), -1.0f, 16.0f, 0.05f),
		Float(TEXT("ac.DungeonLightRadiusScale"), -1.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonLightRadiusMaxM"), -1.0f, 40.0f, 0.5f),
		Float(TEXT("ac.DungeonLightSourceRadius"), -1.0f, 1000.0f, 5.0f),
		Float(TEXT("ac.DungeonLightFalloffExponent"), -1.0f, 8.0f, 0.05f),
		Float(TEXT("ac.DungeonRetailLightLevel"), -1.0f, 4000.0f, 10.0f),
		// The stand-in lights for retail's glow sprites (UAcGlowCardLightComponent): fixed lumens of
		// their own, outside the ac.DungeonLight* rows above.
		Float(TEXT("ac.GlowCards.Light"), 0.0f, 4.0f, 0.05f),
		Float(TEXT("ac.GlowCards.Reach"), 0.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonLumenDiffuseBoost"), -1.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonAutoExposureBias"), -4.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonAutoExposureRangeEV"), -1.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonAutoExposureDarkenEV"), -99.0f, 4.0f, 0.05f),
		Float(TEXT("ac.RetailDungeonExposureBias"), -4.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonFilmToe"), 0.0f, 1.0f, 0.01f),
		Float(TEXT("ac.DungeonFilmHuePreserve"), 0.0f, 1.0f, 0.05f),
		Float(TEXT("ac.DungeonFlameLightDepth"), 1.0f, 8.0f, 0.1f),
		Float(TEXT("ac.DungeonShadowGamma"), 0.25f, 4.0f, 0.01f),
		Float(TEXT("ac.DungeonShadowMax"), 0.005f, 0.5f, 0.005f),
		Float(TEXT("ac.DungeonLocalExposureShadowScale"), 0.1f, 1.0f, 0.01f),
		Float(TEXT("ac.DungeonViewerLightIntensity"), 0.0f, 2000.0f, 10.0f),
		Float(TEXT("ac.DungeonViewerLightRadiusM"), 1.0f, 40.0f, 0.5f),
		Float(TEXT("ac.DungeonViewerLightFalloff"), 0.25f, 8.0f, 0.05f),
		Float(TEXT("ac.DungeonViewerLightHeightCm"), 0.0f, 600.0f, 10.0f),
		Float(TEXT("ac.DungeonViewerLightSourceRadius"), 0.0f, 200.0f, 5.0f),
		Check(TEXT("ac.DungeonViewerLightCastShadows")),
	};

	// The player's Bright dungeon mode (AcDungeonMode, #7753): each value stands in for the dungeon
	// control it names while Bright is in effect. ac.DungeonMode 1 / 0 shows Bright / Moody whatever
	// the Graphics setting; tune Moody on the controls themselves above.
	static const FRow DungeonBrightRows[] = {
		Float(TEXT("ac.DungeonMode"), -1.0f, 1.0f, 1.0f),
		Float(TEXT("ac.DungeonBright.DungeonAutoExposureBias"), -4.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonBright.DungeonAutoExposureRangeEV"), -1.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonBright.DungeonAutoExposureDarkenEV"), -99.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonBright.DungeonAmbientScale"), -1.0f, 128.0f, 0.5f),
		Float(TEXT("ac.DungeonBright.RemasteredDungeonAmbientScale"), -1.0f, 128.0f, 0.5f),
		Float(TEXT("ac.DungeonBright.RemasteredPropDungeonAmbientScale"), -1.0f, 128.0f, 0.5f),
		Float(TEXT("ac.DungeonBright.CharacterDungeonAmbientScale"), -1.0f, 128.0f, 0.5f),
		Float(TEXT("ac.DungeonBright.DungeonLumenDiffuseBoost"), -1.0f, 4.0f, 0.05f),
		Float(TEXT("ac.DungeonBright.DungeonLightIntensityScale"), -1.0f, 16.0f, 0.05f),
		Float(TEXT("ac.DungeonBright.DungeonLightFalloffExponent"), -1.0f, 8.0f, 0.05f),
		Float(TEXT("ac.DungeonBright.DungeonRetailLightLevel"), -1.0f, 4000.0f, 10.0f),
		Float(TEXT("ac.DungeonBright.DungeonShadowGamma"), 0.25f, 4.0f, 0.01f),
		Float(TEXT("ac.DungeonBright.DungeonShadowMax"), 0.005f, 0.5f, 0.005f),
		Float(TEXT("ac.DungeonBright.DungeonLocalExposureShadowScale"), 0.1f, 1.0f, 0.01f),
		Float(TEXT("ac.DungeonBright.DungeonViewerLightIntensity"), 0.0f, 2000.0f, 10.0f),
		Float(TEXT("ac.DungeonBright.DungeonViewerLightRadiusM"), 1.0f, 40.0f, 0.5f),
		Float(TEXT("ac.DungeonBright.DungeonViewerLightFalloff"), 0.25f, 8.0f, 0.05f),
	};

	// Calibration aids: the sky character forces. The menu hands both back to the clock on close.
	static const FRow TestOverrideRows[] = {
		Float(TEXT("ac.weather.ForceSkyDrift"), -1.0f, 1.0f, 0.01f),
		Float(TEXT("ac.weather.ForceSkyCharacter"), 0.0f, 1.0f, 0.01f),
	};

	static const FSection SectionTable[] = {
		{TEXT("Exposure"), ExposureRows, ESectionExtra::None},
		{TEXT("Bloom, god rays and depth of field"), AmbienceRows, ESectionExtra::None},
		{TEXT("Sun, sky and ambient"), SunSkyRows, ESectionExtra::None},
		{TEXT("Night and moons"), NightMoonRows, ESectionExtra::None},
		{TEXT("Night mode: Bright"), NightBrightRows, ESectionExtra::None},
		{TEXT("Fog and weather"), FogRows, ESectionExtra::None},
		{TEXT("Stars"), StarRows, ESectionExtra::MeteorButtons},
		{TEXT("Lights and interiors"), LightInteriorRows, ESectionExtra::None},
		{TEXT("Dungeons"), DungeonRows, ESectionExtra::None},
		{TEXT("Dungeon mode: Bright"), DungeonBrightRows, ESectionExtra::None},
		{TEXT("Test overrides (never saved by default)"), TestOverrideRows, ESectionExtra::CloudSweep},
	};

	TConstArrayView<FSection> Sections()
	{
		return SectionTable;
	}

	TArray<FString> RowNames()
	{
		TArray<FString> Names;
		for (const FSection& Section : SectionTable)
		{
			for (const FRow& Row : Section.Rows)
			{
				Names.Add(Row.Name);
			}
		}
		return Names;
	}

	bool IsTestOverride(const FString& Name)
	{
		return Name.StartsWith(TEXT("ac.weather.Force"), ESearchCase::IgnoreCase);
	}

	bool IsChanged(const IConsoleVariable& Variable)
	{
		return (Variable.GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	}

	void FBaselines::Observe(TConstArrayView<FString> Names)
	{
		for (const FString& Name : Names)
		{
			if (const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name))
			{
				if (!IsChanged(*Variable))
				{
					Values.Add(Name, Variable->GetString());
				}
			}
		}
	}

	FString FBaselines::Get(const FString& Name) const
	{
		if (const FString* Observed = Values.Find(Name))
		{
			return *Observed;
		}
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name);
		return Variable ? Variable->GetDefaultValue() : FString();
	}

	FString Format(TConstArrayView<FString> Names, const FBaselines& Baselines, bool bIncludeTestOverrides)
	{
		FString Text;
		for (const FString& Name : Names)
		{
			const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name);
			if (!Variable || !IsChanged(*Variable) || (!bIncludeTestOverrides && IsTestOverride(Name)))
			{
				continue;
			}
			Text += FString::Printf(TEXT("%s %s ; default %s\n"), *Name, *Variable->GetString(), *Baselines.Get(Name));
		}
		return Text;
	}

	FParsed Parse(const FString& Text, TConstArrayView<FString> KnownNames)
	{
		FParsed Parsed;
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines);
		for (FString Line : Lines)
		{
			int32 Comment = INDEX_NONE;
			if (Line.FindChar(TEXT(';'), Comment))
			{
				Line.LeftInline(Comment);
			}
			Line.ReplaceCharInline(TEXT('\t'), TEXT(' '));
			Line.TrimStartAndEndInline();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#")) || Line.StartsWith(TEXT("//")))
			{
				continue;
			}
			FString Name, Value;
			if (!Line.Split(TEXT(" "), &Name, &Value))
			{
				++Parsed.Malformed;
				continue;
			}
			// The console's own display form, `name = "value"      LastSetBy: Console`, reads the
			// same as a preset line: drop the '=', unquote, and keep the value alone.
			Value.TrimStartAndEndInline();
			Value.RemoveFromStart(TEXT("="));
			Value.TrimStartInline();
			if (Value.StartsWith(TEXT("\"")))
			{
				int32 Close = INDEX_NONE;
				Value = Value.Mid(1);
				Value = Value.FindChar(TEXT('"'), Close) ? Value.Left(Close) : FString();
			}
			else
			{
				int32 Space = INDEX_NONE;
				if (Value.FindChar(TEXT(' '), Space))
				{
					Value.LeftInline(Space);
				}
			}
			if (Value.IsEmpty())
			{
				++Parsed.Malformed;
				continue;
			}
			const FString* Known = KnownNames.FindByPredicate(
				[&Name](const FString& Candidate) { return Candidate.Equals(Name, ESearchCase::IgnoreCase); });
			if (!Known)
			{
				Parsed.Unknown.Add(Name);
				continue;
			}
			Parsed.Values.Emplace(*Known, Value);
		}
		return Parsed;
	}

	void Reset(IConsoleVariable& Variable)
	{
		// The priority history keeps what set it before the console; unsetting the console's
		// layer puts that back and runs the cvar's callbacks, as a typed change would.
		Variable.Unset(ECVF_SetByConsole);
	}

	int32 ResetAll(TConstArrayView<FString> Names, bool bIncludeTestOverrides)
	{
		int32 Count = 0;
		for (const FString& Name : Names)
		{
			IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name);
			if (Variable && IsChanged(*Variable) && (bIncludeTestOverrides || !IsTestOverride(Name)))
			{
				Reset(*Variable);
				++Count;
			}
		}
		return Count;
	}

	int32 Apply(const FParsed& Preset, TConstArrayView<FString> Names)
	{
		// A preset is the whole look: what it does not list goes back to its baseline first.
		ResetAll(Names, false);
		int32 Count = 0;
		for (const TPair<FString, FString>& Entry : Preset.Values)
		{
			if (IsTestOverride(Entry.Key))
			{
				continue;
			}
			if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Entry.Key))
			{
				Variable->Set(*Entry.Value, ECVF_SetByConsole);
				++Count;
			}
		}
		return Count;
	}

	FString PresetDirectory()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("LightingTuning")));
	}

	FString SafePresetName(const FString& Name)
	{
		FString Safe;
		for (const TCHAR Character : Name)
		{
			if (FChar::IsAlnum(Character) || Character == TEXT('-') || Character == TEXT('_') || Character == TEXT(' '))
			{
				Safe.AppendChar(Character);
			}
		}
		Safe.TrimStartAndEndInline();
		return Safe;
	}

	TArray<FString> ListPresets(const FString& Directory)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*.txt")), true, false);
		TArray<FString> Names;
		for (const FString& File : Files)
		{
			Names.Add(FPaths::GetBaseFilename(File));
		}
		Names.Sort();
		return Names;
	}

	bool SavePreset(const FString& Directory, const FString& Name, const FString& Text)
	{
		const FString Safe = SafePresetName(Name);
		if (Safe.IsEmpty())
		{
			return false;
		}
		IFileManager::Get().MakeDirectory(*Directory, true);
		return FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Directory, Safe + TEXT(".txt")),
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	bool LoadPreset(const FString& Directory, const FString& Name, FString& OutText)
	{
		const FString Safe = SafePresetName(Name);
		return !Safe.IsEmpty() && FFileHelper::LoadFileToString(OutText, *FPaths::Combine(Directory, Safe + TEXT(".txt")));
	}
}
