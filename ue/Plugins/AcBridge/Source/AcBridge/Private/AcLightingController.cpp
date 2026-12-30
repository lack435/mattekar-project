// ============================================================================
// World lighting (ADR 0010 extraction; protocol v33+)
// Sun/sky/atmosphere rig: cache (or spawn, on the packaged empty map) the suns, sky
// lights and sky atmosphere; drive live day/night from the client's lighting channel;
// switch to Lumen's skylight-leaking path indoors (AC dungeons show no outdoor world);
// and re-apply the ac.SkyRig* calibration CVars live so tuning never needs a PIE restart.
// The per-setup interior POINT lights (torches/candles) stay with the object mirror.
// The one-time rig setup lives in AcLightingControllerSetup.cpp; the moons and the night-light
// slots they drive in AcLightingControllerMoons.cpp.
// ============================================================================

#include "AcLightingController.h"
#include "AcWinterFestiveDomain.h"
#include "AcSeasonDomain.h"
#include "AcSeasonAssets.h"
#include "AcCameraCVars.h"                 // ac.ExposureEV / ac.BloomIntensity (camera domain)
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSceneVeil.h"
#include "AcDungeonMode.h"
#include "AcMegaLightsPolicy.h"
#include "AcNightMode.h"
#include "AcRetailLight.h"
#include "AcSceneExposure.h"
#include "MattekarPlayerSettings.h"
#include "AcLightingControllerRigShared.h"   // rig constants + knobs shared with the setup and moon files
#include "AcLightingControllerMoonShared.h"  // moon cvars shared with the moon rig (#1437, #1468)
#include "AcBridgeSubsystem.h"
#include "AcCinematicCameraDomain.h"
#include "AcFrameContext.h"
#include "AcTeleportGate.h"
#include "AcWeatherDomain.h"
#include "AcWorldStreamer.h"
#include "AcPrefabLightService.h"
#include "AcSkyStars.h"
#include "AcWinterAurora.h"
#include "AcRemasteredSky.h"                // FAcSkyMoonGlare
#include "AcAssetLibrary.h"
#include "Util/AcLightingMath.h"

#include "Engine/World.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PointLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/SkyAtmosphereComponent.h"   // ASkyAtmosphere (packaged empty-map rig)
#include "HAL/IConsoleManager.h"

#include "AcBridgeLog.h"

// Rig knobs defined here and shared through AcLightingControllerRigShared.h with the one-time
// rig setup (AcLightingControllerSetup.cpp) and the moon night-light slots
// (AcLightingControllerMoons.cpp).
namespace AcLightingRig
{
	// Spawned daylight rig (packaged empty map; SetupAcLighting) -- visual-tuned like the interior
	// rig, so expose the sky-scatter brightness. Applied at rig spawn and re-applied live
	// on change each tick (UpdateSkyRigCVars), so calibration never needs a PIE restart:
	//   ac.SkyRigAtmosphereLux  the atmosphere-only sun driving sky scatter (lights NO geometry)
	// Re-calibrated with the protocol-v33 flat ambient transfer on 2026-07-18. The old
	// 80-lux geometry sun and 1000-lux atmosphere were compensating for missing ambient:
	// once AC's term reaches every hemisphere they overexpose midday. The 40/200/24 rig
	// matches the canonical Holtburg mean luma at midday, dusk and night without clipping.
	TAutoConsoleVariable<float> CVarSkyRigAtmosphereLux(TEXT("ac.SkyRigAtmosphereLux"), 250.0f,
		TEXT("Spawned-rig atmosphere sun brightness (lux); drives sky scatter only. Scaled by day/night."));
}

namespace
{
	constexpr float AcInteriorSkylightLeak = 1.0f;
	// Outdoor Lumen ambient floor (issue #1009 remaster). With a strong directional sun, surfaces
	// Lumen's surface cache cannot cover -- oblique/elevated envcell faces, and every skeletal mesh
	// (characters have no cards) -- receive no skylight through Lumen and read pure BLACK on their
	// shadowed side. Leak a fraction of the already weather/time-scaled flat-ambient SkyLight onto
	// every surface as a floor, so shadowed / uncovered faces read dark-but-not-black WITHOUT
	// flattening the directional contrast (the sun still shapes the lit side). Because the leaked
	// SkyLight is driven from AC's ambient color * ac.WorldAmbientScale * weather, the floor tracks
	// time-of-day and weather automatically. Lumen-only (the raster diagnostic ignores it).
	// Indoors keeps its own full authored-ambient leak (AcInteriorSkylightLeak); this cvar is the
	// OUTDOOR value only. Default 0.8 = the shipped remaster day anchor (ADR 0041 s5).
	TAutoConsoleVariable<float> CVarLumenSkylightLeakOutdoor(TEXT("ac.LumenSkylightLeak"), 0.8f,
		TEXT("Outdoor fraction (0..1) of the flat-ambient SkyLight that leaks onto all surfaces as a\n")
		TEXT("Lumen ambient floor. 0 = off (shadowed/uncovered faces can go pure black under a strong\n")
		TEXT("sun); 0.8 (default, the remaster day anchor) lifts them to a readable dark without\n")
		TEXT("flattening contrast. Lumen-only. Indoors uses its own full leak, not this value."));
	// Building interiors (the player inside a SeenOutside EnvCell -- shop, basement, tavern)
	// get their own leak value: the OUTDOOR leak above rides the day-bright world ambient, so
	// a closed windowless interior brightened at noon and dimmed at night (s5 midday finding)
	// even after the per-cell glow decoupled the geometry. A small constant here keeps only a
	// faint floor for occupants; the ac.InteriorCellAmbient glow owns the room's fill.
	// Holtburg VSM tuning uses 0.2 with stronger bounce and lower lamp intensity.
	// Higher values can flatten skin under the near-white daytime ambient.
	// -1 = follow the outdoor value.
	TAutoConsoleVariable<float> CVarLumenSkylightLeakBuilding(
		TEXT("ac.LumenSkylightLeakBuilding"), 0.2f,
		TEXT("Lumen skylight-leak fraction while the player is in a BUILDING interior\n")
		TEXT("(SeenOutside EnvCell; dungeons keep their own full indoor leak). 0.2 (default)\n")
		TEXT("keeps interiors from riding the day cycle; -1 = follow ac.LumenSkylightLeak."));
	// The building/outdoor leak is global and keyed on the player's cell, so a snap at the door
	// darkened or brightened the whole view at once. Ramp it; dungeons still switch at the portal.
	TAutoConsoleVariable<float> CVarLumenSkylightLeakBlendSeconds(TEXT("ac.LumenSkylightLeakBlendSeconds"),
		1.5f, TEXT("Seconds for a full 0..1 swing of the building/outdoor skylight leak (0 snaps)."));
	// Global scene saturation grade. 1.0 is the neutral identity grade. It was 0.85 (issue #1009)
	// to mute grass that read neon, but a global grade also muted every bright emissive (portals,
	// flames, the life stone) and the grass has since been tinted at its source (biome species
	// tints), so desaturate an over-saturated surface at its own material, not here. Applied on
	// the always-on unbound InteriorAmbientVolume and composed into the weather grade.
	TAutoConsoleVariable<float> CVarColorSaturation(TEXT("ac.ColorSaturation"), 1.0f,
		TEXT("Global post-process color saturation (1 = neutral, the default; below 1 desaturates\n")
		TEXT("the whole scene). Applied via the scene post-process."));
	// Lumen bounce boost (issue #1009 s5 interior finding). A single-lantern interior read
	// harsh-direct-plus-black-shadow: one physical bounce off AC's dim albedo dies immediately,
	// and the per-light IndirectLightingIntensity / post-process IndirectLightingIntensity knobs
	// are both ignored by Lumen (live-verified at 16x: zero pixel change). LumenDiffuseColorBoost
	// raises the albedo Lumen uses for GI ONLY, so every bounce carries more energy and fill
	// compounds down corridors -- spatially correct "more light bouncing", while direct lighting
	// and visible materials stay untouched. 2.5 (Holtburg VSM tuning) makes
	// single-lantern interiors read bounced instead of harsh+black; 1 = engine-neutral.
	TAutoConsoleVariable<float> CVarLumenDiffuseBoost(TEXT("ac.LumenDiffuseBoost"), 2.5f,
		TEXT("Lumen GI diffuse color boost (2.5 default makes single-lantern interiors read\n")
		TEXT("bounced instead of harsh+black; 1 = neutral; the engine clamps to [1..4]).\n")
		TEXT("Lumen-only."));
	// Day/night sky level: the client's sun-vector LENGTH (SunScale, 0..1) is its day/night
	// intensity. Drive the visual atmosphere from it so the sky
	// dims toward dusk and goes dark at night. Without this the atmosphere sun stays at full
	// lux and -- following the moon overhead at night -- lit a bright daytime sky, so Mattekar
	// night was brighter than day. The normalized day blend is squared before the night
	// floor so the physical atmosphere rolls off like AC's display-referred sky box.
	//   ac.SkyDayScale    sun-scale treated as "full day" (>= this => full sky brightness)
	//   ac.SkyNightFloor  minimum sky factor at night (keeps a faint moonlit sky, not pure void)
	TAutoConsoleVariable<float> CVarSkyDayScale(TEXT("ac.SkyDayScale"), 0.5f,
		TEXT("Client sun-scale mapped to full sky brightness; lower sun scales the sky rig down."));
}

namespace AcLightingRig
{
	// AC's sky box remains colored and cloud-lit after the physical sun reaches the horizon.
	// UE's atmosphere instead becomes black there. Preserve AC's live sun azimuth, but blend
	// the atmosphere-only light up to this elevation at night so the authored ambient palette
	// remains visible in the sky and volumetric clouds. Geometry continues to use the exact
	// client direction above; this affects only the channel-excluded visual-sky light.
	TAutoConsoleVariable<float> CVarSkyNightElevationDeg(TEXT("ac.SkyNightElevationDeg"), 25.0f,
		TEXT("Minimum atmosphere-only light elevation at full night (degrees). With ac.MoonLux on\n")
		TEXT("this is the night direction only while no AC moon is above the horizon; otherwise\n")
		TEXT("the night lights point at the visible moon(s) (ac.MoonLightFromMoons)."));
}

