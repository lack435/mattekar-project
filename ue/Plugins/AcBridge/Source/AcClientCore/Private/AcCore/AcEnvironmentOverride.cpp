#include "AcCore/AcEnvironmentOverride.h"

#include <cmath>

namespace AcCore
{
	static constexpr uint32_t ClearEnvironmentMode = 0u;
	static constexpr float BlendStep = 0.04f;

	std::optional<FEnvironmentTarget> FindEnvironmentTarget(uint32_t Mode)
	{
		switch (Mode)
		{
		case 1u: return FEnvironmentTarget{0xFF960000u, 0.4f, 0xFF960000u, 50.0f}; // Red.
		case 2u: return FEnvironmentTarget{0xFF320096u, 0.3f, 0xFF320096u, 50.0f}; // Blue.
		case 3u: return FEnvironmentTarget{0xFF646464u, 0.4f, 0xFF646464u, 30.0f}; // White.
		case 4u: return FEnvironmentTarget{0xFF1E6400u, 0.3f, 0xFF1E6400u, 50.0f}; // Green.
		case 5u: // Black.
		case 6u: // Black, with the radar blanked.
			return FEnvironmentTarget{0xFF969696u, 0.8f, 0xFF000000u, 40.0f};
		case 9999u: return FEnvironmentTarget{0xFF646464u, 0.4f, 0xFF646464u, 30.0f};
		default: return std::nullopt;
		}
	}

	uint32_t FindEnvironmentSoundType(uint32_t Mode)
	{
		if (Mode >= 0x65u && Mode <= 0x72u)
		{
			return Mode + 0x11u;
		}
		return Mode >= 0x75u && Mode <= 0x7Bu ? Mode + 0x0Fu : 0u;
	}

	void FEnvironmentOverride::Observe(uint32_t Mode)
	{
		if (const std::optional<FEnvironmentTarget> Found = FindEnvironmentTarget(Mode))
		{
			Target = Found;
			Blend = 0.0f;
		}
		else if (Mode == ClearEnvironmentMode)
		{
			Target.reset();
		}
	}

	std::optional<FEnvironmentOverride::FApplied> FEnvironmentOverride::TakeStep()
	{
		if (!Target)
		{
			return std::nullopt;
		}
		if (!(Blend < 1.0f))
		{
			return FApplied{*Target, 1.0f};
		}
		const FApplied Step{*Target, Blend};
		Blend += BlendStep;
		return Step;
	}

	void FEnvironmentOverride::Advance(double Now, double SkyPeriodSeconds, double LightPeriodSeconds, bool bHasFog)
	{
		if (Now < NextSkyTime)
		{
			return;
		}
		NextSkyTime = Now + SkyPeriodSeconds;
		if (Now > NextLightTime)
		{
			NextLightTime = Now + LightPeriodSeconds;
			Ambient = TakeStep();
		}
		if (bHasFog)
		{
			Fog = TakeStep();
		}
	}

	static float BlendValue(float From, float To, float Fraction)
	{
		return static_cast<float>(From - (static_cast<double>(From) - To) * Fraction);
	}

	static uint32_t BlendColor(uint32_t From, uint32_t To, float Fraction)
	{
		uint32_t Result = 0xFF000000u;
		for (uint32_t Shift : {0u, 8u, 16u})
		{
			const int First = static_cast<int>((From >> Shift) & 0xFFu);
			const int Second = static_cast<int>((To >> Shift) & 0xFFu);
			const int Channel = static_cast<int>(First - static_cast<double>(First - Second) * Fraction);
			Result |= static_cast<uint32_t>(static_cast<uint8_t>(Channel)) << Shift;
		}
		return Result;
	}

	void FEnvironmentOverride::ApplyAmbient(FRegionLightingSample& Sample) const
	{
		if (!Ambient)
		{
			return;
		}
		// The override replaces the scheduled level. The share the sun's strength adds stays on top.
		const std::array<float, 3>& Sun = Sample.SunDirection;
		const float SunShare = 0.2f * std::sqrt(Sun[0] * Sun[0] + Sun[1] * Sun[1] + Sun[2] * Sun[2]);
		Sample.AmbientLevel = SunShare +
			BlendValue(Sample.AmbientLevel - SunShare, Ambient->Target.AmbientLevel, Ambient->Blend);
		Sample.AmbientSourceColor = BlendColor(Sample.AmbientSourceColor, Ambient->Target.AmbientColor, Ambient->Blend);
		Sample.AmbientColor = ScaleAmbient(Sample.AmbientSourceColor, Sample.AmbientLevel);
	}

	void FEnvironmentOverride::ApplyFog(FRegionFogSample& Sample) const
	{
		if (!Fog)
		{
			return;
		}
		Sample.NearMeters = BlendValue(Sample.NearMeters, 0.0f, Fog->Blend);
		Sample.FarMeters = BlendValue(Sample.FarMeters, Fog->Target.FogFarMeters, Fog->Blend);
		Sample.Color = BlendColor(Sample.Color, Fog->Target.FogColor, Fog->Blend);
	}
}
