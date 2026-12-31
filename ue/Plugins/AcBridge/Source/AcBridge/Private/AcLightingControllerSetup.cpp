// ============================================================================
// World lighting: the one-time rig setup (split out of AcLightingController.cpp for the
// source-hygiene ceiling). SetupAcLighting runs once per world on the first in-world tick:
// it spawns the lighting-owned grade volumes and caches (or, on the packaged empty Startup
// map, spawns) the geometry suns, the dedicated atmosphere sun, the sky atmosphere and the
// flat world-ambient SkyLight. AcLightingController.cpp coordinates their per-tick updates.
// ============================================================================

#include "AcLightingController.h"
#include "AcLightingControllerRigShared.h"   // rig constants + ac.SkyRigAtmosphereLux
#include "AcBridgeSubsystem.h"
#include "AcSceneExposure.h"

#include "Engine/World.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/SkyLight.h"
#include "Engine/PostProcessVolume.h"
#include "Components/SkyLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"   // ASkyAtmosphere (packaged empty-map rig)
#include "Engine/TextureCube.h"
#include "ImageUtils.h"
#include "EngineUtils.h"

#include "AcBridgeLog.h"

// Unreal distances are centimeters. The engine clamps this setting to 0.1cm;
// use that minimum so AC's ambient is effectively flat rather than AO-shaped.
static constexpr float AcInteriorSkylightLeakDistanceCm = 0.1f;

void UAcLightingController::SetupAcLighting()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr)
	{
		return;
	}

	SpawnGradeVolumes(*World);
	CacheOrSpawnSuns(*World);
	EnsureAtmosphereSun(*World);
	EnsureVisualAtmosphere(*World);
	SetupFlatWorldAmbient(*World);

	// Atmosphere haze: cache the SkyAtmosphere (the one we spawned above, or the one authored in the
	// Startup map) so UpdateSkyRigCVars can dial back its aerial perspective (ac.AerialPerspectiveScale)
	// -- the default distance haze washes out the horizon + sky/cloud contrast at AC's world scale.
	Atmosphere = SpawnedAtmosphere;
	if (Atmosphere == nullptr)
	{
		for (TActorIterator<ASkyAtmosphere> It(World); It; ++It) { Atmosphere = *It; break; }
	}
	LastAerialScale = -1.0f; // force UpdateSkyRigCVars to apply the scale this tick

	LightingIndoors = 0; // start outdoor; UpdateAcLighting switches on the first indoor transition
	WorldAmbientBaseline.Reset();
	UE_LOG(LogAcLighting, Log, TEXT("AC lighting: cached %d sun(s) at %.3f lux + %d flat-ambient sky light(s) + Lumen indoor ambient"),
		SunLights.Num(), AcLightingRig::AcDirectionalLightLux, SkyLights.Num());
}

