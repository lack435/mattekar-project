#pragma once

// Definitions shared across the UAcWeatherDomain translation units. The class is declared once in
// the public header (AcWeatherDomain.h) and implemented across AcWeatherDomain.cpp (lifecycle,
// profile resolution, effects setup, and the lighting overlay), AcWeatherDomainAtmosphere.cpp
// (clouds, sky look, and fog), AcWeatherDomainLightning.cpp (lightning and thunder scheduling),
// AcWeatherDomainPrecipitation.cpp (precipitation, rain impacts, and shelter/roof occlusion),
// AcWeatherDomainWind.cpp, and AcWeatherDomainVolcanic.cpp. Pure code motion split out of
// AcWeatherDomain.cpp -- behavior is unchanged.
//
// The roof-capture footprint and rain-drop-pool constants are read both by the effects setup in
// the core TU and by the precipitation TU. The console variables below are likewise read by
// several TUs, so they are defined once in AcWeatherDomain.cpp and referenced elsewhere by extern
// (a TAutoConsoleVariable registers its name on construction, so it must have exactly one
// definition). The module uses unity builds, so callers qualify these explicitly with
// AcWeatherDomainInternal:: rather than a file-scope using-directive.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

class FAcWeatherCanopies;
class UNiagaraComponent;
class UWorld;
struct FCollisionQueryParams;

namespace AcWeatherDomainInternal
{
	// Roof-depth capture footprint. Resolution/extent scale together so the texel size stays 50 uu
	// (0.5 m); the extent keeps per-particle occlusion covering the precipitation field. Shared by
	// SetupEffects (core TU) and the roof-mask update (precipitation TU).
	constexpr int32 RoofMaskResolution = 128;
	constexpr float RoofMaskExtent = 6400.0f;
	constexpr float RoofCaptureHeight = 20000.0f;

	// Rain-drop landing pool size and trace vertical bounds. Shared by SetupEffects (pool
	// allocation), UpdateRainImpacts, and the high-roof regression test.
	constexpr int32 RainDropPoolSize = 32;
	constexpr float RainImpactSpawnHeight = 1400.0f;
	// How far below the anchor a drop's trace reaches; the canopy search covers the same depth.
	constexpr float RainDropTraceDepth = 5000.0f;
	// Maximum height above the anchor searched for tree canopies (matches UpdateShelter).
	constexpr float RainDropCanopyHeight = 5000.0f;

	// Starts a precipitation layer at an anchor, as thick as its first start however it was stopped before.
	void StartPrecipitationLayer(UNiagaraComponent& Layer, const FVector& Anchor);

	// Traces one raindrop's wind-slanted path from sky height (AnchorZ + RoofCaptureHeight) through
	// SpawnStart down to AnchorZ - TraceDepth against WeatherBlocker geometry and Canopies.
	// Returns true only when the ray clears the sky down to SpawnStart and lands below it; any
	// roof, dome, wall, or tall canopy hit at or above SpawnStart blocks the drop (#9894).
	bool TraceRainDropLanding(const UWorld& World, const FVector& SpawnStart, const FVector& DropVelocity,
		float AnchorZ, float TraceDepth, const FCollisionQueryParams& WorldQuery,
		FAcWeatherCanopies& Canopies, const FCollisionQueryParams& CanopyQuery,
		FVector& OutLanding, float& OutFallSeconds);

	// Defined once in AcWeatherDomain.cpp; read by the core tick and the precipitation, lightning,
	// and atmosphere TUs. CVarWeatherEnabled is the master presentation gate; the next two
	// select/force the effect; CVarTransitionSeconds is the shared profile-transition smoothing.
	extern TAutoConsoleVariable<int32> CVarWeatherEnabled;
	extern TAutoConsoleVariable<int32> CVarPrecipitation;
	extern TAutoConsoleVariable<int32> CVarForceState;
	extern TAutoConsoleVariable<float> CVarTransitionSeconds;
	extern TAutoConsoleVariable<float> CVarCalmCloudSpeed;
}
