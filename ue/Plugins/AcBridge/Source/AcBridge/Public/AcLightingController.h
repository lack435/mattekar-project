#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcGroundLight.h"
#include "MattekarPlayerSettings.h"
#include "AcLightingController.generated.h"

class FSceneInterface;
class UAcBridgeSubsystem;
struct FAcWeatherLightingOverlay;
struct FAcSeasonLightingOverlay;

/**
 * The world-lighting domain (ADR 0010): owns the sun/sky/atmosphere rig -- caching (or,
 * on the packaged empty Startup map, spawning) the suns, sky lights and sky atmosphere,
 * driving live day/night from the client's lighting channel (protocol v33+), the
 * indoor/outdoor switch (dungeons show no outdoor world, so the overworld sun dies and
 * Lumen restores AC's flat ambient), and live re-apply of the ac.SkyRig* calibration CVars.
 * Does NOT own the per-setup interior POINT lights (torches/candles attached to mirrored
 * actors) -- those belong to the object mirror. The rig persists across stall/relogin
 * (bLightingConfigured is set once per world) and its spawned actors are transient, dying
 * with the world itself. OnBridgeLost does not tear it down: it restores the last
 * weather-free client baseline (suns, sky, exposure) and hides the moons and stars, since
 * TickDomain does not run out of world.
 */
UCLASS()
class ACBRIDGE_API UAcLightingController : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }
	bool DrawsCharacterScene() const override { return true; }
	void OnWorldPresentationHibernated() override;

	/** Day/night anchor blend published each tick by UpdateAcSun from the client sun scale
	 *  (0 = day anchor, 1 = authored night; the same [ac.SunScaleNight .. ac.SkyDayScale]
	 *  ramp the geometry moon uses). 0 until live client lighting flows. Game thread only. */
	static float GetNightBlend();
	/** The client sun's height (the sine of its elevation) as UpdateAcSun last read it; 0 with no sun (night) and
	 *  until live client lighting flows. Game thread only. */
	static float GetSunHeight();
	/** ac.ExposureEV blended toward ac.ExposureEVNight by the night blend (sentinel-aware:
	 *  an unset night anchor follows the day value). This is the manual reference, also used
	 *  to center automatic exposure bounds and compensate lights/glows. Never feed adapted
	 *  exposure back into those lights: doing so would fight the automatic meter. */
	static float GetEffectiveExposureEV();
	/** Emission gain for the night glow sources: 1 by day, blended toward ac.GlowGainNight by
	 *  the night blend (#2970). Game thread only. */
	static float GetGlowGain();
	/** The exposure-constant scale for interior glow and light (#4123: the one owner): fixture
	 *  emissive and interior point lights (AcSetupLightService), interior-cell and night-character
	 *  ambient (AcWorldStreamerEnvCells). Their values are calibrated at a fixed reference EV;
	 *  scaling by 2^(reference - GetEffectiveExposureEV()) keeps their on-screen brightness
	 *  constant across the day/night exposure ramp. Excludes the weather offset (see
	 *  GetWeatherExposureOffsetEV). Game thread only. */
	static float GetGlowExposureCompensation();
	/** Outdoor automatic exposure offsets from the high-sun arc and night blend. Game thread only.
	 *  Exposure policy excludes dungeons and manual mode; lights/glows never consume it. */
	static float GetTimeOfDayExposureOffsetEV();
	/** The weather overlay's exposure offset in EV (storm darkening + lightning flash pulse),
	 *  published by ApplyWeatherOverlay (0 indoors and while no weather overlay is live). The
	 *  follow camera adds it to GetEffectiveExposureEV; the glow compensations deliberately do
	 *  NOT (a flash must read as a flash, not be cancelled out of every lantern). */
	static float GetWeatherExposureOffsetEV();
	/** The dungeon room's exposure profile as the meter applies it this frame (#3356): stops added
	 *  to the dungeon's metering range and its automatic compensation (AcSceneExposure::FRoomOffset),
	 *  eased at the room's doors. The follow camera's arrival pulse composes the same values. */
	static float GetRoomExposureRangeEV();
	static float GetRoomExposureBiasEV();
	/** True while the player is in a dungeon (the overworld suppressed), published by
	 *  UpdateAcLighting each in-world tick. Selects the ac.Dungeon* lighting overrides.
	 *  Game thread only. */
	static bool IsPlayerInDungeon();
	static bool IsWorldArtRemastered(const UWorld& World);

