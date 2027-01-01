#pragma once

// Pure presentation math for the ADR 0015 weather-lighting overlay. Keep this
// independent of UE types so compile-time checks cover the values composed by
// UAcWeatherDomain and applied by UAcLightingController.
namespace AcWeatherMath
{
	// Transport the directional field around a nearby absolute-world anchor.
	// With unchanged direction this is zero even if the player moves or rebases.
	constexpr double WindPhaseCorrection(double AnchorX, double AnchorY,
		double PreviousX, double PreviousY, double CurrentX, double CurrentY)
	{
		return AnchorX * (PreviousX - CurrentX) + AnchorY * (PreviousY - CurrentY);
	}

	constexpr float WindTransitionSeconds(float ForcedStrength, float TargetStrength,
		float CurrentStrength, float DirectionDot)
	{
		return ForcedStrength < 0.0f && TargetStrength < CurrentStrength && DirectionDot > 0.0f
			? 18.0f : 3.0f;
	}
	static_assert(WindTransitionSeconds(-1, 0.35f, 1, 0.35f) == 18, "clearing eases over several gusts");
	static_assert(WindTransitionSeconds(-1, 1, 0.35f, 0.35f) == 3, "storm builds promptly");
	static_assert(WindTransitionSeconds(0, 0, 1, 0) == 3, "explicit calm remains responsive");
	static_assert(WindTransitionSeconds(0.35f, 0.35f, 1, 0.35f) == 3, "strength overrides remain responsive");
	static_assert(WindTransitionSeconds(-1, 0.35f, 1, -0.35f) == 3, "reversal remains responsive");
	static_assert(WindTransitionSeconds(-1, 0.35f, 1, 0) == 3, "perpendicular turn is not subsidence");

	constexpr float Clamp01(float Value)
	{
		return Value < 0.0f ? 0.0f : (Value > 1.0f ? 1.0f : Value);
	}

	// The dry breeze's wind strength (ResolveWindStrengths), where the calm cloud speed is set.
	inline constexpr float CalmCloudStrength = 0.35f;

	struct FWindStrengths
	{
		float Weather = 0.0f;
		float Cloud = 0.0f;
	};

	// Resolve target normalized wind strengths for ground weather (WeatherWind) and the
	// cloud deck (CloudWind). Snow's calm drift slows ground wind, snowflakes and foliage,
	// while clouds keep the unblended weather strength across every season (#9917).
	// ClimateWindStrength (>= 0) and ForcedStrength (>= 0) override both.
	constexpr FWindStrengths ResolveWindStrengths(float RainIntensity, bool bStormCapable,
		float SnowWindStrength, float SnowWindBlend, float ClimateWindStrength, float ForcedStrength)
	{
		const float Rain = Clamp01(RainIntensity);
		const float Base = Rain > 0.01f
			? CalmCloudStrength + ((bStormCapable ? 1.0f : 0.65f) - CalmCloudStrength) * Rain
			: CalmCloudStrength;
		const float Blend = Clamp01(SnowWindBlend);
		float Weather = Blend <= 0.0f ? Base
			: (Blend >= 1.0f ? SnowWindStrength : Base + (SnowWindStrength - Base) * Blend);
		float Cloud = Base;
		if (ClimateWindStrength >= 0.0f)
		{
			Weather = ClimateWindStrength;
			Cloud = ClimateWindStrength;
		}
		if (ForcedStrength >= 0.0f)
		{
			const float Forced = Clamp01(ForcedStrength);
			Weather = Forced;
			Cloud = Forced;
		}
		return { Weather, Cloud };
	}

