#pragma once

#include <cmath>

namespace AcRainMath
{
	// Presentation calibration in cm/s, independent of normalized vegetation strength.
	constexpr float FallSpeed = 2400.0f;
	constexpr float MaxDriftSpeed = 1200.0f;

	inline float DriftSpeed(float WindComponent)
	{
		return std::isfinite(WindComponent)
			? MaxDriftSpeed * (WindComponent < -1.0f ? -1.0f :
				(WindComponent > 1.0f ? 1.0f : WindComponent)) : 0.0f;
	}

	constexpr float FallSeconds(float StartZ, float LandingZ)
	{
		return StartZ > LandingZ ? (StartZ - LandingZ) / FallSpeed : 0.0f;
	}
}
