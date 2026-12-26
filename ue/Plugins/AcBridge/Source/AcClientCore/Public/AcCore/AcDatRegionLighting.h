#pragma once

#include "AcCore/AcCoreApi.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace AcCore
{
	class FDatContainer;
	class FEnvironmentOverride;

	struct FRegionLightingSample
	{
		std::array<float, 3> SunDirection{};
		uint32_t SunColor = 0;
		uint32_t AmbientColor = 0;
		uint32_t AmbientSourceColor = 0;
		float AmbientLevel = 0.0f;
		float Phase = 0.0f;
		uint32_t DayGroup = 0;
	};

	struct FRegionDayPhase
	{
		uint32_t DayGroup = 0;
		float Phase = 0.0f;
	};

	struct FRegionFogSample
	{
		float NearMeters = 0.0f;
		float FarMeters = 0.0f;
		uint32_t Color = 0; // ARGB, alpha 0xFF.
	};

	struct FRegionCloudSample
	{
		uint32_t GfxId = 0;
		float Emissive = 0.0f;
		float Diffuse = 0.0f;
	};

	// One realized sky object row, as the retail sky sampler writes it each frame
	// (re/wire/native-region-sky.md). GfxId 0 is the sentinel for an object outside its
	// window that no current-key replacement substitutes.
	struct FRegionSkyRow
	{
		uint32_t GfxId = 0;
		uint32_t PesId = 0;
		uint32_t Properties = 0;
		float Heading = 0.0f;
		float Arc = 0.0f;
		float VelocityX = 0.0f;
		float VelocityY = 0.0f;
		float Transparency = -1.0f;
		float Luminosity = -1.0f;
		float MaxBright = -1.0f;
	};

	// The server's fog leaves these objects (the clouds) out of the sky.
	inline bool IsSkyRowHiddenByFog(const FRegionSkyRow& Row) { return (Row.Properties & 0x2u) != 0; }

	// A body of the celestial cast the retail bridge publishes as AcSky.
	struct FCelestialBody
	{
		uint32_t GfxId = 0;
		float Heading = 0.0f;
		float Arc = 0.0f;
		float Transparency = 0.0f;
	};

	// Rows with a GfxObj, no PhysicsScript, the weather bit clear and finite placement, in row
	// order, at most Capacity of them. Returns the count written.
	AC_CORE_API size_t SelectCelestialBodies(const std::vector<FRegionSkyRow>& Rows, FCelestialBody* OutBodies,
		size_t Capacity);
	// Order-independent signature of the visible bodies (transparency -1 or in [0, 99)); a change
	// marks a rise or set.
	AC_CORE_API uint32_t CelestialVisibleSignature(const FCelestialBody* Bodies, size_t Count);

	// Original View's clear-sky backdrop rows (re/wire/native-region-sky.md#original-view-backdrop):
	// the dome is row 0 when it is a GfxObj with properties bits 0x1 and 0x4 clear; the moving cloud
	// is the first non-hidden GfxObj row with properties 0x2 in the low three bits and a texture velocity.
	struct FSkyBackdropRows
	{
		uint32_t DomeGfxId = 0;
		std::optional<size_t> CloudRow;
	};
	AC_CORE_API FSkyBackdropRows SelectSkyBackdrop(const std::vector<FRegionSkyRow>& Rows);

	// Retail's per-object texture scroll: each tick subtracts one from an offset at or above one,
	// then adds rate * elapsed seconds. Negative offsets keep accumulating; wrap sampling handles them.
	class FSkyTextureScroll final
	{
	public:
		AC_CORE_API void Advance(uint32_t GfxId, float VelocityX, float VelocityY, double Seconds);
		void Reset() { *this = {}; }
		float GetU() const { return U; }
		float GetV() const { return V; }

	private:
		uint32_t GfxId = 0;
		float U = 0.0f;
		float V = 0.0f;
	};

	// The ambient light a surface receives: the source color at the level, each channel capped at full.
	uint32_t ScaleAmbient(uint32_t Color, float Level);

	class FDatRegionLighting final
	{
	public:
		AC_CORE_API bool Load(const FDatContainer& Portal);
		AC_CORE_API bool Decode(const uint8_t* Bytes, size_t Size);
		// An enclosed view uses the last installed sun, or the device default on login.
		AC_CORE_API std::optional<FRegionLightingSample> Sample(double GameTime, bool bEnclosed);
		AC_CORE_API std::optional<FRegionLightingSample> Sample(const FRegionDayPhase& DayPhase, bool bEnclosed);
		// The region calendar's day group and fraction of the day at a synchronized game time.
		AC_CORE_API std::optional<FRegionDayPhase> FindDayPhase(double GameTime) const;
		// No sample where either end of the interval has fog disabled: the renderer keeps its last fog.
		AC_CORE_API std::optional<FRegionFogSample> SampleFog(const FRegionDayPhase& DayPhase) const;
		// The fog the device holds. The server's environment, when given, blends into the scheduled fog.
		AC_CORE_API FRegionFogSample SampleDeviceFog(const FRegionDayPhase& DayPhase, bool bEnclosed,
			const FEnvironmentOverride* Environment = nullptr);
		double GetSkyPeriodSeconds() const { return SkyPeriodSeconds; }
		double GetLightPeriodSeconds() const { return LightPeriodSeconds; }
		// The day group's moving cloud layer, when it has a complete schedule.
		AC_CORE_API std::optional<FRegionCloudSample> SampleCloud(const FRegionDayPhase& DayPhase) const;
		size_t GetDayGroupCount() const { return DayGroups.size(); }
		AC_CORE_API bool HasVisibleWeatherSource(const FRegionDayPhase& DayPhase,
			bool (&IsVisible)(uint32_t GfxId, float Transparency)) const;
		// Every sky object of the day group realized at the phase, in sky-object order. False when the
		// day group or phase has no keyframe interval.
		AC_CORE_API bool SampleSkyRows(const FRegionDayPhase& DayPhase, std::vector<FRegionSkyRow>& OutRows) const;

	private:
		struct FSkySlot
		{
			float Begin = 0.0f;
			float End = 0.0f;
			float BeginAngle = 0.0f;
			float EndAngle = 0.0f;
			float VelocityX = 0.0f;
			float VelocityY = 0.0f;
			uint32_t DefaultGfxId = 0;
			uint32_t PesId = 0;
			uint32_t Properties = 0;
		};

		struct FSkyReplacement
		{
			uint32_t Slot = 0;
			uint32_t GfxId = 0;
			float Rotation = 0.0f;
			float Transparency = -1.0f;
			float Luminosity = -1.0f;
			float MaxBright = -1.0f;
		};

		struct FKeyframe
		{
			float Phase = 0.0f;
			float SunIntensity = 0.0f;
			float Heading = 0.0f;
			float Pitch = 0.0f;
			uint32_t SunColor = 0;
			float AmbientIntensity = 0.0f;
			uint32_t AmbientColor = 0;
			float FogNear = 0.0f;
			float FogFar = 0.0f;
			uint32_t FogColor = 0;
			bool bFogEnabled = false;
			std::vector<FSkyReplacement> Replacements;
		};

		struct FCloudKeyframe
		{
			float Phase = 0.0f;
			float Luminosity = 0.0f;
			float MaxBright = 0.0f;
		};

		struct FDayGroup
		{
			std::vector<FKeyframe> Keys;
			std::vector<FCloudKeyframe> Cloud;
			std::vector<FSkySlot> SkySlots;
			uint32_t CloudGfxId = 0;
		};

		double ZeroTime = 0.0;
		double SkyPeriodSeconds = 0.0;
		double LightPeriodSeconds = 0.0;
		uint32_t ZeroYear = 0;
		float DayLength = 0.0f;
		uint32_t DaysPerYear = 0;
		std::vector<FDayGroup> DayGroups;
		std::array<float, 3> RetainedSunDirection{0.0f, 0.0f, -1.0f};
		uint32_t RetainedSunColor = 0xFFFFFFFFu;
		FRegionFogSample RetainedDeviceFog{0.0f, 1000.0f, 0xFFFFFFFFu};
	};
}