void UAcLightingController::SpawnGradeVolumes(UWorld& World)
{
	// Lighting remains the sole owner of exposure and color grading. Weather only
	// publishes a semantic overlay, consumed here after its same-frame domain tick.
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		WeatherPostProcessVolume = World.SpawnActor<APostProcessVolume>(
			APostProcessVolume::StaticClass(), FTransform::Identity, Params);
		if (WeatherPostProcessVolume)
		{
			WeatherPostProcessVolume->bUnbound = true;
			WeatherPostProcessVolume->bEnabled = true;
			WeatherPostProcessVolume->Priority = 10010.0f;
			FPostProcessSettings& PP = WeatherPostProcessVolume->Settings;
			// The weather EV offset rides ExposureGradeVolume's AutoExposureBias now (folded into
			// GetWeatherExposureOffsetEV below), so this volume no longer touches exposure -- it
			// carries only the cool weather saturation grade.
			PP.bOverride_ColorSaturation = true;
			PP.ColorSaturation = AcLightingRig::AcWeatherBaseColorSaturation; // composed with ac.ColorSaturation live
			WeatherPostProcessVolume->BlendWeight = 0.0f;
		}
	}

	// The season's grade (ADR 0062 section 9): its own volume, so it composes with the weather's saturation grade
	// rather than contesting it, and carries nothing until a season asks (ApplySeasonGrade).
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		SeasonGradeVolume = World.SpawnActor<APostProcessVolume>(
			APostProcessVolume::StaticClass(), FTransform::Identity, Params);
		if (SeasonGradeVolume)
		{
			SeasonGradeVolume->bUnbound = true;
			SeasonGradeVolume->bEnabled = false;
			SeasonGradeVolume->Priority = 10005.0f;
			SeasonGradeVolume->BlendWeight = 1.0f;
		}
	}

	// Scene-wide exposure + tonemap authority (ADR 0041). Unbound so it grades EVERY view, not
	// just the follow camera's: the follow ACameraActor's component post-process only applies
	// while it is the view target, so pressing Shift+F8 (eject to the editor spectator/debug camera)
	// used to drop the world exposure. Owning the bounded automatic/manual policy and filmic
	// curve here keeps the ejected view matched to the possessed one. The
	// constant tonemap block is set once here; UpdateSceneExposure re-applies the live EV + bloom
	// each tick. Priority above the weather/interior volumes so nothing contests exposure.
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		ExposureGradeVolume = World.SpawnActor<APostProcessVolume>(
			APostProcessVolume::StaticClass(), FTransform::Identity, Params);
		if (ExposureGradeVolume)
		{
			ExposureGradeVolume->bUnbound = true;
			ExposureGradeVolume->bEnabled = true;
			ExposureGradeVolume->Priority = 20000.0f;
			ExposureGradeVolume->BlendWeight = 1.0f;
			FPostProcessSettings& PP = ExposureGradeVolume->Settings;
			PP.bOverride_AutoExposureMethod = true;
			PP.AutoExposureMethod = AEM_Manual;
			PP.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
			PP.AutoExposureApplyPhysicalCameraExposure = false;
			PP.bOverride_TonemappingMethod = true;
			PP.TonemappingMethod = ETonemappingMethod::Filmic;
			PP.bOverride_ToneCurveAmount = true;
			PP.ToneCurveAmount = 1.0f;
			PP.bOverride_ExpandGamut = true;
			PP.ExpandGamut = 1.0f;
			PP.bOverride_FilmSlope = true;
			PP.FilmSlope = 0.88f;
			PP.bOverride_FilmToe = true;
			PP.FilmToe = AcSceneExposure::WorldFilmToe;
			PP.bOverride_FilmShoulder = true;
			PP.FilmShoulder = 0.26f;
			PP.bOverride_FilmBlackClip = true;
			PP.FilmBlackClip = 0.0f;
			PP.bOverride_FilmWhiteClip = true;
			PP.FilmWhiteClip = 0.04f;
			PP.bOverride_LocalExposureHighlightContrastScale = true;
			PP.LocalExposureHighlightContrastScale = 1.0f;
			PP.bOverride_LocalExposureShadowContrastScale = true;
			PP.LocalExposureShadowContrastScale = 1.0f;
			PP.bOverride_VignetteIntensity = true;
			PP.VignetteIntensity = 0.0f;
			PP.bOverride_AutoExposureBias = true;
			PP.bOverride_BloomIntensity = true;
			PP.bOverride_BloomThreshold = true;
			// Seed the live terms immediately so the first rendered frame is already graded.
			UpdateSceneExposure();
		}
		else
		{
			UE_LOG(LogAcLighting, Warning, TEXT("AC lighting: failed to spawn scene exposure/tonemap post-process volume"));
		}
	}
}