namespace
{
	// Geometry moonlight (issue #1009 s5). AC's night "sun" is the composed client vector at the
	// horizon with near-zero scale, so night geometry has no directional term at all: outside towns
	// there are no shadows and no form. Blend a cool geometry moon in as the client sun scale falls,
	// pointed at the dominant visible AC moon (#1468; ac.MoonLightFromMoons), or along the SAME
	// night-elevated azimuth the visual sky light uses when no moon is up. The moon-shadow
	// rebase (ac.SunScaleNight) made this lever honest -- the old 6 was riding ~54 lux of
	// residual sun that now fades out; the night A/B (moonshadow_02/03/05 frames) picked 150
	// as the value where buildings and characters cast readable shadows under the fixed
	// 25 deg night light. 70 (#1468 night pass): the light now sits at the visible moon's
	// elevation (Alb'arel at authored night; measured 35.7 deg in #1476, estimated ~40 at the
	// time), which lands the same lux ~1.4x harder on
	// flat ground, and a second moon adds its own light on top; 70 keeps readable shadows while
	// the lanterns stay the brightest thing in frame (day-for-night grade; deliberately
	// gameplay-friendly). 97 (#1476): the moon light is now normalised by elevation
	// (AcLightingMath::MoonElevationScale -- sin(ac.SkyNightElevationDeg) / sin(moon)), so this
	// value means the flat-ground level AT THE 25 deg REFERENCE at any moon height instead of
	// drifting as the moons rise and set. Alb'arel is at 35.7 deg at the authored-night phase
	// (0.0625, measured from the published arc), so 97 x sin(25) is the same ~41 lux of
	// flat-ground irradiance the 70 @ 35.7 deg night pass signed off: the validated night is
	// unchanged at its tuning point and now holds through the night. 0 = off (night stays
	// ambient-only; no moon mode).
	TAutoConsoleVariable<float> CVarMoonLux(TEXT("ac.MoonLux"), 60.0f,
		TEXT("Geometry moonlight (lux) blended in as the client sun scale falls toward night\n")
		TEXT("(60 default, the tuned night anchor; 0 = off), normalised by elevation so it is\n")
		TEXT("the flat-ground level a light at ac.SkyNightElevationDeg would give, whatever the\n")
		TEXT("moon's height. When on, the geometry sun points at the dominant visible AC moon\n")
		TEXT("(ac.MoonLightFromMoons), else the sky rig's night-elevated direction, moon-tinted."));
	// The client's sun-vector length never falls below this at authored night (~0.215 measured
	// at phase 0.0625), so a plain 1-DayBlend moon blend topped out around 0.57 and the residual
	// ac.SunLux * SunScale term (~54 lux at the remaster's 250) drowned the moon: MoonLux 6 -> 30
	// barely moved the frame. Treat this scale as FULL night so the sun term fades all the way
	// out and ac.MoonLux honestly owns the night directional (intensity AND color). Only read
	// while ac.MoonLux > 0.
	TAutoConsoleVariable<float> CVarSunScaleNight(TEXT("ac.SunScaleNight"), 0.215f,
		TEXT("Client sun-scale treated as full night: the night blend ramps 0..1 between\n")
		TEXT("ac.SkyDayScale and this value. Drives the moon takeover (the residual sun term\n")
		TEXT("fades out, leaving ac.MoonLux as the whole night directional) and the *Night\n")
		TEXT("anchor blends (ac.ExposureEVNight / ac.WorldAmbientScaleNight /\n")
		TEXT("ac.LumenSkylightLeakNight)."));
	// The client authors the sun vector's LENGTH per weather group: at phase 0.0625 it is 0.216 under
	// rain or cloud and 0.296 under a clear sky, and through a clear night it runs 0.25 to 0.40. Read
	// as the night blend, a clear night was 0.4 to 0.9 "night" and took a share of every day anchor
	// (#5352). The sun's ELEVATION is the same in every group (0.9 deg all night, rising from phase
	// 0.19, set by 0.97), so it gives one night for all weather; rain is then the weather overlay's.
	TAutoConsoleVariable<int32> CVarNightBlendFromElevation(TEXT("ac.NightBlendFromElevation"), 1,
		TEXT("1 = the night blend follows the client sun's elevation (the same in every weather); 0 = it\n")
		TEXT("follows the sun vector's length between ac.SkyDayScale and ac.SunScaleNight, which the\n")
		TEXT("client authors per weather group."));
	TAutoConsoleVariable<float> CVarNightBlendDayElevationDeg(TEXT("ac.NightBlendDayElevationDeg"), 12.0f,
		TEXT("Sun elevation (degrees) at and above which the night blend is 0 (ac.NightBlendFromElevation)."));
	TAutoConsoleVariable<float> CVarNightBlendNightElevationDeg(TEXT("ac.NightBlendNightElevationDeg"), 1.5f,
		TEXT("Sun elevation (degrees) at and below which the night blend is 1 (ac.NightBlendFromElevation)."));
	// Night-anchor counterparts (issue #1009 s5): the remaster's validated night look lived in
	// throwaway session cvars (EV -6.2 / ambient 32 / leak 0.65) that nothing persisted; the
	// #1468 night pass (moon-driven lights) re-anchored the ambient at 16 so the shadow side
	// stays dark against the placed lanterns. Each
	// day-anchor cvar blends toward its *Night value by the rebased night blend above, so both
	// signed-off anchors ship and dusk falls out of the interpolation instead of needing its
	// own hand-set values. The defaults ARE the signed-off night anchor; the sentinels (999 /
	// -1) mean follow the day value (no day/night ramp) and stay available for A/B probes.
	// The blend applies indoors too: the night anchors were validated as GLOBAL session values,
	// and the interior glow/light exposure compensation (GetGlowExposureCompensation) reads the
	// blended EV so interiors stay day/night-constant by construction. The one exception is the
	// dungeon flat ambient, which ac.DungeonAmbientScale takes off the ambient anchor below.
	TAutoConsoleVariable<float> CVarExposureEVNight(TEXT("ac.ExposureEVNight"), -5.8f,
		TEXT("Manual exposure EV at the authored-night anchor; ac.ExposureEV blends toward it by\n")
		TEXT("the night blend. -5.8 default; 999 = follow ac.ExposureEV (no day/night ramp)."));
	TAutoConsoleVariable<float> CVarLumenSkylightLeakNight(TEXT("ac.LumenSkylightLeakNight"), 0.65f,
		TEXT("Outdoor ac.LumenSkylightLeak at the authored-night anchor; blended by the night\n")
		TEXT("blend. 0.65 default; -1 = follow ac.LumenSkylightLeak. Lumen-only, outdoor leak only\n")
		TEXT("(the dungeon and building leaks are day/night-constant by design)."));
	// Night bloom anchors (#2970). The day value (ac.BloomIntensity, declared by the camera domain
	// and owned by UAcBridgeSettings) is held low so a bright noon does not haze over. Physically
	// based bloom adds a blurred copy of the whole frame, so at night a stronger one mostly veils
	// the dark surround evenly and leaves small lights (a lamp flame) only a thin fringe. The night
	// bloom is therefore thresholded: only pixels above the threshold bloom, which the glow gain
	// below lifts the night lights over. Before that gain the lights sat barely above the scene and
	// a threshold cut them out entirely (#2969). AcSceneExposure::NightBloom hands the physically
	// based day bloom over to the thresholded night one. Intensity 10 with threshold 1 and gain 2
	// was chosen by eye at Holtburg: the lamps halo without the lanterns blowing out.
	TAutoConsoleVariable<float> CVarBloomIntensityNight(TEXT("ac.BloomIntensityNight"), 10.0f,
		TEXT("Bloom intensity at the authored-night anchor (thresholded while\n")
		TEXT("ac.BloomThresholdNight >= 0). -1 = follow ac.BloomIntensity."));
	TAutoConsoleVariable<float> CVarBloomThresholdNight(TEXT("ac.BloomThresholdNight"), 1.0f,
		TEXT("Bloom threshold at night: only pixels above it bloom, so lights halo without a veil.\n")
		TEXT("-1 = physically based at night too (ac.BloomIntensity blends to the night intensity)."));
	// Night glow headroom (#2970). A halo needs a source well above its surroundings; under the
	// fixed exposure the night lights sat barely above the scene. The glow sources (additive
	// particles, light-owning fixture housings, the authored lanterns, the Life Stone, and through
	// MPC_AcLighting the authored lamp, torch, candle and chandelier flames, #2998) multiply
	// their emission by this gain: 1 by day and this value at the authored-night anchor, so the
	// day look is untouched while the night lights rise over the bloom threshold. Above about 2
	// the authored lanterns blow out, and 6 washed the portal swirl into a flat pink sheet.
	TAutoConsoleVariable<float> CVarGlowGainNight(TEXT("ac.GlowGainNight"), 2.0f,
		TEXT("Emission gain on the glow sources (additive particles, fixture housings, authored\n")
		TEXT("lanterns, the Life Stone, the authored flames) at the authored-night anchor, blended\n")
		TEXT("from 1 by the night blend. 1 = off."));
	// Night shadow readability grade: lifts crushed under-canopy shadows at night without
	// brightening open moonlight or lifting the black floor (0 stays pure black), blended by
	// GAcNightBlend outdoors only (building interiors, dungeons and daytime stay at 1.0).
	TAutoConsoleVariable<float> CVarNightShadowGamma(TEXT("ac.NightShadowGamma"), 1.08f,
		TEXT("Shadow-only gamma (ColorGammaShadows) at full night outdoors (0.25..4, 1.08 default,\n")
		TEXT("1 = neutral). Values above 1 bend crushed shadows upward via pow(x, 1/gamma)."));
	TAutoConsoleVariable<float> CVarNightShadowMax(TEXT("ac.NightShadowMax"), 0.04f,
		TEXT("Linear post-exposure luma ceiling (ColorCorrectionShadowsMax) where the night shadow\n")
		TEXT("gamma fades to 0 (0.005..1, 0.04 default). Keeps open moonlight and sky untouched."));
	TAutoConsoleVariable<float> CVarNightLocalExposureShadowScale(TEXT("ac.NightLocalExposureShadowScale"), 0.80f,
		TEXT("LocalExposureShadowContrastScale at full night outdoors (0.1..1, 0.80 default, 1 = off).\n")
		TEXT("Lower lifts deep shade locally while preserving bark and shadow micro-contrast."));
	// Dungeon shadow readability grade (#7753): neutral in Moody (1.0 / 0.09 / 1.0), lifted in
	// Bright so dark lit dungeons (like Mei) open up their shadowed walls and corners without
	// blowing out highlights or uniform ambient-only rooms.
	TAutoConsoleVariable<float> CVarDungeonShadowGamma(TEXT("ac.DungeonShadowGamma"), 1.0f,
		TEXT("Shadow-only gamma (ColorGammaShadows) inside dungeons (0.25..4, 1.0 default = neutral).\n")
		TEXT("Values above 1 bend crushed shadows upward via pow(x, 1/gamma)."));
	TAutoConsoleVariable<float> CVarDungeonShadowMax(TEXT("ac.DungeonShadowMax"), 0.09f,
		TEXT("Linear post-exposure luma ceiling (ColorCorrectionShadowsMax) where the dungeon shadow\n")
		TEXT("gamma fades to 0 (0.005..1, 0.09 default). Keeps midtones and highlights untouched."));
	TAutoConsoleVariable<float> CVarDungeonLocalExposureShadowScale(TEXT("ac.DungeonLocalExposureShadowScale"), 1.0f,
		TEXT("LocalExposureShadowContrastScale inside dungeons (0.1..1, 1.0 default = off).\n")
		TEXT("Lower lifts dark walls and corners locally around bright lights without washing out flat rooms."));
	// Player-centered dungeon fill light (#7753): mirrors retail's viewer light (re/offsets/d3d-lights.md,
	// 2 m above the character) with shadow casting so nearby walls and floors read clearly while letting
	// the far distance stay dark and atmospheric. Moody uses a subtle pool; Bright widens and strengthens it.
	TAutoConsoleVariable<float> CVarDungeonViewerLightIntensity(TEXT("ac.DungeonViewerLightIntensity"), 100.0f,
		TEXT("Exposure-compensated unitless intensity of the player-centered dungeon viewer light (0 = off,\n")
		TEXT("100 Moody default). Bright mode strengthens it so nearby surfaces brighten while distance stays dark."));
	TAutoConsoleVariable<float> CVarDungeonViewerLightRadiusM(TEXT("ac.DungeonViewerLightRadiusM"), 13.0f,
		TEXT("Attenuation radius in metres of the player-centered dungeon viewer light (13 m Moody default)."));
	TAutoConsoleVariable<float> CVarDungeonViewerLightFalloff(TEXT("ac.DungeonViewerLightFalloff"), 2.4f,
		TEXT("Non-inverse-square falloff exponent of the player-centered dungeon viewer light (2.4 Moody default).\n")
		TEXT("Higher tightens the foreground pool and deepens the distant drop-off."));
	TAutoConsoleVariable<float> CVarDungeonViewerLightHeightCm(TEXT("ac.DungeonViewerLightHeightCm"), 200.0f,
		TEXT("Height in centimetres above the player's UE location for the dungeon viewer light (200 cm = 2 m)."));
	TAutoConsoleVariable<float> CVarDungeonViewerLightSourceRadius(TEXT("ac.DungeonViewerLightSourceRadius"), 40.0f,
		TEXT("Source radius in centimetres for the dungeon viewer light (40 cm softens near shadows)."));
	TAutoConsoleVariable<int32> CVarDungeonViewerLightCastShadows(TEXT("ac.DungeonViewerLightCastShadows"), 1,
		TEXT("Whether the player-centered dungeon viewer light casts shadows (1 default, preserves pillar/doorway depth)."));
	// Published by UpdateAcSun each tick; 0 (pure day anchor) until live client lighting flows.
	float GAcNightBlend = 0.0f;
	// Normalized authored sun height, before the night rig raises it to light gameplay.
	float GAcSunHeight = 0.0f;
	// The weather overlay's exposure offset (storm darkening + the lightning flash pulse),
	// published by ApplyWeatherOverlay for the follow camera. It MUST reach the screen through
	// the camera's manual EV: the old path wrote AutoExposureBias on the weather post-process
	// VOLUME, which the camera's own per-frame bOverride_AutoExposureBias always clobbered --
	// the storm/flash exposure never rendered, under any profile (weather checklist 3a/3b).
	float GAcWeatherExposureOffsetEV = 0.0f;
	// The dungeon room's exposure profile as the meter applies it (#3356), eased each in-world tick;
	// the follow camera's arrival pulse composes the same value.
	AcSceneExposure::FRoomOffset GAcRoomExposure;
	// Published by UpdateAcLighting each in-world tick (the overworld-suppressed state).
	bool GAcPlayerInDungeon = false;
	// Dungeon counterpart of ac.LumenDiffuseBoost (the global is shared with building
	// interiors and the outdoors). -1 = follow the global.
	TAutoConsoleVariable<float> CVarDungeonLumenDiffuseBoost(TEXT("ac.DungeonLumenDiffuseBoost"), 2.0f,
		TEXT("ac.LumenDiffuseBoost while the player is in a dungeon (the engine clamps to\n")
		TEXT("[1..4]). 2 default; -1 = follow ac.LumenDiffuseBoost. Lumen-only."));
	// Atmosphere haze: the SkyAtmosphere's aerial perspective (distance scattering) washes out the
	// horizon + sky/cloud contrast at AC's world scale. Scale its view-distance so distant terrain and
	// clouds keep contrast (1 = engine default = most haze; lower pushes the haze farther out).
	TAutoConsoleVariable<float> CVarAerialPerspectiveScale(TEXT("ac.AerialPerspectiveScale"), 0.3f,
		TEXT("SkyAtmosphere aerial-perspective view-distance scale (lower = less distance haze)."));
}

