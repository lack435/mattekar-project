#pragma once

#include <cmath>

namespace AcPrecipitationCycle
{
	struct FWeights
	{
		float Light = 0.0f;
		float Heavy = 0.0f;
	};

	// The client game clock keeps the same front across travel and renderer restarts.
	// Retail owns precipitation onset/clearing. While active, favor ordinary precipitation
	// for 24 minutes and heavy for 6; each segment's last minute blends onward.
	inline FWeights Sample(double GameSeconds, bool bPrecipitating)
	{
		if (!bPrecipitating || !std::isfinite(GameSeconds) || GameSeconds < 0.0) { return {}; }
		const double Phase = std::fmod(GameSeconds, 1800.0);
		const bool bHeavy = Phase >= 1440.0;
		const double End = bHeavy ? 1800.0 : 1440.0;
		const float Progress = static_cast<float>((Phase - (End - 60.0)) / 60.0);
		const float Alpha = Progress <= 0.0f ? 0.0f : Progress * Progress * (3.0f - 2.0f * Progress);
		return bHeavy ? FWeights{Alpha, 1.0f - Alpha} : FWeights{1.0f - Alpha, Alpha};
	}
}