	// Resolve target wind strengths after the weather-effects and cloud-visibility gates (#10621).
	// With weather effects off (quality Off or client EnableWeather off), ground weather wind stays
	// zero while visible clouds keep drifting at CalmCloudStrength, ignoring storm and dust/ash
	// overrides. ForceWindStrength still overrides; hiding clouds (e.g. ac.weather.Enabled 0) stops them.
	constexpr FWindStrengths ResolveGatedWindStrengths(bool bWeatherEnabled, bool bCloudWindAllowed,
		float RainIntensity, bool bStormCapable, float SnowWindStrength, float SnowWindBlend,
		float ClimateWindStrength, float ForcedStrength)
	{
		if (bWeatherEnabled)
		{
			FWindStrengths Strengths = ResolveWindStrengths(
				RainIntensity, bStormCapable, SnowWindStrength, SnowWindBlend,
				ClimateWindStrength, ForcedStrength);
			if (!bCloudWindAllowed)
			{
				Strengths.Cloud = 0.0f;
			}
			return Strengths;
		}
		if (!bCloudWindAllowed)
		{
			return { 0.0f, 0.0f };
		}
		const float Cloud = ForcedStrength >= 0.0f ? Clamp01(ForcedStrength) : CalmCloudStrength;
		return { 0.0f, Cloud };
	}
	static_assert(ResolveWindStrengths(0.0f, false, 0.08f, 0.0f, -1.0f, -1.0f).Cloud == 0.35f,
		"dry non-snow cloud wind uses dry base strength");
	static_assert(ResolveWindStrengths(0.0f, false, 0.08f, 1.0f, -1.0f, -1.0f).Cloud == 0.35f,
		"dry snow cloud wind keeps dry base strength");
	static_assert(ResolveWindStrengths(0.0f, false, 0.08f, 1.0f, -1.0f, -1.0f).Weather == 0.08f,
		"dry snow ground wind keeps snow calm");
	static_assert(ResolveWindStrengths(0.0f, false, 0.08f, 1.0f, 0.55f, -1.0f).Cloud == 0.55f &&
		ResolveWindStrengths(0.0f, false, 0.08f, 1.0f, 0.55f, -1.0f).Weather == 0.55f,
		"climate wind override applies to both weather and cloud wind");
	static_assert(ResolveWindStrengths(0.0f, false, 0.08f, 1.0f, 0.55f, 0.0f).Cloud == 0.0f &&
		ResolveWindStrengths(0.0f, false, 0.08f, 1.0f, 0.55f, 0.0f).Weather == 0.0f,
		"forced wind override applies to both weather and cloud wind");
	static_assert(ResolveGatedWindStrengths(false, true, 1.0f, true, 0.08f, 1.0f, 0.9f, -1.0f).Weather == 0.0f &&
		ResolveGatedWindStrengths(false, true, 1.0f, true, 0.08f, 1.0f, 0.9f, -1.0f).Cloud == CalmCloudStrength,
		"weather off zeroes ground wind and keeps visible clouds at calm dry strength");
	static_assert(ResolveGatedWindStrengths(false, true, 1.0f, true, 0.08f, 0.0f, -1.0f, 0.0f).Cloud == 0.0f,
		"ForceWindStrength=0 stills clouds even when weather is off");
	static_assert(ResolveGatedWindStrengths(false, false, 0.0f, false, 0.08f, 0.0f, -1.0f, -1.0f).Cloud == 0.0f,
		"hidden clouds stay still");

	constexpr float CloudShadow(float Coverage, float RainIntensity, bool bStorm)
	{
		return Clamp01(Coverage * 0.28f + RainIntensity * 0.22f + (bStorm ? 0.12f : 0.0f));
	}

	// The time-of-day haze layer (day or night anchor) blended into the weather fog: Haze is
	// the fraction of the combined density the haze adds over the weather fog.
	constexpr float HazeFogStart(float WeatherStart, float HazeStart, float HazeDensity, float Haze)
	{
		return HazeDensity > 0.0f ? WeatherStart + (HazeStart - WeatherStart) * Clamp01(Haze) : WeatherStart;
	}

	// Beyond the High 15x15-landblock ground window (~2.2 km corner) and its horizon ring, but
	// before the 3-7 km cloud base and 200 km moon sprites. A 100 km cutoff
	// spared the moon discs while still blacking out the clouds below them. The live cutoff
	// follows the ground window (AcGroundWindow::SkyFogCutoffCm): this one, or past a larger ring.
	inline constexpr float SkyFogCutoffCm = 250000.0f;

	// The client's fog_far is where its fog turns opaque, not where fog ends: a UE cutoff
	// there would leave every ridge between fog_far and the ground window unfogged.
	// Cut the weather fog off only past the ground window, so the sky stays clear.
	constexpr float WeatherFogCutoff(float FogFarCm, bool bFloorActive, float SkyCutoffCm = SkyFogCutoffCm)
	{
		return FogFarCm > 0.0f || bFloorActive ? (FogFarCm > SkyCutoffCm ? FogFarCm : SkyCutoffCm) : 0.0f;
	}
	static_assert(WeatherFogCutoff(110000, false) == SkyFogCutoffCm, "rain fog covers ridges past fog_far");
	static_assert(WeatherFogCutoff(400000, false) == 400000, "a fog_far past the ground window keeps it");
	static_assert(WeatherFogCutoff(0, true) == SkyFogCutoffCm, "a rain/overcast floor keeps the sky clear");
	static_assert(WeatherFogCutoff(0, false) == 0, "no weather fog leaves no cutoff");

