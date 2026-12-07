#pragma once

#include <cmath>

static inline bool AcIsNormalizedSurfaceWeatherScalar(float Value)
{
	return std::isfinite(Value) && Value >= 0.0f && Value <= 1.0f;
}