private:
	friend class FAcLightingAmbientRelogTest;

	void SetupAcLighting();
	/** SetupAcLighting's phases (AcLightingControllerSetup.cpp), in call order: the weather and
	 *  scene exposure/tonemap volumes, the geometry sun cache (or spawn), the dedicated atmosphere
	 *  sun, the visual SkyAtmosphere, and the flat world-ambient SkyLight + Lumen ambient volume. */
	void SpawnGradeVolumes(class UWorld& World);
	void CacheOrSpawnSuns(class UWorld& World);
	void EnsureAtmosphereSun(class UWorld& World);
	void EnsureVisualAtmosphere(class UWorld& World);
	void SetupFlatWorldAmbient(class UWorld& World);
	void UpdateAcLighting(bool bIndoors);
	/** Re-apply the live exposure (day/night + weather EV) and bloom onto the scene-wide
	 *  exposure/tonemap volume each tick. The volume is unbound, so it grades every view --
	 *  the follow camera AND the editor's F8 spectator/debug camera -- keeping the ejected
	 *  view from blowing out under default auto-exposure (the follow camera's component
	 *  post-process only grades its own view target). */
	void UpdateSceneExposure();
	/** Publish GetGlowGain() to MPC_AcLighting.GlowGain, which the fixed-emission flame materials
	 *  (street lamps, torches, candles, chandeliers) multiply their emission by (#2998). */
	void PublishGlowGain();
	/** Publish Value (GAcNightBlend, 0 by day -> 1 at night) to MPC_AcWorld.NightBlend (#10169). */
	void PublishNightBlend(float Value);
	/** Drive the geometry sun, the atmosphere sun and the second-moon lights from the client's
	 *  live lighting state. Dt is the real frame time for the night-light crossfade (#1477). */
	void UpdateAcSun(const struct AcLighting& Lighting, bool bIndoors,
		const FAcWeatherLightingOverlay& WeatherOverlay, const FAcSeasonLightingOverlay& SeasonOverlay,
		float ClearAfternoonWeight, float Dt);
	/** UpdateAcSun's phases, in call order: the outdoor geometry directionals (the map suns), the
	 *  outdoor atmosphere-only sky lights, the flat world-ambient SkyLight, and the day/night sky +
	 *  cloud level (returns the weather-composed sky factor). */
	void ApplyGeometrySunLights(const FLinearColor& WeatherSunColor, float SunScale,
		float MoonLux, float MoonBlend, bool bHasSunDirection,
		const FAcWeatherLightingOverlay& WeatherOverlay);
	/** RealToSun is the client's sun direction (null when it sends none, i.e. night); the
	 *  visible disc is kept only while ToSkyLight still points at it. */
	void ApplyAtmosphereSunLight(const FVector& ToSkyLight, const FVector* RealToSun, const FLinearColor& AmbSourceColor,
		const FLinearColor& SunColor, float DayBlend, bool bSecondMoonLit);
	/** Issue #8815: attach and update M_AcCloudShadows on the geometry sun light(s) from
	 *  UAcWeatherDomain's live cloud field so rolling ground shadows match the sky clouds 1:1. */
	void UpdateCloudShadows(const FVector& ToGroundLight, float MoonBlend, bool bIndoors);
	void UpdateWorldAmbientSkyLight(const FLinearColor& AmbColor, float NightBlend, bool bIndoors,
		const FAcWeatherLightingOverlay& WeatherOverlay, const FAcSeasonLightingOverlay& SeasonOverlay);
	void ApplyWorldAmbientSkyLight(const FLinearColor& Color, float Scale);
	void RestoreWorldAmbient();
	void UpdateDungeonAmbient(const FLinearColor& Color, bool bDungeon, float DefaultScale, float WeatherScale);
	void ResetDungeonAmbient();
	void UpdateWorldIndirectScale(FSceneInterface& Scene, bool bWorld);
	/** The flat ambient last sent to the renderer, one per receiver channel set
	 *  (AcDungeonAmbientChannels); all zero and disabled while no dungeon owns it. */
	FVector3f DungeonAmbientRadiance[8] = {FVector3f::ZeroVector, FVector3f::ZeroVector, FVector3f::ZeroVector,
		FVector3f::ZeroVector, FVector3f::ZeroVector, FVector3f::ZeroVector, FVector3f::ZeroVector, FVector3f::ZeroVector};
	bool bDungeonAmbientEnabled = false;
	/** Outside Remastered dungeons: the strength of the traced indirect each receiver channel set takes
	 *  (all 1 and disabled while none is changed, in a dungeon, or under Classic world art). */
	float WorldIndirectScale[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
	bool bWorldIndirectScaleEnabled = false;
	/** What the crest banners in the open were last given (AcWallArtAmbient::OutdoorBannerShare). */
	float OutdoorBannerShare = 0.0f;
	float UpdateDayNightSkyLevel(float DayBlend, float NightBlend, float PrimarySkyScale, bool bIndoors,
		const FAcWeatherLightingOverlay& WeatherOverlay);
	void ApplyWeatherOverlay(const FAcWeatherLightingOverlay& WeatherOverlay, bool bIndoors);
	/** Disable the winter grade volume at zero strength, including Default, dungeons and logout. */
	void ApplySeasonGrade(float Strength);
	/** God rays (AcLightingControllerLightShafts.cpp): the split of volumetric fog in-scatter
	 *  between the shadowed geometry sun and the unshadowed atmosphere sun, then UpdateSunRays. */
	void UpdateLightShafts();
	/** Drive the M_AcSunRays post-process blendable on ExposureGradeVolume: the sun's direction,
	 *  color and strength, and its blend weight (0 skips the pass at night, indoors or when off). */
	void UpdateSunRays();
	/** Switch the M_AcSunRays pass on or off (its blend weight); off costs nothing. */
	void SetSunRaysEnabled(bool bEnabled);
	void RestoreSunBaseline();
	/** Set both atmosphere lights' cloud-scattered light multiplier (the clouds' only light).
	 *  Zeroes the second moon's scale when inactive so CLOUD_SAMPLE_SECOND_LIGHT cannot stay armed (#9944). */
	void ApplyCloudLuminanceScale(float Scale, bool bSecondMoonActive);
	void UpdateSkyRigCVars(float Dt);
	/** Player-centered dungeon fill light (#7753): active in dungeons whenever
	 *  ac.DungeonViewerLightIntensity > 0 (Moody defaults to 100 / 13 m / 2.4; Bright widens and
	 *  strengthens it) and hidden outdoors, out of world, on bridge loss, or at intensity <= 0.
	 *  Tracks the player with shadow casting so nearby walls and floors read clearly while the far
	 *  distance stays dark. */
	void UpdateDungeonViewerLight(const struct FAcFrameContextV2& Ctx, bool bIndoors);
	void HideDungeonViewerLight();
	/** Issue #1437: draw Auberean's two moons as their retail quads from the client-authored
	 *  AcSky channel, textured from the celestial corpus and rotated onto the sky dome by each
	 *  moon's published arc angle exactly as the client does (size and roll match retail). Hidden
	 *  indoors and when the sky snapshot is invalid. Publishes the lit moons (visibility x
	 *  authored brightness, above the horizon; brightest first) into LitMoons for UpdateAcSun,
	 *  which runs after it in the same tick and drives the night-light slots from them, so the
	 *  geometry moonlight and the visible moon agree (#1468, #1477). MoonLightDir / MoonLightTint
	 *  / MoonLightGfxId mirror LitMoons[0] for logs and debugging only. */
	void UpdateAcMoons(const struct FAcFrameContextV2& Ctx, bool bIndoors);
	/** UpdateAcMoons' phases (AcLightingControllerMoons.cpp): resolve the parent materials and
	 *  spawn the sprite rig (false = moons hidden, stop this frame); draw one published body
	 *  (skipping a non-moon, hidden or not-yet-textured one); and build/drive that body's disc and
	 *  overlay MIDs, returning its phase light scale. FAcMoonDrawFrame is the frame-constant look. */
	struct FAcMoonDrawFrame;
	bool EnsureMoonRigAndMaterials(class UWorld& World);
	void DrawAcMoonBody(const struct AcCelestialBody& Body, const FAcMoonDrawFrame& Frame, TSet<uint32>& OutPresent);
	float UpdateMoonDiscMaterials(const struct AcCelestialBody& Body, const FVector* CornersAc, const FQuat& ArcRot,
		const FVector& Dir, const FAcMoonDrawFrame& Frame, class UProceduralMeshComponent* Sprite,
		class UProceduralMeshComponent* Glow, class UProceduralMeshComponent* Halo,
		class UProceduralMeshComponent* Atmo, class UMaterialInstanceDynamic*& OutMid);
	/** Hide every moon sprite and clear the dominant-moon direction. Used by UpdateAcMoons'
	 *  early-outs and by OnBridgeLost, so stale moons never linger out of world (#1437). */
	void HideAcMoons();
	/** Spawn (once, transient) the second moon's index-1 atmosphere light (#1468), so a night with
	 *  both moons up lights the sky and clouds from both discs. Geometry is lit and shadowed by the
	 *  primary moon only (#4568). */
	void EnsureSecondMoonAtmosphereLight();
	/** Issue #1832: tick the star layer (UAcSkyStars) from this frame's AcSky snapshot, after the
	 *  moons; it hides itself indoors and on an invalid snapshot. */
	void UpdateStars(const struct FAcFrameContextV2& Ctx);

	/** Owner subsystem, cached at Initialize (ADR 0010). */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	/** Auberean's night stars (#1832): an owned sub-service, so the star layer does not grow
	 *  this class. Created at Initialize, hidden on bridge loss. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcSkyStars> Stars = nullptr;

	/** --- Interior (dungeon) lighting, edge-triggered off bIndoors ---
	 *  AC never shows the outdoor world from inside a dungeon, so indoors we kill the overworld
	 *  sun (it otherwise leaks through wall seams) and let Lumen restore the authoritative flat
	 *  ambient. Authored local lights remain fully shadowed. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<class ADirectionalLight>> SunLights;   // the map's overworld directional light(s)
	UPROPERTY(Transient)
	TArray<TObjectPtr<class ASkyLight>> SkyLights;           // the map's sky light(s) (flat ambient)
	UPROPERTY(Transient)
	TObjectPtr<class UTextureCube> FlatAmbientCubemap;       // uniform white environment tinted by AC ambient
	UPROPERTY(Transient)
	TObjectPtr<class APostProcessVolume> InteriorAmbientVolume; // Lumen-native flat ambient floor indoors
	UPROPERTY(Transient)
	TObjectPtr<class APostProcessVolume> WeatherPostProcessVolume; // weather exposure/color grade; lighting-owned
	UPROPERTY(Transient)
	TObjectPtr<class APostProcessVolume> ExposureGradeVolume; // scene-wide bounded automatic/manual exposure + filmic tonemap
	/** The sun-ray post-process instance, a blendable on ExposureGradeVolume (UpdateSunRays). */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> SunRaysMaterial = nullptr;
	bool bSunRaysMaterialMissing = false; // log the absent M_AcSunRays once, then stop looking
	/** Simulated directional cloud-shadow light function attached to SunLights (#8815). */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> CloudShadowMID = nullptr;
	bool bCloudShadowMaterialMissing = false;
	bool bCloudShadowAttached = false;
	float LastAppliedCloudShadowFadeCm = -1.0f;
	/** The season's grade (ADR 0062 section 9), enabled only while a season asks for it. */
	UPROPERTY(Transient)
	TObjectPtr<class APostProcessVolume> SeasonGradeVolume = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> SeasonGradeMaterial = nullptr;
	bool bSeasonGradeMaterialMissing = false; // log the absent M_AcWinterGrade once, then stop looking
	/** MPC_AcLighting, written by PublishGlowGain; resolved once on the first in-world tick. */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialParameterCollection> LightingCollection = nullptr;
	bool bLightingCollectionResolved = false;
	/** MPC_AcWorld, written by PublishNightBlend; resolved independently of LightingCollection (#10169). */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialParameterCollection> WorldCollection = nullptr;
	bool bWorldCollectionResolved = false;
	/** The one atmosphere-driving sun (authored or spawned, physically bright and
	 *  lighting-channel-excluded so it never lights geometry), plus the SkyAtmosphere
	 *  actor only when we had to spawn one; toggled off indoors where owned. */
	UPROPERTY(Transient)
	TObjectPtr<class ADirectionalLight> AtmosphereSun;
	UPROPERTY(Transient)
	TObjectPtr<class ASkyAtmosphere> SpawnedAtmosphere;
	/** --- Moon quads (issue #1437, #1468) --- one retail disc quad per visible AC moon, keyed by
	 *  the published GfxObj DID. Spawned lazily on the first valid outdoor sky snapshot. */
	UPROPERTY(Transient)
	TObjectPtr<class AActor> MoonRig;                        // owns the moon sprite components
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UProceduralMeshComponent>> MoonSprites; // gfx_id -> retail disc quad
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UMaterialInstanceDynamic>> MoonMIDs; // gfx_id -> MID
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInterface> MoonMaterialParent; // unlit textured parent (Content asset)
	/** Remastered's lit disc (#1478): the same quad with M_AcMoonRemastered, which shades the
	 *  retail art as a sphere lit from the client sun's sky direction (terminator, phases) and
	 *  carries Alb'arel's atmosphere on the lit limb. MoonMIDLit records which parent each
	 *  disc MID was built from so a live rendition switch rebuilds it. */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInterface> MoonRemasteredMaterialParent; // lit-disc parent (Content asset)
	TSet<uint32> MoonMIDLit;                                 // gfx_ids whose disc MID is the lit parent
	/** The promoted Remastered disc art (#1478): per moon, the clean-room unshaded albedo
	 *  and its surface map (R height, G haze), resolved once from the fixed Content paths.
	 *  Absent assets leave the moon on the retail corpus art. */
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UTexture2D>> MoonAuthoredAlbedo;   // gfx_id -> promoted albedo
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UTexture2D>> MoonAuthoredSurface;  // gfx_id -> promoted surface map
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UTexture2D>> MoonAuthoredStorm;    // gfx_id -> promoted storm sheet (optional)
	TSet<uint32> MoonAuthoredResolved;                       // gfx_ids whose Content lookup already ran
	TSet<uint32> MoonAuthoredApplied;                        // gfx_ids whose disc MID samples the authored art
	TSet<uint32> MoonStormApplied;                           // gfx_ids whose disc MID holds the storm sheet
	/** Alb'arel's additive glow surface (#1468): the retail GfxObj's second, larger quad with its
	 *  Alpha+Additive texture (corpus variant 1), drawn with the additive M_AcMoonGlow parent on
	 *  the same transform as the disc. */
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UProceduralMeshComponent>> MoonGlowSprites; // gfx_id -> glow quad
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UMaterialInstanceDynamic>> MoonGlowMIDs;  // gfx_id -> glow MID
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInterface> MoonGlowMaterialParent;           // additive parent (Content asset)
	TSet<uint32> MoonGlowTextured;                                          // gfx_ids whose glow texture resolved
	/** The modern halo (#1468, Restored/Remastered): the same glow quad with a procedural
	 *  radial-falloff additive material (M_AcMoonHalo) instead of the retail flare sprite. */
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UProceduralMeshComponent>> MoonHaloSprites; // gfx_id -> halo quad
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UMaterialInstanceDynamic>> MoonHaloMIDs;  // gfx_id -> halo MID
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInterface> MoonHaloMaterialParent;           // additive radial parent (Content asset)
	/** Alb'arel's animated atmosphere overlay (#1468, Restored/Remastered): disc-sized additive
	 *  quad with a procedural limb rim + drifting noise (M_AcMoonAtmosphere). */
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UProceduralMeshComponent>> MoonAtmosphereSprites; // gfx_id -> overlay quad
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UMaterialInstanceDynamic>> MoonAtmosphereMIDs;  // gfx_id -> overlay MID
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInterface> MoonAtmosphereMaterialParent;      // additive animated parent (Content asset)
	bool bMoonAssetsMissingLogged = false;                   // log the absent material/mesh once
	TSet<uint32> MoonTextured;                               // gfx_ids whose disc texture has resolved (corpus build is async)
	/** One moon that is above the horizon this frame (#1468): sky direction (ground -> moon,
	 *  UE space), its authored moonlight tint, and its light score (visibility x brightness
	 *  weight). LitMoons is sorted brightest first; [0] drives the primary night directional,
	 *  [1] the second-moon lights. */
	struct FAcLitMoon
	{
		FVector Dir = FVector::ZeroVector;
		FLinearColor Tint = FLinearColor::White;
		float Score = 0.0f;
		float PhaseScale = 1.0f; // moon-light scale for the disc's phase (#1478); 1 = full / phases off
		uint32 GfxId = 0;
	};
	TArray<FAcLitMoon> LitMoons;                             // lit moons this frame, brightest first (<= 2)
	/** One night-light slot (#1477): the smoothed direction (ground -> light, UE space, already
	 *  lifted to ac.MoonLightMinElevationDeg), tint and intensity scale that its sky and cloud light
	 *  writes -- the primary slot AtmosphereSun, the second slot SecondMoonAtmosphereSun (#4568). The
	 *  light on the ground does not chase: GroundLight turns only while it is dark (#10291). Each
	 *  outdoor tick the slot chases its target -- the moon it currently lights, or the no-moon
	 *  fallback -- with an exponential response of
	 *  ac.MoonLightBlendSeconds, so a rank swap, a moon crossing the horizon, or the moons first
	 *  drawing crossfades instead of popping. Scale carries the elevation normalisation (#1476)
	 *  and, for the second slot, the moon's score x ac.MoonSecondaryScale (0 = its sky light off).
	 *  bValid false = snap to the target on the next tick (first frame, bridge loss, indoors). */
	struct FAcMoonLightSlot
	{
		FVector Dir = FVector::ZeroVector;
		FLinearColor Tint = FLinearColor::White;
		float Scale = 0.0f;
		bool bValid = false;
	};
	/** Move a slot toward its target by the frame's blend alpha (1 = snap); lands exactly once
	 *  within tolerance so a settled slot is frame-exact rather than an asymptotic tail. */
	static void ChaseMoonSlot(FAcMoonLightSlot& Slot, const FVector& TargetDir,
		const FLinearColor& TargetTint, float TargetScale, float Alpha);
	/** The sun's sky direction for the lit disc (#1478): the published sun body's arc by
	 *  day, else the day fraction recovered from a published moon's arc run through the
	 *  sun's authored line. False = no swept body published (no lit disc this frame). */
	static bool ResolveMoonSunDirection(const struct AcSky& Sky, FVector& OutSunDir);
	/** Write the lit-disc parameters for one moon (#1478) and return its phase light
	 *  scale (1 with no sun this frame). */
	static float ApplyLitMoonDisc(class UMaterialInstanceDynamic& Mid, uint32 GfxId,
		const FVector* CornersAc, const FQuat& ArcRot, const FVector& Dir, bool bHaveSun,
		const FVector& SunDir, float LitAtmosphere, float PhaseLightFloor);
	/** Hide every moon layer whose gfx_id was not drawn this frame. */
	void HideAbsentMoonSprites(const TSet<uint32>& Present);
	/** Look up the promoted Remastered art for a moon once (#1478); true when both maps are
	 *  in Content. */
	bool ResolveMoonAuthoredArt(uint32 GfxId, class UTexture2D*& OutAlbedo, class UTexture2D*& OutSurface);
	/** Bind the disc MID's texture: the promoted Remastered art (with its surface map) when
	 *  asked for and present, else the retail corpus texture, latched once resident. */
	void ApplyMoonDiscTexture(class UMaterialInstanceDynamic& Mid, uint32 GfxId, bool bAuthoredArt,
		class UAcAssetLibrary* Assets);
	/** Drive the live storm layer on a disc MID that samples the authored art (#1478): the
	 *  sheet, its drifting centre and its spin; off when the moon has no sheet or ac.MoonStorm 0. */
	void ApplyMoonStorm(class UMaterialInstanceDynamic& Mid, uint32 GfxId);
	/** One outdoor tick of the two slots (#1476/#1477): pick this tick's targets -- the
	 *  dominant lit moon (lifted to MinZ = sin(ac.MoonLightMinElevationDeg), elevation-
	 *  normalised) or the night-elevated SkyToLight fallback for the primary, LitMoons[1] or
	 *  dark for the second -- and chase them by ac.MoonLightBlendSeconds; also advances
	 *  MoonsVisibleBlend. Snaps when bNightLightsSnap is set or by day (MoonBlend 0). */
	void UpdateMoonLightSlots(const FVector& SkyToLight, float MoonBlend, bool bMoonDriven,
		float MinZ, float Dt);
	/** Pick the body that lights the ground this tick and follow it. SunLux is the sun's own light on the
	 *  ground; the brightest moon lights it while its light on flat ground is the stronger. */
	void UpdateGroundLight(const FVector& SkyToLight, float SunLux, float MoonLux, float MoonBlend, bool bMoonDriven,
		float MinZ, float Dt);
	FAcGroundLight GroundLight;                              // the map sun(s), with their shadows
	float LastSkyDayFraction = -1.0f;                        // last tick's time of day (-1 = none yet)
	FAcMoonLightSlot PrimaryMoonSlot;                        // AtmosphereSun at night
	FAcMoonLightSlot SecondMoonSlot;                         // SecondMoonAtmosphereSun (sky and clouds only)
	float MoonsVisibleBlend = 0.0f;                          // smoothed bAcMoonsVisible (sun-disk retirement gate, #1477)
	bool bNightLightsSnap = true;                            // snap every slot on the next outdoor tick (indoors / bridge loss)
	FVector MoonLightDir = FVector::ZeroVector;              // == LitMoons[0].Dir (0 = none up); kept for logs/debug
	FLinearColor MoonLightTint = FLinearColor::White;        // == LitMoons[0].Tint
	uint32 MoonLightGfxId = 0;                               // == LitMoons[0].GfxId (0 = none)
	/** Second-moon sky light (#1468), spawned lazily the first night both moons are up. The second
	 *  moon has no geometry light: a second shadowing directional re-rendered its whole virtual
	 *  shadow map at every step and was not visible in the image (#4568). */
	UPROPERTY(Transient)
	TObjectPtr<class ADirectionalLight> SecondMoonAtmosphereSun; // index-1 atmosphere light (sky/clouds only)
	bool bAcMoonsVisible = false;                            // >=1 moon sprite drawn last frame (gates the sun-disk retirement)
	int8 LightingIndoors = -1;   // -1 unset, 0 outdoor, 1 indoor -- switch only on change
	bool bLightingViewInBuildingCell = false; // the view is in a SeenOutside EnvCell (shop/basement): the player's, or the camera's while a cinematic view is up (#4256)
	float BuildingExposureLiftEV = 0.0f; // the building interior's extra meter headroom (AcSceneExposure::StepBuildingLift)
	float OutdoorShadowGradeWeight = -1.0f; // ramped building/outdoor weight for the night shadow grade; -1 snaps on next tick
	float SurfaceSkylightLeak = -1.0f; // ramped building/outdoor Lumen leak; -1 snaps on the next tick
	bool bSunDriven = false;     // true once UpdateAcSun applied live client lighting (log the takeover once)
	struct FWorldAmbientBaseline
	{
		FLinearColor Color = FLinearColor::Black;
		float Scale = 0.0f;
	};
	TOptional<FWorldAmbientBaseline> WorldAmbientBaseline; // last client-authored ambient before weather
	float LastWeatherSkylightMultiplier = -1.0f;
	FLinearColor LastSeasonAmbientTint = FLinearColor::White;
	float LastSeasonAmbientScale = -1.0f;
	FLinearColor LastBaseSunColor = FLinearColor::White;
	float LastBaseSunScale = 0.0f;
	/** Live re-apply for the spawned-rig atmosphere CVar. */
	float LastSkyRigLux = -1.0f;  // last-applied ac.SkyRigAtmosphereLux
	float LastSkyFactor = -1.0f;  // last-applied atmosphere scale (day/night x cloud + lightning)
	float LastDayNightSkyFactor = -1.0f; // weather-free day/night factor (OnBridgeLost baseline)
	float LastDayNightCloudScale = 1.0f; // weather-free cloud light scale (OnBridgeLost baseline)
	FVector LastSkyLightAzimuth = FVector::ForwardVector; // retained when AC sunlight reaches zero length

	/** The active SkyAtmosphere (authored in Startup, or the one we spawn): we dial back its aerial
	 *  perspective (distance haze) so the horizon + clouds keep contrast at AC's scale.
	 *  ac.AerialPerspectiveScale tunes it live. */
	UPROPERTY(Transient)
	TObjectPtr<class ASkyAtmosphere> Atmosphere;
	float LastAerialScale = -1.0f; // last-applied ac.AerialPerspectiveScale
	/** Set AC-matching lighting (dim directional) once per world, when first in-world. */
	bool bLightingConfigured = false;
	/** The night mode (#1961) whose preset is in effect; unset until the first tick applies one. */
	TOptional<EAcNightMode> AppliedNightMode;
	/** Bright's tuning values when it was last applied, so a live tuning change re-applies it. */
	TArray<float> AppliedBrightValues;
	/** The dungeon lighting mode (#7753) whose preset is in effect; unset until the first tick applies one. */
	TOptional<EAcDungeonMode> AppliedDungeonMode;
	/** Bright dungeon's tuning values when it was last applied, so a live tuning change re-applies it. */
	TArray<float> AppliedDungeonBrightValues;
	/** Transient player-following dungeon fill light (#7753), lazily spawned when ac.DungeonViewerLightIntensity > 0. */
	UPROPERTY(Transient)
	TObjectPtr<class APointLight> DungeonViewerLight = nullptr;
};
