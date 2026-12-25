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

class UNiagaraComponent;

namespace AcWeatherDomainInternal
{
	// Roof-depth capture footprint. Resolution/extent scale together so the texel size stays 50 uu
	// (0.5 m); the extent keeps per-particle occlusion covering the precipitation field. Shared by
	// SetupEffects (core TU) and the roof-mask update (precipitation TU).
	constexpr int32 RoofMaskResolution = 128;
	constexpr float RoofMaskExtent = 6400.0f;
	constexpr float RoofCaptureHeight = 20000.0f;

	// Rain-drop landing pool size. Shared by SetupEffects (pool allocation) and UpdateRainImpacts.
	constexpr int32 RainDropPoolSize = 32;

	// Starts a precipitation layer at an anchor, as thick as its first start however it was stopped before.
	void StartPrecipitationLayer(UNiagaraComponent& Layer, const FVector& Anchor);

	// Defined once in AcWeatherDomain.cpp; read by the core tick and the precipitation, lightning,
	// and atmosphere TUs. CVarWeatherEnabled is the master presentation gate; the next two
	// select/force the effect; CVarTransitionSeconds is the shared profile-transition smoothing.
	extern TAutoConsoleVariable<int32> CVarWeatherEnabled;
	extern TAutoConsoleVariable<int32> CVarPrecipitation;
	extern TAutoConsoleVariable<int32> CVarForceState;
	extern TAutoConsoleVariable<float> CVarTransitionSeconds;
}