float UAcLightingController::GetNightBlend()
{
	return GAcNightBlend;
}

float UAcLightingController::GetSunHeight()
{
	return GAcSunHeight;
}

float UAcLightingController::GetWeatherExposureOffsetEV()
{
	return GAcWeatherExposureOffsetEV;
}

float UAcLightingController::GetRoomExposureRangeEV()
{
	return GAcRoomExposure.RangeEV;
}

float UAcLightingController::GetRoomExposureBiasEV()
{
	return GAcRoomExposure.BiasEV;
}

float UAcLightingController::GetTimeOfDayExposureOffsetEV()
{
	return AcSceneExposure::TimeOfDayBias(GAcSunHeight, GAcNightBlend);
}

bool UAcLightingController::IsPlayerInDungeon()
{
	return GAcPlayerInDungeon;
}

float UAcLightingController::GetGlowGain()
{
	const float NightGain = CVarGlowGainNight.GetValueOnGameThread();
	// Non-positive or non-finite means off, never a blackout.
	if (!FMath::IsFinite(NightGain) || NightGain <= 0.0f)
	{
		return 1.0f;
	}
	return FMath::Lerp(1.0f, FMath::Min(NightGain, 64.0f), GAcNightBlend);
}

float UAcLightingController::GetEffectiveExposureEV()
{
	// ac.ExposureEV is declared by the camera domain.
	const float DayEV = AcCameraCVars::ExposureEV();
	const float NightEV = CVarExposureEVNight.GetValueOnGameThread();
	// Any implausible or non-finite night anchor means "follow the day value" (999 sentinel).
	if (!FMath::IsFinite(NightEV) || NightEV > 100.0f)
	{
		return DayEV;
	}
	return FMath::Lerp(DayEV, NightEV, GAcNightBlend);
}

// The exposure the interior glow and light values were calibrated at: the remaster night anchor
// as it stood when they were signed off (the s5 session's EV -6.2). Manual exposure renders the
// same emissive 2-3x hotter at the brighter day EV (s5 midday finding: lanterns blinding at
// noon), so GetGlowExposureCompensation scales by the live exposure and the on-screen glow stays
// constant across the day cycle; "lanterns read dimmer by day" then comes free from the brighter
// surround. Retuning this moves every compensated glow and light together.
static constexpr float GlowCompensationReferenceEV = -6.2f;

float UAcLightingController::GetGlowExposureCompensation()
{
	// Read the BLENDED exposure (day anchor toward ac.ExposureEVNight by the night blend), never
	// the raw cvar: compensating against the raw value would let the day/night EV ramp
	// re-introduce the glow swing this exists to cancel.
	return FMath::Exp2(GlowCompensationReferenceEV - GetEffectiveExposureEV());
}

void UAcLightingController::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// The published blend is file-static, so a fresh world must not inherit the previous
	// PIE session's night: consumers (camera exposure, glow compensation) can read it
	// before the first UpdateAcSun publishes a live value.
	GAcNightBlend = 0.0f;
	GAcSunHeight = 0.0f;
	GAcWeatherExposureOffsetEV = 0.0f;
	GAcPlayerInDungeon = false;
	WorldCollection = nullptr;
	bWorldCollectionResolved = false;
	PublishNightBlend(0.0f);
	AppliedNightMode.Reset();
	AppliedBrightValues.Reset();
	AppliedDungeonMode.Reset();
	AppliedDungeonBrightValues.Reset();
	OutdoorShadowGradeWeight = -1.0f;
	Stars = NewObject<UAcSkyStars>(this);
}

