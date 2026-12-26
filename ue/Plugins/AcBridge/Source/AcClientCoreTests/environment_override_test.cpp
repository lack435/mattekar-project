#include "AcCore/AcEnvironmentOverride.h"

#include <cassert>
#include <cmath>

static bool Near(float Value, float Expected)
{
	return std::abs(Value - Expected) < 0.0001f;
}

static void TestModes()
{
	const auto Red = AcCore::FindEnvironmentTarget(1);
	assert(Red && Red->FogColor == 0xff960000u && Red->FogFarMeters == 50.0f && Red->AmbientLevel == 0.4f);
	const auto Black = AcCore::FindEnvironmentTarget(6);
	assert(Black && Black->FogColor == 0xff000000u && Black->AmbientColor == 0xff969696u);
	assert(AcCore::FindEnvironmentTarget(9999));
	assert(!AcCore::FindEnvironmentTarget(0) && !AcCore::FindEnvironmentTarget(7) && !AcCore::FindEnvironmentTarget(0x65));

	assert(AcCore::FindEnvironmentSoundType(0x64) == 0 && AcCore::FindEnvironmentSoundType(0x65) == 0x76);
	assert(AcCore::FindEnvironmentSoundType(0x72) == 0x83);
	assert(AcCore::FindEnvironmentSoundType(0x73) == 0 && AcCore::FindEnvironmentSoundType(0x74) == 0);
	assert(AcCore::FindEnvironmentSoundType(0x75) == 0x84 && AcCore::FindEnvironmentSoundType(0x7B) == 0x8A);
	assert(AcCore::FindEnvironmentSoundType(0x7C) == 0 && AcCore::FindEnvironmentSoundType(1) == 0);
}

static void TestBlend()
{
	constexpr double SkyPeriod = 1.0;
	constexpr double LightPeriod = 10.0;
	const AcCore::FRegionFogSample Scheduled{150.0f, 2400.0f, 0xff80a0c0u};
	AcCore::FRegionLightingSample Light;
	Light.SunDirection = {0.0f, 0.0f, 1.0f};
	Light.AmbientLevel = 0.5f; // 0.3 scheduled, 0.2 from the sun.
	Light.AmbientSourceColor = 0xffffffffu;
	Light.AmbientColor = 0xff808080u;

	AcCore::FEnvironmentOverride Override;
	const auto Fog = [&] { AcCore::FRegionFogSample Sample = Scheduled; Override.ApplyFog(Sample); return Sample; };
	const auto Ambient = [&] { AcCore::FRegionLightingSample Sample = Light; Override.ApplyAmbient(Sample); return Sample; };

	// Nothing changes without the server's message.
	double Now = 100.0;
	Override.Advance(Now, SkyPeriod, LightPeriod, true);
	assert(!Override.IsActive() && Fog().FarMeters == 2400.0f && Fog().Color == Scheduled.Color);
	assert(Ambient().AmbientLevel == 0.5f && Ambient().AmbientColor == Light.AmbientColor);

	Override.Observe(1);
	assert(Override.IsActive() && Fog().FarMeters == 2400.0f);
	Override.Advance(Now += 1.0, SkyPeriod, LightPeriod, true); // The first step installs a zero blend.
	assert(Fog().FarMeters == 2400.0f);
	Override.Advance(Now + 0.5, SkyPeriod, LightPeriod, true); // Not due.
	assert(Fog().FarMeters == 2400.0f);
	Override.Advance(Now += 1.0, SkyPeriod, LightPeriod, true);
	assert(Near(Fog().NearMeters, 144.0f) && Near(Fog().FarMeters, 2306.0f));
	assert(Fog().Color == 0xff8099b8u); // 128 + 0.88, 160 - 6.4, 192 - 7.68, truncated.
	Override.Observe(0x65); // A sound leaves the fog alone.
	assert(Override.IsActive());

	for (int Step = 0; Step < 60; ++Step)
	{
		Override.Advance(Now += 1.0, SkyPeriod, LightPeriod, true);
	}
	assert(Fog().NearMeters == 0.0f && Fog().FarMeters == 50.0f && Fog().Color == 0xff960000u);
	assert(Near(Ambient().AmbientLevel, 0.6f) && Ambient().AmbientSourceColor == 0xff960000u);
	assert(Ambient().AmbientColor == 0xff5a0000u);

	// A new color starts its blend from the schedule again.
	Override.Observe(4);
	Override.Advance(Now += 1.0, SkyPeriod, LightPeriod, true);
	assert(Fog().Color == Scheduled.Color && Fog().FarMeters == 2400.0f);

	// Clearing takes effect at the next refresh of each.
	Override.Observe(0);
	assert(!Override.IsActive() && Override.HasEffect());
	Override.Advance(Now += 20.0, SkyPeriod, LightPeriod, true);
	assert(!Override.HasEffect() && Fog().FarMeters == 2400.0f && Ambient().AmbientLevel == 0.5f);
}

int main()
{
	TestModes();
	TestBlend();
}