	constexpr float HazeFogCutoff(float WeatherCutoff, float HazeDensity, float Haze, float ClimateHaze,
		float SkyCutoffCm = SkyFogCutoffCm)
	{
		return ClimateHaze > 0.001f ? 0.0f :
			(WeatherCutoff > 0.0f ? WeatherCutoff + (SkyCutoffCm - WeatherCutoff) * Clamp01(Haze) :
				(HazeDensity > 0.0f && Haze > 0.0f ? SkyCutoffCm : 0.0f));
	}
	static_assert(HazeFogStart(3500, 20000, 0, 0) == 3500, "disabled night haze retains weather start");
	static_assert(HazeFogStart(3500, 20000, 0.04f, 1) == 20000, "clear night protects nearby gameplay");
	static_assert(HazeFogStart(3500, 20000, 0.04f, 0.999f) > 19980,
		"weather onset does not jump the night boundary toward the camera");
	static_assert(HazeFogStart(3500, 20000, 0.04f, 0) == 3500, "dominant weather retains its near start");
	static_assert(HazeFogStart(20000, 3500, 0.04f, 0) == 20000, "a dormant haze anchor leaves the weather start");
	static_assert(HazeFogCutoff(0, 0.04f, 0, 0) == 0, "a dormant haze anchor leaves the weather cutoff");
	static_assert(HazeFogCutoff(110000, 0.04f, 1, 0) == 250000,
		"night haze excludes sky even when rain fog is present");
	static_assert(HazeFogCutoff(110000, 0.04f, 0, 0) == 110000,
		"weather-dominant dusk/dawn retains its cutoff without a jump");
	static_assert(HazeFogCutoff(110000, 0.04f, 0.5f, 0) == 180000, "mixed fog interpolates the cutoff");
	static_assert(HazeFogCutoff(110000, 0, 0, 0) == 110000, "disabled night haze retains weather cutoff");
	static_assert(HazeFogCutoff(110000, 0.04f, 1, 1) == 0, "snow and climate haze retain sky coverage");

	constexpr float SnowStormAtmosphere(float SnowIntensity)
	{
		const float Heavy = Clamp01((SnowIntensity - 0.5f) * 2.0f);
		return Heavy * Heavy * (3.0f - 2.0f * Heavy);
	}
	static_assert(SnowStormAtmosphere(0.0f) == 0.0f, "other precipitation leaves the sky unchanged");
	static_assert(SnowStormAtmosphere(0.4f) == 0.0f, "light snowfall retains the ordinary sky");
	static_assert(SnowStormAtmosphere(0.75f) == 0.5f, "heavy snow builds the overcast gradually");
	static_assert(SnowStormAtmosphere(1.0f) == 1.0f, "full snowfall reaches the blizzard atmosphere");

	// The accepted heavy storm cloud speed, at strength 1.
	inline constexpr float StormCloudSpeedCmPerSec = 20000.0f;
	// Between these CloudTravelScale is never negative and the speed never falls as the wind rises.
	inline constexpr float MinCalmCloudSpeedMPerSec = 24.5f;
	inline constexpr float MaxCalmCloudSpeedMPerSec = 115.0f;

	// Cloud speed in cm/s per unit of wind strength, to multiply by the wind vector: speed is
	// Linear * S + (Storm - Linear) * S^2, the one curve through still at 0, the calm speed at the
	// dry breeze and the storm speed at 1. A calm speed of 24.5 m/s is the pure square.
	constexpr float CloudTravelScale(float Strength, float CalmSpeedMPerSec)
	{
		const float Calm = 100.0f * (CalmSpeedMPerSec < MinCalmCloudSpeedMPerSec ? MinCalmCloudSpeedMPerSec
			: (CalmSpeedMPerSec > MaxCalmCloudSpeedMPerSec ? MaxCalmCloudSpeedMPerSec : CalmSpeedMPerSec));
		const float Linear = (Calm / CalmCloudStrength - StormCloudSpeedCmPerSec * CalmCloudStrength) /
			(1.0f - CalmCloudStrength);
		return Linear + (StormCloudSpeedCmPerSec - Linear) * Clamp01(Strength);
	}