void UAcLightingController::Deinitialize()
{
	ResetDungeonAmbient();
	// No actor teardown: the subsystem's Deinitialize never reaped the lighting rig
	// pre-extraction -- the cached lights belong to the map, and the spawned ones are
	// transient (RF_Transient), dying with the world itself.
	// Match Initialize: never let a dead world's night blend leak into the next one.
	GAcNightBlend = 0.0f;
	PublishNightBlend(0.0f);
	GAcSunHeight = 0.0f;
	GAcWeatherExposureOffsetEV = 0.0f;
	GAcPlayerInDungeon = false;
	WorldCollection = nullptr;
	bWorldCollectionResolved = false;
	Subsystem = nullptr;
	WeatherPostProcessVolume = nullptr;
	ExposureGradeVolume = nullptr;
	SunRaysMaterial = nullptr;
	CloudShadowMID = nullptr;
	bCloudShadowMaterialMissing = false;
	bCloudShadowAttached = false;
	LastAppliedCloudShadowFadeCm = -1.0f;
	SeasonGradeVolume = nullptr;
	SeasonGradeMaterial = nullptr;
	DungeonViewerLight = nullptr;
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
	AcSceneExposure::ApplyEffectBlindMeter(*this, EAcExposureZone::Surface);
}

void UAcLightingController::OnBridgeLost()
{
	// Weather clears its published overlay first because it is registered before us.
	// Restore the last client-authored baseline immediately; TickDomain intentionally
	// does not run world-lighting updates while the bridge is out of world.
	const FAcWeatherLightingOverlay ClearOverlay;
	ApplyWeatherOverlay(ClearOverlay, false);
	// TickDomain stops updating the scene grade while out of world, so re-apply the now-cleared
	// (weather-free) baseline to the exposure volume once here. Otherwise an F8 spectator during a
	// disconnect/relogin stall would keep the last storm/lightning exposure until the world streams
	// back in. Guards for a null volume (never spawned if we lost the bridge before first in-world).
	UpdateSceneExposure();
	RestoreSunBaseline();
	RestoreWorldAmbient();
	LastSkyFactor = -1.0f;
	OutdoorShadowGradeWeight = -1.0f;
	// TickDomain early-outs out of world, so UpdateAcMoons' own hide path never runs on a
	// bridge loss / logout / char-select. Hide the sprites here so stale moons do not linger,
	// and switch the second-moon lights off (the primary keeps its restored baseline above).
	// The night-light slots snap on the next outdoor tick: a relogin must not crossfade in
	// from wherever the moons were when the bridge dropped (#1477).
	HideAcMoons();
	if (Stars)
	{
		Stars->Hide();
	}
	// The sun rays too: their weight is only updated in-world, so it would keep the last frame's.
	SetSunRaysEnabled(false);
	ApplySeasonGrade(0.0f);
	GAcNightBlend = 0.0f;
	PublishNightBlend(0.0f);
	HideDungeonViewerLight();
	AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
	bNightLightsSnap = true;
	if (SecondMoonAtmosphereSun)
	{
		if (ULightComponent* Light = SecondMoonAtmosphereSun->GetLightComponent())
		{
			Light->SetIntensity(0.0f);
			if (UDirectionalLightComponent* D = Cast<UDirectionalLightComponent>(Light))
			{
				if (!D->CloudScatteredLuminanceScale.Equals(FLinearColor::Black, 0.001f))
				{
					D->CloudScatteredLuminanceScale = FLinearColor::Black;
					D->MarkRenderStateDirty();
				}
			}
		}
	}
}

void UAcLightingController::OnWorldPresentationHibernated()
{
	OnBridgeLost();
	MoonAuthoredAlbedo.Reset();
	MoonAuthoredSurface.Reset();
	MoonAuthoredStorm.Reset();
	MoonAuthoredResolved.Reset();
	MoonAuthoredApplied.Reset();
	MoonStormApplied.Reset();
	MoonTextured.Reset();
	MoonGlowTextured.Reset();
}

// Whether the picture is inside a building (#4256): the player's cell, unless a cinematic path or the
// free camera drives the view, which is then classified by the cell holding the camera. A dungeon
// suppresses the overworld, so no camera there looks out at a street; it stays the player's.
static bool IsViewInBuildingCell(const FAcFrameContextV2& Ctx, const UAcWorldStreamer* Streamer,
	const UAcCinematicCameraDomain* Cinematic)
{
	const FWorldPresentationContextV1& World = Ctx.WorldPresentation();
	if (World.bSuppressOverworld)
	{
		return false;
	}
	FAcCinematicPose Pose;
	if (Streamer && Cinematic && Cinematic->GetViewPose(Pose))
	{
		return Streamer->IsInBuildingCell(Pose.Location);
	}
	return World.bInEnvCell;
}

void UAcLightingController::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// The player's night mode (#1961) and dungeon mode (#7753) are presets over their cvars,
	// applied when they change (a Settings preview or Apply, ac.NightMode / ac.DungeonMode, or a
	// Bright tuning cvar); before the in-world gate, so they are in place on arrival.
	const UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	AcNightMode::Update(AcNightMode::EffectiveMode(PlayerSettings->GetNightMode()),
		AppliedNightMode, AppliedBrightValues);
	AcDungeonMode::Update(AcDungeonMode::EffectiveMode(PlayerSettings->GetDungeonMode()),
		AppliedDungeonMode, AppliedDungeonBrightValues);
	// World-mirroring domain: pre-extraction every lighting call sat after the out-of-world
	// gate (SetupAcLighting immediately after it; the per-tick updates further down the
	// in-world path), so lighting never ran on the stall / char-select ticks.
	if (!Ctx.bInWorld)
	{
		// No room's exposure outlives the world it was in.
		GAcRoomExposure = AcSceneExposure::FRoomOffset();
		AcSceneExposure::ApplyEffectBlindMeter(*this, EAcExposureZone::Surface);
		HideDungeonViewerLight();
		AcMegaLightsPolicy::ApplyDungeonLocalShadows(false);
		return;
	}
	// Match AC's dim lighting once the world is up (the placeholder map's daylight is far too bright).
	if (!bLightingConfigured)
	{
		SetupAcLighting();
		bLightingConfigured = true;
	}
	const UAcWeatherDomain* Weather = Subsystem ? Subsystem->GetDomain<UAcWeatherDomain>() : nullptr;
	const FAcWeatherLightingOverlay ClearOverlay;
	const FAcWeatherLightingOverlay& WeatherOverlay = Weather ? Weather->GetLightingOverlay() : ClearOverlay;
	// Building-interior state for the leak split (see CVarLumenSkylightLeakBuilding) and the
	// meter's headroom: in an EnvCell the overworld does not suppress -- a shop/basement whose door
	// still shows outside. It is the VIEW's: a cinematic or free camera off the player is classified
	// by the cell it stands in (#4256), so a shot outside of a player indoors meters as outdoors.
	const UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	bLightingViewInBuildingCell = IsViewInBuildingCell(Ctx, Streamer,
		Subsystem ? Subsystem->GetDomain<UAcCinematicCameraDomain>() : nullptr);
	// The building interior's extra metering headroom (#3098), ramped so leaving never pops.
	BuildingExposureLiftEV = AcSceneExposure::StepBuildingLift(BuildingExposureLiftEV, bLightingViewInBuildingCell, Dt);
	OutdoorShadowGradeWeight = AcSceneExposure::StepOutdoorShadowGradeWeight(OutdoorShadowGradeWeight,
		Ctx.WorldPresentation().bSuppressOverworld ? EAcExposureZone::Dungeon : EAcExposureZone::Surface,
		bLightingViewInBuildingCell, Dt, CVarLumenSkylightLeakBlendSeconds.GetValueOnGameThread());
	// The exposure profile of the dungeon room the player stands in (#3356), from the slot table's
	// room copies (the streamer ticks before this domain); none in any other cell.
	FAcRoomExposure RoomProfile;
	const UAcPrefabLightService* PrefabLights = Streamer ? Streamer->GetPrefabLightService() : nullptr;
	if (!PrefabLights || !PrefabLights->FindRoomExposure(Ctx.WorldPresentation().PlayerCellId, RoomProfile))
	{
		RoomProfile = FAcRoomExposure();
	}
	const bool bRetailDungeon = Ctx.WorldPresentation().bSuppressOverworld && AcRetailLight::IsRoomLightingOn();
	GAcRoomExposure = AcSceneExposure::StepRoomExposure(GAcRoomExposure, Ctx.WorldPresentation().bSuppressOverworld
		? EAcExposureZone::Dungeon : EAcExposureZone::Surface, RoomProfile.RangeEV, RoomProfile.BiasEV, Dt,
		bRetailDungeon ? AcSceneExposure::RetailDungeonBiasEV() : 0.0f);
	// Spell effects stay out of the dungeon meter (#7653).
	AcSceneExposure::ApplyEffectBlindMeter(*this, Ctx.WorldPresentation().bSuppressOverworld
		? EAcExposureZone::Dungeon : EAcExposureZone::Surface);
	UpdateAcLighting(Ctx.WorldPresentation().bSuppressOverworld); // kill the sun + fill the interior indoors; restore outdoors (edge-triggered)
	// High and Medium keep soft 4/2 local shadows in towns, buildings and outdoors (#9847),
	// falling back to hard local shadows only in dungeons that do not run MegaLights (#3816).
	const bool bInDungeon = Ctx.WorldPresentation().bSuppressOverworld && !Ctx.bCharacterScene;
	AcMegaLightsPolicy::SyncDungeonLocalShadows(bInDungeon);
	const UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
	const UAcTeleportGate* Gate = Subsystem ? Subsystem->GetTeleportGate() : nullptr;
	AcMegaLightsPolicy::PreparePipelines(bInDungeon,
		Ctx.bCharacterScene ? !Scene || !Scene->IsPlaceInView() : Gate && Gate->IsCoveringOrStartingHold(Ctx));
	UpdateDungeonViewerLight(Ctx, Ctx.WorldPresentation().bSuppressOverworld);
	UpdateAcMoons(Ctx, Ctx.WorldPresentation().bSuppressOverworld); // draw Auberean's two moons (#1437); publishes the dominant moon for UpdateAcSun (#1468)
	UpdateStars(Ctx);           // the retail star layer behind them (#1832)
	const bool bSuppressOverworld = Ctx.WorldPresentation().bSuppressOverworld;
	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	// Surface building interiors (cellars, shops, taverns: bLightingViewInBuildingCell) keep Default's lighting
	// and grade, easing smoothly across doorways on the same OutdoorShadowGradeWeight ramp as night shadows (#8265).
	const FAcSeasonLightingOverlay SeasonOverlay = Season && !bSuppressOverworld
		? (Ctx.bCharacterScene ? Season->GetCharacterSceneLighting()
			: Season->GetLightingOverlay(Weather ? Weather->GetSurfaceRainIntensity() : 0.0f,
				Ctx.Frame->header.lighting.sun_direction.z)).Scaled(OutdoorShadowGradeWeight)
		: FAcSeasonLightingOverlay{};
	float ClearAfternoonWeight = 0.0f;
	const AcSky& Sky = Ctx.Frame->sky;
	if (!bSuppressOverworld && !Ctx.bCharacterScene && Season && Weather && Season->GetInputs().bRemasteredWorldArt &&
		!Season->GetInputs().bOriginalView && (Sky.flags & AC_SKY_DAY_FRACTION_VALID) != 0)
	{
		// Off and calendar Summer both use Default. Only one season has weight at a time.
		const float DefaultWeight = 1.0f - Season->GetWinterWeight() -
			Season->GetSpringWeight() - Season->GetAutumnWeight();
		ClearAfternoonWeight = DefaultWeight * OutdoorShadowGradeWeight *
			AcLightingMath::ClearAfternoon(Sky.day_fraction, Weather->GetCloudCoverage());
	}
	if ((Sky.flags & AC_SKY_DAY_FRACTION_VALID) != 0)
	{
		// Another place on the character screens, or a held time of day: the whole sky jumps, and the light
		// on the ground stands with it at once instead of fading over (#10291).
		if (LastSkyDayFraction >= 0.0f && AcLightingMath::HasClockJumped(LastSkyDayFraction, Sky.day_fraction))
		{
			GroundLight.bValid = false;
		}
		LastSkyDayFraction = Sky.day_fraction;
	}
	UpdateAcSun(Ctx.Frame->header.lighting, bSuppressOverworld, WeatherOverlay, SeasonOverlay, ClearAfternoonWeight, Dt);
	ApplyWeatherOverlay(WeatherOverlay, bSuppressOverworld);
	ApplySeasonGrade(SeasonOverlay.GradeStrength);
	UpdateLightShafts();        // volumetric god rays: which of the suns UpdateAcSun just placed light the fog
	UpdateSceneExposure();      // live day/night + weather EV + bloom onto the scene-wide grade volume
	if (ExposureGradeVolume)
	{
		float& FilmToe = ExposureGradeVolume->Settings.FilmToe;
		FilmToe = AcSceneExposure::StepFilmToe(FilmToe, bRetailDungeon, Dt);
	}
	// The hue preservation is the renderer's (engine fork), set here like the toe; a console value wins.
	static IConsoleVariable* const FilmHuePreserve =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.Tonemapper.FilmHuePreserve"));
	if (FilmHuePreserve && (FilmHuePreserve->GetFlags() & ECVF_SetByMask) <= ECVF_SetByCode)
	{
		const float Current = FilmHuePreserve->GetFloat();
		const float Next = AcSceneExposure::StepFilmHuePreserve(Current, bRetailDungeon, Dt);
		if (Next != Current)
		{
			FilmHuePreserve->Set(Next, ECVF_SetByCode);
		}
	}
	PublishGlowGain();         // the night glow gain the fixed-emission flame materials read
	PublishNightBlend(GAcNightBlend); // sun-elevation night blend for spring foliage (#10169)
	UpdateSkyRigCVars(Dt);      // re-apply ac.SkyRig* to the spawned rig when those CVars change
}

