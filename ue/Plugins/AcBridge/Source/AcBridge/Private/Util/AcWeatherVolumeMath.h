#pragma once

namespace AcWeatherVolumeMath
{
	constexpr float SweepLength(float DistanceCm, float CapCm)
	{
		return DistanceCm < 0.0f ? 0.0f : (DistanceCm > CapCm ? CapCm : DistanceCm);
	}

	constexpr bool IsTeleport(float DistanceCm, float ThresholdCm)
	{
		return DistanceCm > ThresholdCm;
	}

	static_assert(SweepLength(0.0f, 1200.0f) == 0.0f, "standing still does not stretch the field");
	static_assert(SweepLength(600.0f, 1200.0f) == 600.0f, "ordinary movement covers the full segment");
	static_assert(SweepLength(2400.0f, 1200.0f) == 1200.0f, "fast movement stays bounded");
	static_assert(IsTeleport(3001.0f, 3000.0f), "large jumps reset the bounded field");
}
