#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

// Moon-rig knobs defined in AcLightingControllerMoons.cpp. AcLightingController.cpp reads them
// for the moon-driven night directionals, and AcLightingControllerSun.cpp uses them for sun-disk
// retirement. Private to the lighting domain.
namespace AcLightingMoon
{
	extern TAutoConsoleVariable<int32> CVarMoonsEnable;              // ac.Moons
	extern TAutoConsoleVariable<float> CVarMoonSkyDistance;          // ac.MoonSkyDistanceCm (also the star layer's, #1832)
	extern TAutoConsoleVariable<float> CVarSunDiscNightScale;        // ac.SunDiscNightScale
	extern TAutoConsoleVariable<int32> CVarMoonLightFromMoons;       // ac.MoonLightFromMoons
	extern TAutoConsoleVariable<float> CVarMoonLightMinElevationDeg; // ac.MoonLightMinElevationDeg
	extern TAutoConsoleVariable<float> CVarMoonSecondaryScale;       // ac.MoonSecondaryScale
	extern const FLinearColor AcMoonlightColor;                      // cool moon tint (s5 tunable)
	constexpr float AcSunBaseDiscAngleDeg = 0.5357f;                 // UE default directional-light sun disk size
}