void UAcLightingController::UpdateStars(const FAcFrameContextV2& Ctx)
{
	UWorld* World = GetWorld();
	if (!Stars || !World || !Ctx.Frame)
	{
		return;
	}
	// The moons this frame's UpdateAcMoons found in the sky, brightest first (#1468): the
	// Remastered sky dims the stars and the band around them (#1832).
	FAcSkyMoonGlare Moons;
	for (int32 Index = 0; Index < 2 && Index < LitMoons.Num(); ++Index)
	{
		Moons.Direction[Index] = LitMoons[Index].Dir;
		Moons.Weight[Index] = FMath::Clamp(LitMoons[Index].Score, 0.0f, 1.0f);
	}
	const FAcWinterAurora Aurora = Subsystem && !bLightingViewInBuildingCell
		? FAcWinterAurora::Resolve(Ctx, *Subsystem) : FAcWinterAurora{};
	Stars->Update(*World, Ctx.Frame->sky, Ctx.WorldPresentation().bSuppressOverworld,
		Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr, Moons, Aurora);
}

void UAcLightingController::UpdateAcLighting(bool bIndoors)
{
	// Indoors the overworld sun is invalid and can leak through wall seams. AC's flat
	// ambient remains authoritative, however: Lumen's skylight-leaking path restores that
	// already-composed SkyLight radiance without inventing directional fill lights. Local
	// setup lights still use Lumen GI and modern shadows.
	GAcPlayerInDungeon = bIndoors;
	const int8 Want = bIndoors ? 1 : 0;
	if (Want == LightingIndoors)
	{
		return;
	}
	LightingIndoors = Want;
	LastSkyFactor = -1.0f;
	LastWeatherSkylightMultiplier = -1.0f; // force a SkyLight refresh while keeping the valid baseline
	for (const TObjectPtr<ADirectionalLight>& Sun : SunLights)
	{
		if (Sun)
		{
			if (ULightComponent* Light = Sun->GetLightComponent())
			{
				Light->SetIntensity(bIndoors ? 0.0f : AcLightingRig::AcDirectionalLightLux);
			}
		}
	}
	// Spawned-rig extras (packaged empty map): no outdoor sky from inside a dungeon.
	if (AtmosphereSun)
	{
		AtmosphereSun->SetActorHiddenInGame(bIndoors);
	}
	if (SecondMoonAtmosphereSun)
	{
		SecondMoonAtmosphereSun->SetActorHiddenInGame(bIndoors);
	}
	if (SpawnedAtmosphere)
	{
		SpawnedAtmosphere->SetActorHiddenInGame(bIndoors);
	}
	const float OutdoorLeak = FMath::Clamp(CVarLumenSkylightLeakOutdoor.GetValueOnGameThread(), 0.0f, 1.0f);
	if (InteriorAmbientVolume)
	{
		InteriorAmbientVolume->Settings.LumenSkylightLeaking =
			bIndoors ? AcInteriorSkylightLeak : OutdoorLeak;
	}
	UE_LOG(LogAcLighting, Log, TEXT("AC lighting: %s (sun %s, flat ambient x1, Lumen leak %.2f)"),
		bIndoors ? TEXT("indoors") : TEXT("outdoors"), bIndoors ? TEXT("off") : TEXT("on"),
		bIndoors ? AcInteriorSkylightLeak : OutdoorLeak);
}

void UAcLightingController::HideDungeonViewerLight()
{
	if (!IsValid(DungeonViewerLight))
	{
		return;
	}
	if (UPointLightComponent* Light = DungeonViewerLight->PointLightComponent)
	{
		if (Light->Intensity != 0.0f)
		{
			Light->SetIntensity(0.0f);
		}
		if (Light->IsVisible())
		{
			Light->SetVisibility(false);
		}
	}
}