	// How fast the clouds' own billows change, per second: the wind squared, whatever speed they travel at.
	constexpr float CloudDetailRate(float Strength)
	{
		return 0.008f * Clamp01(Strength) * Clamp01(Strength);
	}

	constexpr float CloudStormBreakup(float RainIntensity, bool bStorm)
	{
		return bStorm ? 0.45f * Clamp01(RainIntensity) : 0.0f;
	}

	static_assert(CloudStormBreakup(1.0f, false) == 0.0f, "ordinary rain retains authored coverage");
	static_assert(CloudStormBreakup(1.0f, true) == 0.45f, "storm retains accepted openings");

	constexpr float SkylightMultiplier(float CloudShadowAmount)
	{
		return 1.0f - Clamp01(CloudShadowAmount) * 0.24f;
	}

	constexpr float SunDesaturation(float Coverage, float RainIntensity)
	{
		return Clamp01(Coverage * 0.18f + RainIntensity * 0.32f);
	}

	constexpr float ExposureOffset(float Coverage, float RainIntensity, bool bStorm)
	{
		return -(Coverage * 0.08f + RainIntensity * 0.14f + (bStorm ? 0.08f : 0.0f));
	}

	constexpr float ColorGradeWeight(float Coverage, float RainIntensity)
	{
		return Clamp01(Coverage * 0.12f + RainIntensity * 0.18f);
	}

	constexpr float LightningExposure(float Envelope, bool bReduced)
	{
		return Clamp01(Envelope) * (bReduced ? 0.35f : 1.15f);
	}

	constexpr float ThunderDelaySeconds(float DistanceMeters)
	{
		return DistanceMeters <= 0.0f ? 0.0f : DistanceMeters / 343.0f;
	}

	constexpr unsigned int Mix32(unsigned int Value)
	{
		Value ^= Value >> 16;
		Value *= 0x7feb352du;
		Value ^= Value >> 15;
		Value *= 0x846ca68bu;
		return Value ^ (Value >> 16);
	}

	constexpr float LightningUnit(unsigned int WeatherEpoch, unsigned int EventIndex, unsigned int Salt)
	{
		return static_cast<float>(Mix32(WeatherEpoch ^ (EventIndex * 0x9e3779b9u) ^ Salt) & 0x00ffffffu) /
			static_cast<float>(0x01000000u);
	}

	constexpr float LightningIntervalSeconds(unsigned int WeatherEpoch, unsigned int EventIndex)
	{
		return 8.0f + LightningUnit(WeatherEpoch, EventIndex, 0x494e5456u) * 14.0f;
	}

	constexpr float LightningDistanceMeters(unsigned int WeatherEpoch, unsigned int EventIndex)
	{
		return 300.0f + LightningUnit(WeatherEpoch, EventIndex, 0x44495354u) * 1100.0f;
	}

	static_assert(CloudShadow(0.0f, 0.0f, false) == 0.0f, "clear weather leaves sunlight unchanged");
	static_assert(SkylightMultiplier(0.0f) == 1.0f, "clear weather leaves ambient unchanged");
	static_assert(LightningExposure(1.0f, true) == 0.35f, "reduced flashes stay within the ADR limit");
	static_assert(LightningExposure(0.0f, false) == 0.0f, "idle lightning has no exposure contribution");
	static_assert(ThunderDelaySeconds(343.0f) == 1.0f, "thunder delay follows the speed of sound");
	static_assert(LightningIntervalSeconds(17u, 0u) == LightningIntervalSeconds(17u, 0u),
		"the first deadline repeats exactly for an epoch");
	static_assert(LightningIntervalSeconds(17u, 1u) == LightningIntervalSeconds(17u, 1u),
		"subsequent deadlines repeat exactly for an epoch and event index");
	static_assert(LightningIntervalSeconds(17u, 0u) != LightningIntervalSeconds(17u, 1u),
		"event indices produce a sequence rather than one repeated interval");
	static_assert(LightningDistanceMeters(17u, 0u) >= 300.0f && LightningDistanceMeters(17u, 0u) < 1400.0f,
		"deterministic bolt distance stays within the authored range");

	// The one breeze of every enclosed cell, whatever the weather outside. Each cycle holds the
	// last heading, then swings to the next one at a hashed moment, so the turns come irregularly.
	inline constexpr double DungeonBreezeCycleSeconds = 60.0;
	inline constexpr double DungeonBreezeSwingSeconds = 20.0;
	// A storm outside eases into the breeze this fast, not over a weather subsidence's 18 seconds.
	inline constexpr float DungeonBreezeResponseSeconds = 3.0f;