void UAcLightingController::CacheOrSpawnSuns(UWorld& World)
{
	// The mirror runs on a placeholder engine map whose default daylight is far brighter than AC's dim
	// lighting. Dim every directional light to AC's level so the mirror matches the client. The map isn't
	// ours to edit and PIE edits are transient, so the bridge owns this (set once per world). We also cache
	// the suns so UpdateAcLighting can switch them off indoors (a dungeon shows no outdoor world).
	// The daylight rig is AUTHORED in the Startup map (AcSun / AcAtmosphereSun /
	// AcSkyAtmosphere / AcSkyLight, routed by actor tag below); the spawn branch below is a
	// fallback for maps without it.
	// NOTE (2026-07-05): an earlier comment here blamed "no whole-scene shadows" on an engine
	// regression with runtime-added lights. That was WRONG. The real cause was world coordinates:
	// the mirror renders at true AC coords (~32-49km from origin), where CSM shadow-map depth
	// precision fails (base-pass lighting stays fine via LWC, so geometry is lit but casts no
	// shadow). Verified on STOCK UE5.8: an identical movable light + mesh casts a shadow at the
	// origin but not at 32km. Fixed by world-origin rebasing (UAcBridgeSubsystem::
	// MaybeRebaseWorldOrigin + AcUtil::AcWorldToUe) -- the sun config here is fine and does cast
	// shadows once content is rendered near the origin.
	SunLights.Reset();
	AtmosphereSun = nullptr;
	bCloudShadowAttached = false;
	LastAppliedCloudShadowFadeCm = -1.0f;
	for (TActorIterator<ADirectionalLight> It(&World); It; ++It)
	{
		if (It->ActorHasTag(FName(TEXT("AcAtmosphereSun"))))
		{
			if (AtmosphereSun == nullptr)
			{
				AtmosphereSun = *It; // sky-scatter driver: keep its physical lux, never adopt as a sun
			}
			else if (ULightComponent* Duplicate = It->GetLightComponent())
			{
				// A second tagged index-0 light would make sky authority order-dependent.
				// Keep the first deterministically and disable later tagged duplicates.
				Duplicate->SetVisibility(false, true);
				if (UDirectionalLightComponent* D = Cast<UDirectionalLightComponent>(Duplicate))
				{
					D->SetAtmosphereSunLight(false);
					D->MarkRenderStateDirty();
				}
				UE_LOG(LogAcLighting, Warning,
					TEXT("AC lighting: disabled duplicate AcAtmosphereSun actor %s"), *It->GetName());
			}
			continue;
		}
		if (ULightComponent* Light = It->GetLightComponent())
		{
			Light->SetIntensity(AcLightingRig::AcDirectionalLightLux);
			Light->SetCastShadows(true); // the geometry sun should shadow (authored lights do on this fork)
			// Keep every geometry sun at a distinct priority so a multi-sun map cannot tie for
			// the single forward-shading/translucent/fog directional.
			if (UDirectionalLightComponent* D = Cast<UDirectionalLightComponent>(Light))
			{
				// Geometry light and visual-sky light are separate authorities. A template
				// map often marks its only sun as the atmosphere light; clear that inherited
				// role so the dedicated channel-excluded rig below owns the sky on every map.
				D->SetAtmosphereSunLight(false);
				D->ForwardShadingPriority = 10 + SunLights.Num();
				// Short world-space contacts resolve trim and foliage roots below CSM resolution.
				D->ContactShadowLengthInWS = true;
				D->ContactShadowLength = 15.0f;
				D->MarkRenderStateDirty();
			}
		}
		SunLights.Add(*It);
	}

	// Packaged builds boot the deliberately-empty Startup map (ADR 0004). When the map
	// brings no geometry sun, spawn one at AC's dim level. The dedicated visual-sky
	// light and atmosphere are ensured independently below: a template map may contain
	// a geometry directional but no Mattekar sky authority, and that must not collapse
	// night to a black void.
	if (SunLights.Num() == 0)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;

		// Geometry sun: AC's dim lux, shadows on (buildings/trees self-shadow like the
		// editor mirror). Deliberately NOT the atmosphere sun -- 0.05 lux is the value
		// tuned to light GEOMETRY to AC's level, and at that brightness an atmosphere
		// scatters essentially nothing (near-black sky, the bug this rig fixes).
		ADirectionalLight* Sun = World.SpawnActor<ADirectionalLight>(
			ADirectionalLight::StaticClass(), FTransform(FRotator(-45.0f, 45.0f, 0.0f)), Params);
		if (Sun != nullptr)
		{
			if (ULightComponent* Light = Sun->GetLightComponent())
			{
				Light->SetMobility(EComponentMobility::Movable);
				Light->SetIntensity(AcLightingRig::AcDirectionalLightLux);
				Light->SetCastShadows(true);
				if (UDirectionalLightComponent* D = Cast<UDirectionalLightComponent>(Light))
				{
					D->SetAtmosphereSunLight(false);
					D->ForwardShadingPriority = 10;
					D->ContactShadowLengthInWS = true;
					D->ContactShadowLength = 15.0f;
					D->MarkRenderStateDirty();
				}
			}
			SunLights.Add(Sun);
		}
	}
}

void UAcLightingController::EnsureAtmosphereSun(UWorld& World)
{
	// Atmosphere sun: always provide exactly one dedicated authority, even when a map
	// already contains an untagged geometry sun. It uses physically useful radiance for
	// sky/cloud scattering but is excluded from every lighting channel, so it never
	// changes AC's transferred surface illumination.
	if (AtmosphereSun == nullptr)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		AtmosphereSun = World.SpawnActor<ADirectionalLight>(
			ADirectionalLight::StaticClass(), FTransform(FRotator(-45.0f, 45.0f, 0.0f)), Params);
		if (AtmosphereSun)
		{
			AtmosphereSun->Tags.Add(FName(TEXT("AcAtmosphereSun")));
			UE_LOG(LogAcLighting, Log, TEXT("AC lighting: spawned dedicated atmosphere sun"));
		}
	}
	if (AtmosphereSun)
	{
		if (ULightComponent* Light = AtmosphereSun->GetLightComponent())
		{
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetIntensity(AcLightingRig::CVarSkyRigAtmosphereLux.GetValueOnGameThread());
			Light->SetCastShadows(false);
			Light->SetLightingChannels(false, false, false);   // geometry never sees it
			if (UDirectionalLightComponent* D = Cast<UDirectionalLightComponent>(Light))
			{
				D->SetAtmosphereSunLight(true);
				D->SetAtmosphereSunLightIndex(0);
				D->ForwardShadingPriority = 9;
				D->MarkRenderStateDirty();
			}
		}
	}
}