void UAcLightingController::UpdateDungeonViewerLight(const FAcFrameContextV2& Ctx, bool bIndoors)
{
	const float RawIntensity = CVarDungeonViewerLightIntensity.GetValueOnGameThread();
	const float Intensity = FMath::IsFinite(RawIntensity) ? FMath::Max(0.0f, RawIntensity) : 0.0f;
	const FWorldPresentationContextV1& WorldPresentation = Ctx.WorldPresentation();
	if (!bIndoors || Intensity <= 0.0f || !WorldPresentation.bHavePlayerPose)
	{
		HideDungeonViewerLight();
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World)
	{
		return;
	}
	if (!IsValid(DungeonViewerLight))
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		DungeonViewerLight = World->SpawnActor<APointLight>(
			APointLight::StaticClass(), FTransform::Identity, Params);
		if (DungeonViewerLight && DungeonViewerLight->PointLightComponent)
		{
			UPointLightComponent* Light = DungeonViewerLight->PointLightComponent;
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetIntensityUnits(ELightUnits::Unitless);
			Light->bUseInverseSquaredFalloff = false;
			Light->bAffectTranslucentLighting = false;
			Light->SetLightColor(FLinearColor(1.0f, 0.96f, 0.90f));
			Light->SetSpecularScale(0.35f);
		}
	}
	UPointLightComponent* Light = DungeonViewerLight ? DungeonViewerLight->PointLightComponent : nullptr;
	if (!Light)
	{
		return;
	}
	const float RawHeight = CVarDungeonViewerLightHeightCm.GetValueOnGameThread();
	const float HeightCm = FMath::IsFinite(RawHeight) ? FMath::Clamp(RawHeight, 0.0f, 600.0f) : 200.0f;
	const float RawRadiusM = CVarDungeonViewerLightRadiusM.GetValueOnGameThread();
	const float RadiusCm = (FMath::IsFinite(RawRadiusM) ? FMath::Clamp(RawRadiusM, 1.0f, 40.0f) : 15.0f) * 100.0f;
	const float RawFalloff = CVarDungeonViewerLightFalloff.GetValueOnGameThread();
	const float Falloff = FMath::IsFinite(RawFalloff) ? FMath::Clamp(RawFalloff, 0.25f, 8.0f) : 2.2f;
	const float RawSourceRadius = CVarDungeonViewerLightSourceRadius.GetValueOnGameThread();
	const float SourceRadius = FMath::IsFinite(RawSourceRadius) ? FMath::Clamp(RawSourceRadius, 0.0f, 200.0f) : 40.0f;
	const bool bCastShadows = CVarDungeonViewerLightCastShadows.GetValueOnGameThread() != 0;

	const FVector TargetLocation = WorldPresentation.PlayerUeLocation + FVector(0.0, 0.0, HeightCm);
	if (!DungeonViewerLight->GetActorLocation().Equals(TargetLocation, 0.5))
	{
		DungeonViewerLight->SetActorLocation(TargetLocation);
	}
	const float EffectiveIntensity = Intensity * GetGlowExposureCompensation();
	if (!FMath::IsNearlyEqual(Light->Intensity, EffectiveIntensity, 0.01f))
	{
		Light->SetIntensity(EffectiveIntensity);
	}
	if (!FMath::IsNearlyEqual(Light->AttenuationRadius, RadiusCm, 0.5f))
	{
		Light->SetAttenuationRadius(RadiusCm);
	}
	if (!FMath::IsNearlyEqual(Light->LightFalloffExponent, Falloff, 0.001f))
	{
		Light->SetLightFalloffExponent(Falloff);
	}
	if (!FMath::IsNearlyEqual(Light->SourceRadius, SourceRadius, 0.1f))
	{
		Light->SetSourceRadius(SourceRadius);
	}
	if (Light->CastShadows != bCastShadows)
	{
		Light->SetCastShadows(bCastShadows);
	}
	if (!Light->IsVisible())
	{
		Light->SetVisibility(true);
	}
}

void UAcLightingController::PublishGlowGain()
{
	if (!bLightingCollectionResolved)
	{
		bLightingCollectionResolved = true;
		LightingCollection = LoadObject<UMaterialParameterCollection>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/MPC_AcLighting.MPC_AcLighting"));
		if (!LightingCollection)
		{
			UE_LOG(LogAcBridge, Warning, TEXT("AC lighting: MPC_AcLighting is missing; the street-lamp, "
				"torch, candle and chandelier flames will not follow ac.GlowGainNight"));
		}
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!LightingCollection || !World)
	{
		return;
	}
	// The instance skips the render update when the value is unchanged, so a steady day or
	// night costs nothing; the dusk ramp moves it every frame.
	if (UMaterialParameterCollectionInstance* Instance = World->GetParameterCollectionInstance(LightingCollection))
	{
		static const FName GlowGainName(TEXT("GlowGain"));
		Instance->SetScalarParameterValue(GlowGainName, GetGlowGain());
		// One lighting driver for all exterior glass slots, including the runtime fallback.
		static const FName WindowGlowName(TEXT("WinterWindowGlow"));
		const UAcWinterFestiveDomain* Festive = Subsystem->GetDomain<UAcWinterFestiveDomain>();
		const float Weight = Festive ? Festive->GetWindowWeight() : 0.0f;
		Instance->SetScalarParameterValue(WindowGlowName, Weight * GetGlowExposureCompensation() * 100.0f);
	}
}

void UAcLightingController::PublishNightBlend(float Value)
{
	if (!bWorldCollectionResolved)
	{
		bWorldCollectionResolved = true;
		WorldCollection = LoadObject<UMaterialParameterCollection>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWorld.MPC_AcWorld"));
		if (!WorldCollection)
		{
			UE_LOG(LogAcBridge, Warning, TEXT("AC lighting: MPC_AcWorld is missing; NightBlend will not update"));
		}
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!WorldCollection || !World)
	{
		return;
	}
	if (UMaterialParameterCollectionInstance* Instance = World->GetParameterCollectionInstance(WorldCollection))
	{
		static const FName NightBlendName(TEXT("NightBlend"));
		Instance->SetScalarParameterValue(NightBlendName, FMath::Clamp(Value, 0.0f, 1.0f));
	}
}

void UAcLightingController::UpdateSceneExposure()
{
	if (ExposureGradeVolume == nullptr)
	{
		return;
	}
	FPostProcessSettings& PP = ExposureGradeVolume->Settings;
	// Same value the follow camera uses (day/night anchor blend + storm darkening / flash pulse),
	// so the possessed and ejected views expose identically. The follow camera adds only its
	// transient portal-arrival impulse on top of this, which is possessed-only by nature.
	const UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	const EAcExposureZone Zone = LightingIndoors == 1 ? EAcExposureZone::Dungeon : EAcExposureZone::Surface;
	AcSceneExposure::ApplyWorld(PP, PlayerSettings->GetAutoExposureEnabled(), Zone, GetEffectiveExposureEV(),
		GetWeatherExposureOffsetEV(), GetTimeOfDayExposureOffsetEV(), PlayerSettings->GetBrightnessEV(),
		BuildingExposureLiftEV, GAcRoomExposure);
	// ac.BloomIntensity (the day anchor) is declared by the camera domain.
	const AcSceneExposure::FBloom Bloom = AcSceneExposure::NightBloom(AcCameraCVars::BloomIntensity(),
		CVarBloomIntensityNight.GetValueOnGameThread(), CVarBloomThresholdNight.GetValueOnGameThread(),
		GAcNightBlend);
	PP.BloomIntensity = FMath::Max(0.0f, Bloom.Intensity);
	PP.BloomThreshold = Bloom.Threshold;
	if (Zone == EAcExposureZone::Dungeon)
	{
		AcSceneExposure::ApplyDungeonShadowGrade(PP,
			CVarDungeonShadowGamma.GetValueOnGameThread(),
			CVarDungeonShadowMax.GetValueOnGameThread(),
			CVarDungeonLocalExposureShadowScale.GetValueOnGameThread());
	}
	else
	{
		AcSceneExposure::ApplyNightShadowGrade(PP, Zone, GAcNightBlend, OutdoorShadowGradeWeight,
			CVarNightShadowGamma.GetValueOnGameThread(), CVarNightShadowMax.GetValueOnGameThread(),
			CVarNightLocalExposureShadowScale.GetValueOnGameThread());
	}
}

void UAcLightingController::UpdateSkyRigCVars(float Dt)
{
	// The spawned-rig CVars were read once at spawn, so tuning them mid-session needed a
	// PIE restart. Re-apply on change each tick (same pattern as UpdateSpawnedLights) so
	// the calibration session can drive everything live. Only touches actors WE spawned.
	const float Lux = AcLightingRig::CVarSkyRigAtmosphereLux.GetValueOnGameThread();
	if (AtmosphereSun && Lux != LastSkyRigLux)
	{
		LastSkyRigLux = Lux;
		// UpdateAcSun owns the atmosphere-sun intensity now (it applies Lux * day/night
		// SkyFactor each tick); invalidate the cached factor so the new lux re-applies
		// scaled next tick instead of being clobbered/ignored.
		LastSkyFactor = -1.0f;
	}
	// Outdoor Lumen ambient floor (live): leak a fraction of the flat-ambient SkyLight onto every
	// surface so shadowed / surface-cache-uncovered faces read dark-but-not-black under Lumen (see
	// CVarLumenSkylightLeakOutdoor). Indoors keeps its full authored-ambient leak. Set each tick (a
	// single float write the renderer reads per-frame) so ac.LumenSkylightLeak tunes live without an
	// indoor/outdoor transition.
	if (InteriorAmbientVolume)
	{
		// Three leak states: dungeon (full authored indoor leak), building interior (small
		// constant so closed rooms stop riding the day cycle -- the cell glow owns the fill),
		// outdoors (the tunable ambient floor). Building follows outdoor when its cvar is -1.
		float Leak = FMath::Clamp(CVarLumenSkylightLeakOutdoor.GetValueOnGameThread(), 0.0f, 1.0f);
		// Night-anchor blend on the OUTDOOR leak only (sentinel -1 = day only); the dungeon
		// and building leaks below stay day/night-constant by design.
		const float NightLeak = CVarLumenSkylightLeakNight.GetValueOnGameThread();
		if (NightLeak >= 0.0f)
		{
			Leak = FMath::Lerp(Leak, FMath::Clamp(NightLeak, 0.0f, 1.0f), GAcNightBlend);
		}
		const float BuildingLeak = CVarLumenSkylightLeakBuilding.GetValueOnGameThread();
		if (bLightingViewInBuildingCell && BuildingLeak >= 0.0f)
		{
			Leak = FMath::Clamp(BuildingLeak, 0.0f, 1.0f);
		}
		const float BlendSeconds = CVarLumenSkylightLeakBlendSeconds.GetValueOnGameThread();
		SurfaceSkylightLeak = LightingIndoors == 1 || SurfaceSkylightLeak < 0.0f || !(BlendSeconds > 0.0f) ? Leak
			: FMath::FInterpConstantTo(SurfaceSkylightLeak, Leak, Dt, 1.0f / BlendSeconds);
		Leak = LightingIndoors == 1 ? AcInteriorSkylightLeak : SurfaceSkylightLeak;
		InteriorAmbientVolume->Settings.LumenSkylightLeaking = Leak;
		// Global saturation grade (live; 1.0, the default, is the identity grade). A single float
		// write the renderer reads per-frame, so ac.ColorSaturation tunes live.
		const float Sat = FMath::Max(0.0f, CVarColorSaturation.GetValueOnGameThread());
		FPostProcessSettings& PP = InteriorAmbientVolume->Settings;
		PP.bOverride_ColorSaturation = true;
		PP.ColorSaturation = FVector4(Sat, Sat, Sat, 1.0f);
		// Lumen bounce boost (live): raise the albedo Lumen's GI uses so every bounce carries
		// more energy (see CVarLumenDiffuseBoost; 1.0 is engine-neutral). Lumen-off ignores it.
		// Dungeons take their own value when set (see CVarDungeonLumenDiffuseBoost).
		float DiffuseBoost = CVarLumenDiffuseBoost.GetValueOnGameThread();
		const float DungeonDiffuseBoost = CVarDungeonLumenDiffuseBoost.GetValueOnGameThread();
		if (LightingIndoors == 1 && DungeonDiffuseBoost >= 0.0f)
		{
			DiffuseBoost = DungeonDiffuseBoost;
		}
		PP.bOverride_LumenDiffuseColorBoost = true;
		PP.LumenDiffuseColorBoost = FMath::Clamp(DiffuseBoost, 1.0f, 4.0f);
		// Dungeon torches and candles render through MegaLights when the player qualifies
		// (AcMegaLightsPolicy, #3816). Outdoors its fixed cost loses to the few lights there.
		PP.bOverride_bMegaLights = true;
		PP.bMegaLights = LightingIndoors == 1 && AcMegaLightsPolicy::IsActive();
		// The weather volume outranks the one above (priority 10010 vs 10000), so it owns saturation
		// whenever weather is blending. Compose the same global grade into its cool weather grade
		// so ac.ColorSaturation keeps effect during rain/storm instead of being overridden.
		if (WeatherPostProcessVolume)
		{
			WeatherPostProcessVolume->Settings.bOverride_ColorSaturation = true;
			WeatherPostProcessVolume->Settings.ColorSaturation = FVector4(
				AcLightingRig::AcWeatherBaseColorSaturation.X * Sat, AcLightingRig::AcWeatherBaseColorSaturation.Y * Sat,
				AcLightingRig::AcWeatherBaseColorSaturation.Z * Sat, 1.0f);
		}
	}
	// Atmosphere aerial-perspective haze (live): reduce the distance scattering so the horizon and
	// clouds keep contrast. Only touches the cached SkyAtmosphere.
	if (Atmosphere)
	{
		const float AP = FMath::Max(0.0f, CVarAerialPerspectiveScale.GetValueOnGameThread());
		if (AP != LastAerialScale)
		{
			LastAerialScale = AP;
			if (USkyAtmosphereComponent* C = Atmosphere->FindComponentByClass<USkyAtmosphereComponent>())
			{
				C->SetAerialPespectiveViewDistanceScale(AP);
			}
		}
	}
}