	struct FDungeonBreeze
	{
		float HeadingDegrees = 0.0f;
		float Strength = 0.0f;
	};

	constexpr double DungeonBreezeUnit(long long Cycle, unsigned int Salt)
	{
		return static_cast<double>(Mix32(static_cast<unsigned int>(Cycle) * 0x9e3779b9u ^ Salt) & 0x00ffffffu) /
			static_cast<double>(0x01000000u);
	}

	// Stepping by about the golden angle never repeats a look and always turns far enough to read
	// as a change. Unwrapped, so a swing is a plain interpolation that never passes through calm.
	constexpr double DungeonBreezeHeading(long long Cycle)
	{
		return static_cast<double>(Cycle) * 137.5 + (DungeonBreezeUnit(Cycle, 0x48454144u) - 0.5) * 60.0;
	}

	// Strength wanders a sixth either side of Centre, so 0.3 stays within 0.25 to 0.35.
	constexpr double DungeonBreezeStrength(long long Cycle, float Centre)
	{
		return Centre * (1.0 + (DungeonBreezeUnit(Cycle, 0x42524545u) * 2.0 - 1.0) / 6.0);
	}

	constexpr FDungeonBreeze DungeonBreeze(double Seconds, float Centre)
	{
		const double Clock = Seconds > 0.0 ? Seconds : 0.0;
		const long long Cycle = static_cast<long long>(Clock / DungeonBreezeCycleSeconds);
		const double Start = DungeonBreezeUnit(Cycle, 0x54494d45u) * (DungeonBreezeCycleSeconds - DungeonBreezeSwingSeconds);
		const double Into = Clock - static_cast<double>(Cycle) * DungeonBreezeCycleSeconds;
		const double Raw = (Into - Start) / DungeonBreezeSwingSeconds;
		const double Linear = Raw < 0.0 ? 0.0 : (Raw > 1.0 ? 1.0 : Raw);
		const double Swing = Linear * Linear * (3.0 - 2.0 * Linear);
		const double Heading = DungeonBreezeHeading(Cycle - 1) +
			(DungeonBreezeHeading(Cycle) - DungeonBreezeHeading(Cycle - 1)) * Swing;
		const double Strength = DungeonBreezeStrength(Cycle - 1, Centre) +
			(DungeonBreezeStrength(Cycle, Centre) - DungeonBreezeStrength(Cycle - 1, Centre)) * Swing;
		const double Turns = static_cast<double>(static_cast<long long>(Heading / 360.0)) - (Heading < 0.0 ? 1.0 : 0.0);
		return {static_cast<float>(Heading - Turns * 360.0), static_cast<float>(Strength)};
	}
	static_assert(DungeonBreeze(59.999, 0.3f).HeadingDegrees - DungeonBreeze(60.0, 0.3f).HeadingDegrees < 0.01f &&
		DungeonBreeze(60.0, 0.3f).HeadingDegrees - DungeonBreeze(59.999, 0.3f).HeadingDegrees < 0.01f,
		"a cycle ends on the heading the next one starts from");
	static_assert(DungeonBreezeHeading(1) - DungeonBreezeHeading(0) >= 77.0 &&
		DungeonBreezeHeading(2) - DungeonBreezeHeading(1) >= 77.0 &&
		DungeonBreezeHeading(3) - DungeonBreezeHeading(2) >= 77.0, "every swing turns far enough to read");
	static_assert(DungeonBreeze(0.0, 0.3f).HeadingDegrees >= 0.0f && DungeonBreeze(0.0, 0.3f).HeadingDegrees < 360.0f &&
		DungeonBreeze(100000.0, 0.3f).HeadingDegrees >= 0.0f && DungeonBreeze(100000.0, 0.3f).HeadingDegrees < 360.0f,
		"the heading stays a heading however long the session runs");
	static_assert(DungeonBreeze(1234.0, 0.3f).Strength >= 0.25f && DungeonBreeze(1234.0, 0.3f).Strength <= 0.35f,
		"the breeze stays about its centre");
	static_assert(DungeonBreeze(1234.0, 0.0f).Strength == 0.0f, "a zero centre is still air");
	static_assert(DungeonBreeze(-5.0, 0.3f).Strength >= 0.25f, "a clock before zero still has a breeze");

