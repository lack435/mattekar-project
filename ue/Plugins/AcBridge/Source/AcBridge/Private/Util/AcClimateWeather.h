#pragma once

#include "AcWeatherMath.h"

namespace AcClimateWeather
{
	// The accepted desert basin footprint from tools/biome/desert_corner_v1.py.
	constexpr bool IsDesertWeatherArea(unsigned int Landblock)
	{
		const unsigned int X = (Landblock >> 8) & 255u;
		const unsigned int Y = Landblock & 255u;
		return X >= 0x20u && X <= 0x22u && Y >= 0x1Cu && Y <= 0x1Eu;
	}

	constexpr float DustStorm(float Wind)
	{
		const float Strong = AcWeatherMath::Clamp01((Wind - 0.35f) / 0.65f);
		return Strong * Strong * (3.0f - 2.0f * Strong);
	}

	constexpr float DustIntensity(float Wind, bool bRaining)
	{
		return bRaining ? 0.0f : 0.35f * AcWeatherMath::Clamp01(Wind / 0.35f) + 0.65f * DustStorm(Wind);
	}

	constexpr float AshIntensity(float Activity)
	{
		return 0.4f + 0.6f * AcWeatherMath::Clamp01(Activity);
	}

	constexpr float LayerBudget(float Intensity, float Ambient, float Quality)
	{
		// Preserve one full ambient layer at high quality; add two smoothly in storms.
		return Quality / 3.0f * (AcWeatherMath::Clamp01(Intensity / Ambient) +
			2.0f * AcWeatherMath::Clamp01((Intensity - Ambient) / (1.0f - Ambient)));
	}
}