void UAcLightingController::UpdateAcSun(
	const AcLighting& Lighting, bool bIndoors, const FAcWeatherLightingOverlay& WeatherOverlay,
	const FAcSeasonLightingOverlay& SeasonOverlay, float ClearAfternoonWeight, float Dt)
{
	// Drive the geometry sun + atmosphere sun from the client's live lighting state
	// (protocol v36+). Snapshot validity is independent of LightParms.m_bSunlightValid:
	// that client field is a renderer-recomposition request, not a data-valid bit.
	// Indoors the SUN rig is owned by UpdateAcLighting (suns off / hidden), but the
	// authored flat ambient remains authoritative there. Reject only an invalid snapshot;
	// do not return merely because the player is indoors.
	if (bIndoors)
	{
		// The night lights are not driven indoors; whatever the moons do meanwhile, the first
		// outdoor tick snaps rather than sweeping in from the pre-dungeon sky (#1477). Set
		// before the validity gate so an invalid snapshot on the indoor frame cannot skip it.
		bNightLightsSnap = true;
	}
	if ((Lighting.flags & AC_LIGHTING_STATE_VALID) == 0)
	{
		return;
	}

	// AC -> UE: mirror Y like every other transform we consume (camera/objects use
	// (x,-y,z)). LightParms.sunlight points FROM the ground TOWARD the sun and is NOT
	// unit length -- the client scales it down toward dawn/dusk, so its length is the
	// day-cycle intensity factor and the normalized vector is the direction.
	FVector ToSunAc(Lighting.sun_direction.x, -Lighting.sun_direction.y, Lighting.sun_direction.z);
	const float RawSunScale = ToSunAc.Size();
	const float SunScale = FMath::Clamp(RawSunScale, 0.0f, 1.0f);
	const bool bHasSunDirection = RawSunScale >= KINDA_SMALL_NUMBER;
	if (bHasSunDirection)
	{
		ToSunAc /= RawSunScale;
	}
	GAcSunHeight = bHasSunDirection ? ToSunAc.Z : 0.0f;

	// sun_color/ambient colors are the client's LINEAR 0..1 lighting factors packed to
	// ARGB writer-side (not sRGB-authored art), so unpack them linearly.
	const FColor SunPacked(Lighting.sun_color);
	const FLinearColor SunColor(SunPacked.R / 255.0f, SunPacked.G / 255.0f, SunPacked.B / 255.0f);
	LastBaseSunColor = SunColor;
	LastBaseSunScale = SunScale;
	const float SunLuma = SunColor.GetLuminance();
	const FLinearColor WeatherSunColor = FMath::Lerp(
		SunColor, FLinearColor(SunLuma, SunLuma, SunLuma, 1.0f), WeatherOverlay.SunDesaturation);
	const FColor AmbPacked(Lighting.ambient_color);
	const FLinearColor AmbColor(AmbPacked.R / 255.0f, AmbPacked.G / 255.0f, AmbPacked.B / 255.0f);
	// SmartBox's authored source is optional even when the composed world-lighting
	// state is valid. Never interpret the protocol's zeroed reserved payload as a
	// black authored sky; fall back to the final ambient term for older/transient
	// snapshots that do not carry AC_LIGHTING_AMBIENT_VALID.
	const bool bHasAmbientSource = (Lighting.flags & AC_LIGHTING_AMBIENT_VALID) != 0;
	const FColor AmbSourcePacked(bHasAmbientSource
		? Lighting.ambient_source_color : Lighting.ambient_color);
	const FLinearColor AmbSourceColor(
		AmbSourcePacked.R / 255.0f, AmbSourcePacked.G / 255.0f, AmbSourcePacked.B / 255.0f);
	const float DayRef = FMath::Max(0.05f, CVarSkyDayScale.GetValueOnGameThread());
	// Rebased night blend (see CVarSunScaleNight): 1 at the client's authored-night sun scale,
	// 0 at ac.SkyDayScale. Published for every anchor consumer (exposure, ambient scale, leak,
	// glow compensation) indoors and out -- the night anchors were validated as global session
	// values. Sanitize the anchor: a non-finite or negative cvar would otherwise flow through
	// the helper into light color/intensity (0 degrades to the old 1-DayBlend shape; an anchor
	// at/above DayRef is the helper's guarded degenerate case and disables the blend).
	const float NightRefRaw = CVarSunScaleNight.GetValueOnGameThread();
	const float NightRef = FMath::IsFinite(NightRefRaw) ? FMath::Max(NightRefRaw, 0.0f) : 0.0f;
	float NightBlend = AcLightingMath::MoonBlend(SunScale, DayRef, NightRef);
	float DayBlend = FMath::Clamp(SunScale / DayRef, 0.0f, 1.0f);
	if (CVarNightBlendFromElevation.GetValueOnGameThread() != 0)
	{
		// Console values are untrusted: this blend reaches every night-anchor consumer, so a
		// non-finite elevation falls back to its default, a finite one is clamped to +/-90 deg, and
		// the span stays positive.
		const auto Elevation = [](const TAutoConsoleVariable<float>& Variable, float Fallback)
		{
			const float Value = Variable.GetValueOnGameThread();
			return FMath::IsFinite(Value) ? FMath::Clamp(Value, -90.0f, 90.0f) : Fallback;
		};
		const float NightElevation = Elevation(CVarNightBlendNightElevationDeg, 1.5f);
		const float DayElevation = FMath::Max(NightElevation + 0.1f, Elevation(CVarNightBlendDayElevationDeg, 12.0f));
		const float ElevationDeg = bHasSunDirection
			? FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(static_cast<float>(ToSunAc.Z), -1.0f, 1.0f)))
			: NightElevation;
		NightBlend = FMath::Clamp((DayElevation - ElevationDeg) / (DayElevation - NightElevation), 0.0f, 1.0f);
		// The day blend the sky and cloud levels read, on the same weather-free clock: the
		// reference night scale at full night, full day once the night blend is 0.
		DayBlend = FMath::Clamp(FMath::Lerp(DayRef, FMath::Min(NightRef, DayRef), NightBlend) / DayRef, 0.0f, 1.0f);
	}
	GAcNightBlend = NightBlend;

	// Warm only the light on geometry. Pay back the lost luminance with intensity
	// so red need not exceed the light's packed colour range. The sky sun, exposure
	// and moon keep the original colour and clock.
	const float LastSun = ClearAfternoonWeight * AcLightingMath::LastSun(GAcSunHeight, NightBlend);
	const FLinearColor Direct = WeatherSunColor *
		FMath::Lerp(FLinearColor::White, FLinearColor(1.0f, 0.62f, 0.28f), LastSun);
	// Luminance alone leaves the green ground darker under amber light.
	const float DirectScale = Direct.GetLuminance() > SMALL_NUMBER
		? WeatherSunColor.GetLuminance() / Direct.GetLuminance() * FMath::Lerp(1.0f, 1.18f, LastSun) : 1.0f;

	// The primary sky light's night-time elevation normalisation (#1476), 1 by day and
	// indoors; composed into the atmosphere intensity below the outdoor block.
	float PrimarySkyScale = 1.0f;
	if (!bIndoors)
	{
		// Night-elevated sky vector, shared by the atmosphere sun and -- when ac.MoonLux is on --
		// the geometry sun: keep AC's live azimuth, lift the elevation to the night minimum. By
		// day it converges to the exact client direction (NightElevationDeg(1) == 0, and the
		// authored sun sits above the horizon).
		if (bHasSunDirection && FVector(ToSunAc.X, ToSunAc.Y, 0.0f).SizeSquared() > SMALL_NUMBER)
		{
			LastSkyLightAzimuth = FVector(ToSunAc.X, ToSunAc.Y, 0.0f).GetSafeNormal();
		}
		const float NightElevationDeg = AcLightingMath::NightElevationDeg(
			DayBlend, AcLightingRig::CVarSkyNightElevationDeg.GetValueOnGameThread());
		const float MinSkyZ = FMath::Sin(FMath::DegreesToRadians(NightElevationDeg));
		const float AuthoredSkyZ = bHasSunDirection ? ToSunAc.Z : -1.0f;
		const float SkyZ = FMath::Clamp(FMath::Max(AuthoredSkyZ, MinSkyZ), -1.0f, 1.0f);
		const float SkyHorizontal = FMath::Sqrt(FMath::Max(0.0f, 1.0f - SkyZ * SkyZ));
		const FVector SkyToLight = LastSkyLightAzimuth * SkyHorizontal + FVector::UpVector * SkyZ;
		const float MoonLux = FMath::Max(0.0f, CVarMoonLux.GetValueOnGameThread());
		// Moon mode rides the shared night blend above: the residual sun term fades out by it
		// so MoonLux owns the night directional. MoonLux 0 keeps the plain sun term.
		const float MoonBlend = MoonLux > 0.0f ? NightBlend : 0.0f;
		// Sky and cloud moonlight direction (#1468). With the real moons driving it, the night
		// sky light points at the dominant lit moon (UpdateAcMoons, earlier this tick) instead
		// of the night-elevated sun azimuth, blended in by the same moon blend so dusk stays one
		// continuous formula and day is untouched. A low moon is lifted to the minimum elevation
		// (its azimuth kept). No moon above the horizon, or the feature off, keeps SkyToLight, so
		// the validated pre-#1468 night is the fallback rather than a dark ground. The light on the
		// ground follows the same bodies, but turns between them only while it is dark (#10291).
		FVector ToSkyLight = SkyToLight;
		const float MinZ = FMath::Sin(FMath::DegreesToRadians(FMath::Clamp(
			AcLightingMoon::CVarMoonLightMinElevationDeg.GetValueOnGameThread(), 0.0f, 89.0f)));
		const bool bMoonDriven = MoonLux > 0.0f && AcLightingMoon::CVarMoonLightFromMoons.GetValueOnGameThread() != 0 &&
			bAcMoonsVisible && LitMoons.Num() > 0 && !LitMoons[0].Dir.IsNearlyZero();
		UpdateMoonLightSlots(SkyToLight, MoonBlend, bMoonDriven, MinZ, Dt);
		const float GroundSunScale = SunScale * DirectScale;
		// Without moonlight the ground keeps the client's plain sun direction, not the night-lifted one.
		UpdateGroundLight(MoonLux > 0.0f || !bHasSunDirection ? SkyToLight : ToSunAc,
			FMath::Max(0.0f, AcLightingRig::CVarSunLux.GetValueOnGameThread()) * GroundSunScale, MoonLux, MoonBlend,
			bMoonDriven, MinZ, Dt);
		// The sky's moon direction: the smoothed slot, blended in by the moon blend. With no
		// moon the slot IS SkyToLight, so this reduces to the pre-#1468 night; by day the blend
		// is 0 and the exact client direction survives.
		{
			const FVector Blended = FMath::Lerp(SkyToLight, PrimaryMoonSlot.Dir, MoonBlend).GetSafeNormal();
			ToSkyLight = Blended.IsNearlyZero() ? PrimaryMoonSlot.Dir : Blended;
		}
		// The sky/cloud lights ride the same elevation normalisation at night (#1476), blended in
		// by the moon blend so day is untouched: the physical atmosphere brightens with the
		// light's elevation too, so the night sky level drifted with the moons for the same
		// reason the ground did. Live A/B at the 35.7 deg and 7 deg (lifted to 12) moons: the
		// normalised sky holds its level as the moon sets instead of sagging, with no false-dusk
		// glow, so ac.SkyNightFloor now means the validated sky at any moon height.
		PrimarySkyScale = FMath::Lerp(1.0f, PrimaryMoonSlot.Scale, MoonBlend);
		const bool bSecondMoonLit = SecondMoonSlot.Scale > KINDA_SMALL_NUMBER;
		if (bSecondMoonLit)
		{
			EnsureSecondMoonAtmosphereLight();
		}
		ApplyGeometrySunLights(Direct, GroundSunScale, MoonLux, MoonBlend, bHasSunDirection, WeatherOverlay);
		ApplyAtmosphereSunLight(ToSkyLight, bHasSunDirection ? &ToSunAc : nullptr, AmbSourceColor, SunColor, DayBlend,
			bSecondMoonLit);
		UpdateCloudShadows(GroundLight.Body.Dir, MoonBlend, false);
	}
	else
	{
		UpdateCloudShadows(FVector::UpVector, 0.0f, true);
	}

	// Cool the shade against the warm indirect bounce. Split the blue lift
	// between tint and intensity to leave headroom in the packed sky colour.
	// Keep the client ambient baseline intact for relog and weather restoration.
	FAcSeasonLightingOverlay Fill = SeasonOverlay;
	Fill.AmbientTint *= FMath::Lerp(FLinearColor::White, FLinearColor(0.24f, 1.07f, 1.55f), LastSun);
	Fill.AmbientScale *= FMath::Lerp(1.0f, 1.5f, LastSun);
	UpdateWorldAmbientSkyLight(AmbColor, NightBlend, bIndoors, WeatherOverlay, Fill);

	const float SkyFactor = UpdateDayNightSkyLevel(DayBlend, NightBlend, PrimarySkyScale, bIndoors, WeatherOverlay);

	if (!bIndoors && !bSunDriven)
	{
		bSunDriven = true;
		UE_LOG(LogAcLighting, Log,
			TEXT("AC lighting: driving sun from live client state (dir=(%.3f,%.3f,%.3f) scale=%.3f sky=%.3f color=(%.2f,%.2f,%.2f) t=%.0f)"),
			ToSunAc.X, ToSunAc.Y, ToSunAc.Z, SunScale, SkyFactor, SunColor.R, SunColor.G, SunColor.B, Lighting.game_time);
	}
}

