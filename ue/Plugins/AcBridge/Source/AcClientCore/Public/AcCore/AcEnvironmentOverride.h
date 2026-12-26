#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcDatRegionLighting.h"

#include <cstdint>
#include <optional>

// The server's AdminEnvirons message (re/wire/admin-environs.md): a mode either tints the landscape's fog and ambient
// light, clears that tint, or plays one sound at the listener.
namespace AcCore
{
	struct FEnvironmentTarget
	{
		uint32_t AmbientColor = 0; // ARGB, alpha 0xFF.
		float AmbientLevel = 0.0f;
		uint32_t FogColor = 0; // ARGB, alpha 0xFF.
		float FogFarMeters = 0.0f; // The fog always starts at the viewer.
	};

	/** The fog and light a fog mode blends to; none for the clear mode, a sound or an unknown mode. */
	AC_CORE_API std::optional<FEnvironmentTarget> FindEnvironmentTarget(uint32_t Mode);

	/** The sound type a sound mode plays from the interface sound table, or 0. */
	AC_CORE_API uint32_t FindEnvironmentSoundType(uint32_t Mode);

	/** Blends the region's scheduled light and fog to the server's, a step at each of the region's refresh periods. */
	class FEnvironmentOverride final
	{
	public:
		AC_CORE_API void Observe(uint32_t Mode);
		/** Call while the landscape is loaded. Without scheduled fog the fog refresh has nothing to blend. */
		AC_CORE_API void Advance(double Now, double SkyPeriodSeconds, double LightPeriodSeconds, bool bHasFog);
		AC_CORE_API void ApplyAmbient(FRegionLightingSample& Sample) const;
		AC_CORE_API void ApplyFog(FRegionFogSample& Sample) const;
		/** A fog mode is set: the sky takes the fog too. */
		bool IsActive() const { return Target.has_value(); }
		/** The fog mode's colour (ARGB, alpha 0xFF), or 0 without one. */
		uint32_t GetFogColor() const { return Target ? Target->FogColor : 0u; }
		/** A fog mode is set, or a cleared one still holds until the next refresh. */
		bool HasEffect() const { return Target || Ambient || Fog; }

	private:
		struct FApplied
		{
			FEnvironmentTarget Target;
			float Blend = 0.0f;
		};

		std::optional<FApplied> TakeStep();

		std::optional<FEnvironmentTarget> Target;
		float Blend = 0.0f;
		// What the last refresh of each installed. They stay until the next one, also after the target changes.
		std::optional<FApplied> Ambient;
		std::optional<FApplied> Fog;
		double NextSkyTime = 0.0;
		double NextLightTime = 0.0;
	};
}