void UAcLightingController::EnsureVisualAtmosphere(UWorld& World)
{
	// Ensure a visual atmosphere separately from both suns. Reuse a map-authored one;
	// only spawn when the map has none.
	bool bHasAtmosphere = false;
	for (TActorIterator<ASkyAtmosphere> It(&World); It; ++It)
	{
		bHasAtmosphere = true;
		break;
	}
	if (!bHasAtmosphere)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		SpawnedAtmosphere = World.SpawnActor<ASkyAtmosphere>(
			ASkyAtmosphere::StaticClass(), FTransform::Identity, Params);
		if (SpawnedAtmosphere == nullptr)
		{
			UE_LOG(LogAcLighting, Warning, TEXT("AC lighting: SkyAtmosphere spawn failed -- sky stays unlit"));
		}
		else
		{
			UE_LOG(LogAcLighting, Log, TEXT("AC lighting: map has no sky atmosphere -> spawned visual atmosphere"));
		}
	}
}

void UAcLightingController::SetupFlatWorldAmbient(UWorld& World)
{
	// AC's ambient is a flat world-space RGB term, not a captured physical sky. Select one
	// authoritative SkyLight (prefer the tagged rig), disable competing map SkyLights, and feed
	// it a uniform white cubemap tinted by the composed LightParms ambient. This gives every
	// hemisphere the same authored term while still participating in Lumen and modern shadows.
	SkyLights.Reset();
	ASkyLight* WorldAmbientSky = nullptr;
	for (TActorIterator<ASkyLight> It(&World); It; ++It)
	{
		if (WorldAmbientSky == nullptr || It->ActorHasTag(FName(TEXT("AcSkyRig"))))
		{
			WorldAmbientSky = *It;
			if (It->ActorHasTag(FName(TEXT("AcSkyRig"))))
			{
				break;
			}
		}
	}

	if (WorldAmbientSky == nullptr)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		WorldAmbientSky = World.SpawnActor<ASkyLight>(
			ASkyLight::StaticClass(), FTransform::Identity, Params);
		if (WorldAmbientSky != nullptr)
		{
			UE_LOG(LogAcLighting, Log, TEXT("AC lighting: map has no sky light -> spawned flat world-ambient SkyLight"));
		}
	}
	if (WorldAmbientSky != nullptr)
	{
		SkyLights.Add(WorldAmbientSky);
		for (TActorIterator<ASkyLight> It(&World); It; ++It)
		{
			if (*It != WorldAmbientSky)
			{
				if (USkyLightComponent* Other = It->GetLightComponent())
				{
					Other->SetVisibility(false, true);
				}
			}
		}
		FlatAmbientCubemap = FImageUtils::CreateCheckerboardCubeTexture(
			FColor::White, FColor::White, 2);
		if (USkyLightComponent* C = WorldAmbientSky->GetLightComponent())
		{
			C->SetMobility(EComponentMobility::Movable);
			// LightParms.ambient_color is a flat fixed-function term: it reaches every
			// surface independent of visibility and never casts a shadow. Lumen remains
			// authoritative for local-light GI/reflections, but must not reinterpret this
			// already-composed AC term as an occluded outdoor environment.
			C->SetCastShadows(false);
			C->SetRealTimeCaptureEnabled(false);
			C->SourceType = ESkyLightSourceType::SLS_SpecifiedCubemap;
			C->bLowerHemisphereIsBlack = false;
			C->SetCubemap(FlatAmbientCubemap);
			C->SetLightColor(FLinearColor::Black);
			C->SetIntensity(0.0f);
			C->MarkRenderStateDirty();
		}
	}

	// AC's ambient term is flat, but we still want Lumen for local-light GI and shadows.
	// A dedicated unbound volume lets Lumen restore only the already-authored SkyLight
	// radiance indoors, instead of approximating ambient with synthetic directionals.
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		InteriorAmbientVolume = World.SpawnActor<APostProcessVolume>(
			APostProcessVolume::StaticClass(), FTransform::Identity, Params);
		if (InteriorAmbientVolume)
		{
			InteriorAmbientVolume->bUnbound = true;
			InteriorAmbientVolume->bEnabled = true;
			InteriorAmbientVolume->Priority = 10000.0f;
			FPostProcessSettings& PP = InteriorAmbientVolume->Settings;
			PP.bOverride_LumenSkylightLeaking = true;
			PP.LumenSkylightLeaking = 0.0f;
			PP.bOverride_LumenSkylightLeakingTint = true;
			PP.LumenSkylightLeakingTint = FLinearColor::White;
			PP.bOverride_LumenFullSkylightLeakingDistance = true;
			PP.LumenFullSkylightLeakingDistance = AcInteriorSkylightLeakDistanceCm;
		}
		else
		{
			UE_LOG(LogAcLighting, Warning, TEXT("AC lighting: failed to spawn indoor ambient post-process volume"));
		}
	}
}