void UAcLightingController::ApplySeasonGrade(float Strength)
{
	const TCHAR* const WinterGradePath = AcSeasonAssets::WinterGradeMaterial;
	if (!SeasonGradeVolume)
	{
		return;
	}
	SeasonGradeVolume->bEnabled = Strength > 0.0f;
	if (!SeasonGradeVolume->bEnabled)
	{
		return;
	}
	if (!SeasonGradeMaterial && !bSeasonGradeMaterialMissing)
	{
		// Generated by AcBridgeCommandlets.AcStarSkyAssetGen.
		if (UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, WinterGradePath))
		{
			SeasonGradeMaterial = UMaterialInstanceDynamic::Create(Parent, this);
			SeasonGradeVolume->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, SeasonGradeMaterial));
			// Without it, depth of field composes the After DOF effects before the grade (except with TSR), and
			// spells and falling snow changed colour with the player's settings (#10073).
			if (UMaterialInterface* UngradedEffects =
				LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::UngradedEffectsMaterial))
			{
				SeasonGradeVolume->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, UngradedEffects));
			}
			else
			{
				UE_LOG(LogAcLighting, Warning, TEXT("Season grade: %s is missing; run AcStarSkyAssetGen"),
					AcSeasonAssets::UngradedEffectsMaterial);
			}
		}
		else
		{
			bSeasonGradeMaterialMissing = true;
			UE_LOG(LogAcLighting, Warning, TEXT("Season grade: %s is missing; run AcStarSkyAssetGen"), WinterGradePath);
		}
	}
	if (!SeasonGradeMaterial)
	{
		return;
	}
	SeasonGradeMaterial->SetScalarParameterValue(TEXT("Strength"), Strength);
	// Use the client sun here. The primary atmospheric light can be following a moon instead.
	SeasonGradeMaterial->SetScalarParameterValue(TEXT("Day"), 1.0f - GAcNightBlend);
	SeasonGradeMaterial->SetScalarParameterValue(TEXT("SunHeight"), GAcSunHeight);
	SeasonGradeMaterial->SetScalarParameterValue(TEXT("SkyShare"), UAcCharacterSceneVeil::GetPlaceShare());
}

void UAcLightingController::ApplyWeatherOverlay(
	const FAcWeatherLightingOverlay& WeatherOverlay, bool bIndoors)
{
	if (!WeatherPostProcessVolume)
	{
		return;
	}
	FPostProcessSettings& PP = WeatherPostProcessVolume->Settings;
	// The volume carries only the weather's saturation grade. Its weight already folds in the
	// weather's exposure offset (UAcWeatherDomain::UpdateLightingOverlay), so ac.weather.GradeScale
	// governs it whole; the lightning flash keeps its own transient term.
	const float Weight = bIndoors ? 0.0f : FMath::Clamp(FMath::Max(
		WeatherOverlay.ColorGradeWeight, WeatherOverlay.LightningEnvelope), 0.0f, 1.0f);
	// The exposure offset is published for the camera's manual EV instead of written here:
	// a volume AutoExposureBias is clobbered by the camera's own per-frame override, so the
	// storm darkening and the lightning flash pulse never rendered through this volume.
	PP.bOverride_AutoExposureBias = false;
	GAcWeatherExposureOffsetEV = bIndoors ? 0.0f : WeatherOverlay.ExposureOffset;
	WeatherPostProcessVolume->BlendWeight = Weight;
}
