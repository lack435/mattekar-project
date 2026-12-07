#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "AcBridgeSettings.generated.h"

// Project Settings front-end for the ac.* console variables (Project Settings > Plugins > AC Bridge).
// The CVars (declared next to their consumers) stay the runtime source of truth -- every property
// here mirrors one via the explicit table in ApplySettingsToCVars and is pushed onto it at startup
// in ALL builds, so values tuned in the editor bake into DefaultGame.ini and apply in packaged
// games too. The console still wins for live experiments (SetByConsole outranks
// SetByProjectSetting).
//
// NOTE: each property default must match its TAutoConsoleVariable default -- the CVar default is
// what applies when the ini has no override and this class is somehow not constructed.
//
// Deliberately NO meta=(ConsoleVariable) and not UDeveloperSettingsBackedByCVars: both are
// WITH_EDITOR-only mechanisms, and worse, LoadConfig/SaveConfig substitute that metadata for the
// property name as the INI KEY in editor builds only -- the editor would bake cvar-name keys that
// a packaged game (no metadata) silently fails to read back. Plain config properties keep one key
// scheme (property names) across editor and cooked builds.
UCLASS(config = Game, defaultconfig, meta = (DisplayName = "AC Bridge"))
class ACBRIDGE_API UAcBridgeSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UAcBridgeSettings();

	// --- Lighting: exposure ---

	/** Manual exposure EV bias for the follow camera (no eye adaptation). Higher = brighter. */
	// The defaults of ExposureEV, SunLux, WorldAmbientScale and LightIntensityScale are the
	// Lumen remaster values (ADR 0041; the profile table deliberately does not write these four
	// because a SetByCode write would make these settings dead). Raster diagnostic values:
	// -4 / 40 / 24 / 1.
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Exposure")
	float ExposureEV = -5.6f;

	/** Standard bloom intensity under the fixed exposure and filmic tone curve. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Exposure")
	float BloomIntensity = 0.675f;

	// --- Camera ---

	/** Default shoulder view: -2 preserves the player's V-cycle selection, -1 = left,
	    0 = centered, and 1 = right. */
	UPROPERTY(config, EditAnywhere, Category = "Camera|Framing", meta = (ClampMin = "-2", ClampMax = "1"))
	int32 CameraShoulder = -2;

	/** Character fade begins when the resolved camera is this many cm from its pivot. */
	UPROPERTY(config, EditAnywhere, Category = "Camera|Proximity Fade", meta = (ClampMin = "1"))
	float CameraFadeStartCm = 220.0f;

	/** Character reaches maximum fade when the resolved camera is this many cm from its pivot. */
	UPROPERTY(config, EditAnywhere, Category = "Camera|Proximity Fade", meta = (ClampMin = "0"))
	float CameraFadeEndCm = 140.0f;

	/** Maximum close-camera character dissolve: 0 = opaque, 1 = invisible. */
	UPROPERTY(config, EditAnywhere, Category = "Camera|Proximity Fade", meta = (ClampMin = "0", ClampMax = "1"))
	float CameraFadeMax = 0.9f;

	// --- Lighting: sun & sky (live day/night calibration) ---

	/** Geometry sun brightness (lux) at full client sun intensity (day/night scales it). */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Sun & Sky")
	float SunLux = 400.0f;

	/** Exposure-space conversion on acclient's composed flat world-ambient RGB. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Sun & Sky")
	float WorldAmbientScale = 24.0f;

	/** Client sun-scale mapped to full sky brightness; lower sun scales the sky rig down. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Sun & Sky")
	float SkyDayScale = 0.5f;

	/** Minimum day/night sky factor at night (0..1); floors visual-atmosphere dimming. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Sun & Sky", meta = (ClampMin = "0", ClampMax = "1"))
	float SkyNightFloor = 0.1f;

	/** Minimum visual-sky light elevation at full night; geometry sun direction remains exact. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Sun & Sky", meta = (ClampMin = "0", ClampMax = "90"))
	float SkyNightElevationDeg = 25.0f;

	/** SkyAtmosphere aerial-perspective view-distance scale (lower = less distance haze). */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Sun & Sky")
	float AerialPerspectiveScale = 0.3f;

	// --- Lighting: spawned sky rig ---

	/** Spawned-rig atmosphere sun brightness (lux); drives sky scatter only. Scaled by day/night. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Sky Rig")
	float SkyRigAtmosphereLux = 250.0f;

	// --- Lighting: interior ---

	/** Exposure-space conversion on AC setup-light intensity (all light types). */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Interior")
	float LightIntensityScale = 5.0f;

	/** Scale on acclient point/spot range (LIGHTINFO falloff * 1.5). */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Interior")
	float LightRadiusScale = 1.0f;

	/** UE bounded falloff exponent for point/spot lights; 1 approximates AC's linear profile. */
	UPROPERTY(config, EditAnywhere, Category = "Lighting|Interior")
	float LightFalloffExponent = 1.0f;

	// --- Clouds ---

	/** Enable the volumetric cloud sky rig (read at rig setup; 0->1 mid-session needs a level reload, 1->0 hides live). */
	UPROPERTY(config, EditAnywhere, Category = "Clouds")
	bool bClouds = true;

	/** Volumetric cloud global coverage (material Cloud_GlobalCoverage; higher = cloudier). */
	UPROPERTY(config, EditAnywhere, Category = "Clouds")
	float CloudCoverage = -0.3f;

	// --- Particles ---

	/** Emissive multiplier for additive (SurfaceType Additive) particle materials. 1 = no overdrive. */
	UPROPERTY(config, EditAnywhere, Category = "Particles")
	float ParticleAdditiveBoost = 1.0f;

	/** Camera distance (meters) beyond which AC particle emitters stop updating. 0 = never cull. */
	UPROPERTY(config, EditAnywhere, Category = "Particles")
	float ParticleCullDistanceM = 150.0f;

	/** Log per-emitter world transform + first live particle world position each second. */
	UPROPERTY(config, EditAnywhere, Category = "Particles")
	bool bDumpParticles = false;

	// --- Mirror (motion smoothing) ---

	/** Object-mirror location interpolation speed (FMath::VInterpTo rate). AC steps object motion
	    at ~20-30 Hz, so the mirror eases each actor toward its latest transform instead of snapping.
	    Higher = snappier / less latency; 0 = snap (no smoothing). */
	UPROPERTY(config, EditAnywhere, Category = "Mirror", meta = (ClampMin = "0"))
	float MirrorLocInterpSpeed = 12.0f;

	/** Object-mirror rotation interpolation speed (FMath::QInterpTo rate). Higher = snappier / less
	    latency; 0 = snap. This is what smooths an in-place spin driven through the bridge. */
	UPROPERTY(config, EditAnywhere, Category = "Mirror", meta = (ClampMin = "0"))
	float MirrorRotInterpSpeed = 16.0f;

	/** Per-publish target jump (cm) above which the mirror SNAPS instead of interpolating: catches
	    teleports/recalls (interp would slide the actor across the map) and fast projectiles (interp
	    would lag them). Lower to snap more aggressively; raise to interpolate faster motion. */
	UPROPERTY(config, EditAnywhere, Category = "Mirror", meta = (ClampMin = "0"))
	float MirrorSnapStepCm = 25.0f;

	/** Character snapshot interpolation delay. Keep slightly above AC's slowest observed 20 Hz
	    transform cadence so rendering normally has authoritative samples on both sides. */
	UPROPERTY(config, EditAnywhere, Category = "Mirror", meta = (ClampMin = "0", ClampMax = "250"))
	float MirrorCharacterInterpDelayMs = 60.0f;

	// --- World ---

	/** View-drift radius (m) that triggers a world-origin rebase so CSM shadows keep working. */
	UPROPERTY(config, EditAnywhere, Category = "World")
	float ShadowRebaseThresholdM = 2000.0f;

	/** D3DService world-marker base size (cm) at plugin scale 1.0 (ADR 0008 B2c). */
	UPROPERTY(config, EditAnywhere, Category = "World")
	float MarkerSizeCm = 60.0f;

	// --- Portal-space transition (ADR 0012) ---
	// Mirrors the ac.Portal.* CVars in UAcTeleportGate. Defaults are the live-tuned, RE-derived values;
	// the DEV toggles (ac.Portal.DebugHold/DebugWarp) stay console-only. See re/chorizite/portal-space-render.md.

	/** Show the portal-space tunnel visual during a teleport; off = plain black fade. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space")
	bool bPortalEnable = true;

	/** Funnel offset (cm) along the capture view axis -- slides the eye in/out of the mouth. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Placement")
	float PortalDist = 5.67f;

	/** Horizontal offset (cm) of the tunnel rig. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Placement")
	float PortalOffsetY = 0.0f;

	/** Vertical offset (cm) of the tunnel rig. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Placement")
	float PortalOffsetZ = 0.0f;

	/** Uniform scale of the tunnel Setup (runtime DAT meshes store centimeters, 100x AC source units). */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Placement")
	float PortalScale = 0.021f;

	/** Portal SceneCapture field of view (deg); wider = more enclosed inside the tube. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Placement")
	float PortalFov = 89.2f;

	/** Funnel orientation yaw (deg), relative to the capture view axis. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Placement")
	float PortalYawDeg = 0.0f;

	/** Funnel orientation pitch (deg), relative to the capture view axis. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Placement")
	float PortalPitchDeg = 90.0f;

	/** Funnel orientation roll (deg), relative to the capture view axis. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Placement")
	float PortalRollDeg = 90.0f;

	/** Retail-style half-arch roll rate (deg/sec). */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Motion")
	float PortalRollRate = 60.0f;

	/** Camera-spin base drift (deg/sec); retail net ~60. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Motion")
	float PortalOrbitRate = 60.0f;

	/** Camera-eye off-axis radius (cm) -- the off-centre parallax; 0 = on-axis. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Motion")
	float PortalOrbitRadius = 2.0f;

	/** Camera-spin wander amplitude 1 (deg) -- slow/large; reverses the spin (the "water slide"). */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Motion")
	float PortalWobbleA1 = 90.0f;

	/** Camera-spin wander frequency 1 (Hz). */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Motion")
	float PortalWobbleF1 = 0.15f;

	/** Camera-spin wander amplitude 2 (deg) -- faster/finer texture. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Motion")
	float PortalWobbleA2 = 40.0f;

	/** Camera-spin wander frequency 2 (Hz). */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Motion")
	float PortalWobbleF2 = 0.35f;

	/** Exit-transition duration (s): collapse + uncollapse together. Retail ~0.99. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Reveal")
	float PortalRevealSeconds = 1.0f;

	/** Exit radial-distortion strength: 0 = none, 1 = full collapse to radial rays. Clamped to [0,1] --
	    the material's in-bounds (no-clamp) remap needs the exponent to stay >= -1. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Reveal", meta = (ClampMin = "0", ClampMax = "1"))
	float PortalWarpStrength = 1.0f;

	/** Fraction of the exit spent COLLAPSING portal space before the hard cut to the uncollapsing world.
	    Both sides are at full warp at the cut (each a central singularity), so it needs no crossfade.
	    Kept low: the exit starts on acclient's portal-space exit, which we cannot predict ahead of. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Reveal", meta = (ClampMin = "0.05", ClampMax = "0.95"))
	float PortalRevealCollapseAt = 0.15f;

	/** Player-dissolve silhouette distance (cm) in front of the fixed capture. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Particles")
	float PortalParticleDist = 150.0f;

	/** Maximum purple dissolve-particle scatter distance (cm). */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Particles")
	float PortalParticleSpread = 45.0f;

	/** Base scale of each player-dissolve shard. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Particles")
	float PortalParticleScale = 0.025f;

	/** Purple player-dissolve emissive brightness. */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Particles")
	float PortalParticleBoost = 1.8f;

	/** Angular speed of the dissolved player particle cloud (rad/sec). */
	UPROPERTY(config, EditAnywhere, Category = "Portal Space|Particles")
	float PortalParticleSpeed = 1.7f;

	//~ UDeveloperSettings
	virtual void PostInitProperties() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	/** Push every property's (config-loaded) value onto its ac.* CVar. */
	void ApplySettingsToCVars();
};