	constexpr float RainbowSmoothStep(float Edge0, float Edge1, float Value)
	{
		const float Denom = Edge1 - Edge0;
		const float T = Denom > 0.0f ? Clamp01((Value - Edge0) / Denom) : (Value >= Edge1 ? 1.0f : 0.0f);
		return T * T * (3.0f - 2.0f * T);
	}

	// Physical rainbow sun-elevation gate from sin(elevation) (#9068):
	// Primary bow sits 42 deg around the antisolar axis (-SunDir), so its apex is (42 - elev) above
	// the horizon. Naturally absent below ~1.5 deg (night/horizon, sin=0.026) and above ~41.5 deg
	// (high noon, sin=0.663); strongest across golden-hour to mid-afternoon (~7.5..28 deg).
	constexpr float RainbowElevationWeight(float SunSinElevation)
	{
		const float Rise = RainbowSmoothStep(0.026f, 0.130f, SunSinElevation);
		const float Fall = 1.0f - RainbowSmoothStep(0.470f, 0.663f, SunSinElevation);
		return Rise * Fall;
	}

	// Moisture gate for rainbows: earned during active passing warm showers (peaking in light/moderate
	// rain, tapering in dense storm cores) and during the ~120 s clearing tail right after rain stops.
	constexpr float RainbowMoistureWeight(float RainIntensity, float RecentRainTail, bool bStormCapable)
	{
		const float ActiveIn = RainbowSmoothStep(0.06f, 0.28f, RainIntensity);
		const float StormSuppression = bStormCapable
			? 1.0f - 0.60f * RainbowSmoothStep(0.70f, 0.98f, RainIntensity)
			: 1.0f;
		const float ActiveWeight = ActiveIn * StormSuppression;
		const float TailWeight = Clamp01(RecentRainTail);
		return ActiveWeight > TailWeight ? ActiveWeight : TailWeight;
	}

	// Master rainbow strength before per-pixel volumetric sun-break and rain-curtain modulation.
	// ForcedRainbow < 0 uses automatic gating; ForcedRainbow >= 0 overrides moisture/night while
	// still respecting physical sun elevation (< 42 deg so the antisolar cone rises above the horizon).
	constexpr float RainbowBaseStrength(float SunSinElevation, float NightBlend,
		float RainIntensity, float RecentRainTail, bool bStormCapable, float ForcedRainbow)
	{
		const float Elev = RainbowElevationWeight(SunSinElevation);
		if (ForcedRainbow >= 0.0f)
		{
			return Clamp01(ForcedRainbow) * Elev;
		}
		const float Day = Clamp01(1.0f - Clamp01(NightBlend) * 1.4f);
		return Day * Elev * RainbowMoistureWeight(RainIntensity, RecentRainTail, bStormCapable);
	}

	// Faint reversed-order 51 deg secondary bow emerges only when primary conditions are strong.
	constexpr float RainbowSecondaryWeight(float PrimaryStrength)
	{
		return RainbowSmoothStep(0.38f, 0.85f, PrimaryStrength);
	}

	static_assert(RainbowElevationWeight(0.0f) == 0.0f, "no rainbow when sun is at or below horizon");
	static_assert(RainbowElevationWeight(0.30f) == 1.0f, "full rainbow eligibility at ~17 deg sun elevation");
	static_assert(RainbowElevationWeight(0.70f) == 0.0f, "no rainbow at high noon (>42 deg sun)");
	static_assert(RainbowBaseStrength(0.30f, 1.0f, 0.6f, 0.0f, false, -1.0f) == 0.0f, "no rainbow at night");
	static_assert(RainbowBaseStrength(0.30f, 0.0f, 0.0f, 0.0f, false, -1.0f) == 0.0f, "no rainbow in dry clear air");
	static_assert(RainbowBaseStrength(0.30f, 0.0f, 0.0f, 0.8f, false, -1.0f) > 0.7f, "post-rain clearing tail sustains rainbow");
	static_assert(RainbowBaseStrength(0.30f, 0.0f, 0.0f, 0.0f, false, 1.0f) == 1.0f, "forced rainbow overrides moisture at low sun");
	static_assert(RainbowSecondaryWeight(0.2f) == 0.0f, "faint bows stay single");
	static_assert(RainbowSecondaryWeight(0.9f) == 1.0f, "strong bows earn faint secondary");
}
