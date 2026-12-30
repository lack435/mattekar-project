#pragma once

#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector4.h"

// Sun/sky rig constants and knobs shared between AcLightingController.cpp (the per-tick drive,
// which defines the cvars), AcLightingControllerSetup.cpp (the one-time rig cache/spawn) and
// AcLightingControllerMoons.cpp (the night-light slots). Private to the lighting domain.
namespace AcLightingRig
{
	constexpr float AcDirectionalLightLux = 0.05f; // AC's dim daylight (matched to the client; tunable)
	// The weather grade's base color saturation (a cool desaturation blended in while weather is
	// active). The higher-priority WeatherPostProcessVolume owns saturation whenever its BlendWeight
	// is nonzero, so the global ac.ColorSaturation is composed into this each tick -- otherwise a
	// non-neutral global grade would silently drop out during rain/storm (the higher volume wins).
	const FVector4 AcWeatherBaseColorSaturation(0.82f, 0.88f, 0.96f, 1.0f);
	extern TAutoConsoleVariable<float> CVarSunLux;               // ac.SunLux
	extern TAutoConsoleVariable<float> CVarSkyRigAtmosphereLux;  // ac.SkyRigAtmosphereLux
	extern TAutoConsoleVariable<float> CVarSkyNightElevationDeg; // ac.SkyNightElevationDeg

	/**
	 * Whether a shadow-casting directional light at CurrentDirection should turn to TargetDirection.
	 * Any turn at all re-renders the light's whole virtual shadow map, so a sun or moon that followed
	 * the sky every frame re-rendered its clipmap every frame (about 2 ms of GPU per light at night in
	 * Shoushi, #4568). Lights turn once the sky has moved StepDegrees away; zero turns every change.
	 */
	inline bool ShouldTurnShadowLight(const FVector& CurrentDirection, const FVector& TargetDirection, float StepDegrees)
	{
		const FVector Current = CurrentDirection.GetSafeNormal();
		const FVector Target = TargetDirection.GetSafeNormal();
		if (StepDegrees <= 0.0f || Current.IsZero() || Target.IsZero())
		{
			return Current != Target;
		}
		const double Cosine = FMath::Clamp(FVector::DotProduct(Current, Target), -1.0, 1.0);
		return FMath::RadiansToDegrees(FMath::Acos(Cosine)) >= StepDegrees;
	}
}
