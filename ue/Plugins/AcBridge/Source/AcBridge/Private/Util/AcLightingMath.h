#pragma once

// Pure boundary math for the visual-sky response. Keep this independent of UE types so
// the compile-time checks cover the exact functions used by AcLightingController.
namespace AcLightingMath
{
	constexpr float Clamp(float Value, float Min, float Max)
	{
		return Value < Min ? Min : (Value > Max ? Max : Value);
	}

	constexpr float SmoothUnit(float Value)
	{
		const float T = Clamp(Value, 0.0f, 1.0f);
		return T * T * (3.0f - 2.0f * T);
	}

	// The same low sun rises in the morning. Use the clock only to select the
	// afternoon, then let the actual elevation (sine) and night blend time dusk.
	constexpr float ClearAfternoon(float DayFraction, float CloudCoverage)
	{
		return SmoothUnit((DayFraction - 0.5625f) / 0.12f) * SmoothUnit((0.56f - CloudCoverage) / 0.4f);
	}

	constexpr float LastSun(float SunHeight, float NightBlend)
	{
		return SmoothUnit((0.72f - SunHeight) / 0.36f) * (1.0f - NightBlend);
	}
	static_assert(ClearAfternoon(0.32f, 0.05f) == 0.0f); // dawn
	static_assert(ClearAfternoon(0.84f, 0.05f) == 1.0f && ClearAfternoon(0.84f, 0.58f) == 0.0f);
	static_assert(LastSun(0.8f, 0.0f) == 0.0f && LastSun(0.52f, 0.0f) > 0.0f);
	static_assert(LastSun(0.28f, 0.0f) == 1.0f && LastSun(0.0f, 1.0f) == 0.0f);

	// GameSky::UseTime's Transparent rule for a realized sky object (re/offsets/weather.md):
	// -1 is the DAT's "leave opaque" sentinel, [0, 99) a translucency percentage, and anything
	// else (99..100, other negatives) is not drawn. Returns the draw opacity; 0 = hidden.
	constexpr float CelestialOpacity(float Transparent)
	{
		return Transparent == -1.0f ? 1.0f
			: (Transparent >= 0.0f && Transparent < 99.0f) ? 1.0f - Transparent * 0.01f : 0.0f;
	}
	static_assert(CelestialOpacity(-1.0f) == 1.0f, "the opaque sentinel draws in full");
	static_assert(CelestialOpacity(0.0f) == 1.0f, "a fully visible keyframe draws in full");
	static_assert(CelestialOpacity(70.0f) > 0.2999f && CelestialOpacity(70.0f) < 0.3001f,
		"the stars' dawn keyframe (Transparent 70) draws at 30%");
	static_assert(CelestialOpacity(99.0f) == 0.0f, "99 and above is not drawn");
	static_assert(CelestialOpacity(100.0f) == 0.0f, "the stars' daytime keyframe hides them");
	static_assert(CelestialOpacity(-0.5f) == 0.0f, "a negative that is not the sentinel hides");

	constexpr float SkyFactor(float DayBlend, float NightFloor)
	{
		const float Day = Clamp(DayBlend, 0.0f, 1.0f);
		return Clamp(Day * Day, Clamp(NightFloor, 0.0f, 1.0f), 1.0f);
	}

	constexpr float NightCloudScale(float NightBlend, float FullNightScale)
	{
		return 1.0f + (Clamp(FullNightScale, 0.0f, 16.0f) - 1.0f) * Clamp(NightBlend, 0.0f, 1.0f);
	}
	static_assert(NightCloudScale(0, 4) == 1, "cloud tuning leaves daytime unchanged");
	static_assert(NightCloudScale(0.5f, 4) == 2.5f, "cloud lighting fades through dusk");
	static_assert(NightCloudScale(1, 4) == 4, "night reaches the cloud lighting dial");
	static_assert(NightCloudScale(1, 1) == 1, "default cloud lighting is unchanged");

	// The clouds' scattered-light multiplier that keeps them lit at the legacy sky scale
	// while the atmosphere light itself runs at SkyScale. The sky's rebased night anchor
	// drops the atmosphere light ~15x below the old level, and UE's volumetric clouds are
	// lit only by the atmosphere lights, so without this they vanish against the night sky.
	// A dark atmosphere light (0) has nothing to scale.
	constexpr float CloudLightCompensation(float LegacySkyScale, float SkyScale)
	{
		return SkyScale > 0.0f ? Clamp(LegacySkyScale / SkyScale, 0.0f, 64.0f) : 1.0f;
	}
	static_assert(CloudLightCompensation(1.0f, 1.0f) == 1.0f, "full day is unchanged");
	static_assert(CloudLightCompensation(0.25f, 0.025f) > 9.99f &&
		CloudLightCompensation(0.25f, 0.025f) < 10.01f, "night restores the legacy cloud light");
	static_assert(CloudLightCompensation(0.25f, 0.0f) == 1.0f, "a dark atmosphere light is left alone");
	static_assert(CloudLightCompensation(1.0f, 0.001f) == 64.0f, "the multiplier stays bounded");

	constexpr float NightElevationDeg(float DayBlend, float FullNightElevationDeg)
	{
		return Clamp(FullNightElevationDeg, 0.0f, 90.0f) *
			(1.0f - Clamp(DayBlend, 0.0f, 1.0f));
	}

	// The atmosphere-sun intensity scale, weather composed. The lightning flash ADDS outside
	// the day/night SkyFactor product: inside it, the night floor (~0.02) multiplied the whole
	// flash away and a night strike lit nothing in the sky (weather checklist 3a). At full day
	// (SkyFactor 1) this is algebraically identical to the old SkyFactor * (1 - 0.12C + 0.55E)
	// composition, so the validated day look is unchanged.
	constexpr float SkyIntensityScale(
		float DayBlend, float NightFloor, float CloudShadow, float LightningEnvelope)
	{
		return SkyFactor(DayBlend, NightFloor) *
			(1.0f - Clamp(CloudShadow, 0.0f, 1.0f) * 0.12f) +
			Clamp(LightningEnvelope, 0.0f, 1.0f) * 0.55f;
	}

	// Rebased moon blend (issue #1009 s5 night shadows). The client never publishes a sun
	// scale below its authored night floor (~0.215 measured), so a plain 1-DayBlend tops out
	// around 0.57 and the residual sun term drowns ac.MoonLux. Map [NightRef..DayRef] to
	// [1..0] so authored night is blend 1 and ac.MoonLux honestly owns the night directional.
	constexpr float MoonBlend(float SunScale, float DayRef, float NightRef)
	{
		return DayRef <= NightRef
			? 0.0f
			: Clamp((DayRef - SunScale) / (DayRef - NightRef), 0.0f, 1.0f);
	}

	// Moon-light elevation normalisation (issue #1476). Flat-ground irradiance from a
	// directional scales with the sine of its elevation, so the same lux from a 40 deg moon
	// lands ~1.5x harder than from the fixed 25 deg night lift the night anchors were tuned
	// at, and night brightness swung through the night as the moons rose and set. Scale the
	// light by sin(reference) / sin(moon) so ac.MoonLux means the validated flat-ground level
	// at any moon height. All three inputs are sines (a unit direction's Z): the reference
	// elevation (ac.SkyNightElevationDeg -- the no-moon fallback sits exactly there, so it is
	// scale 1 and the two paths meet without a step), the moon, and the lifted minimum
	// (ac.MoonLightMinElevationDeg). The denominator is floored at that minimum and at ~3 deg
	// so a degenerate cvar can never blow the light up; a non-positive reference disables it.
	constexpr float MoonElevationScale(float RefZ, float MoonZ, float MinZ)
	{
		constexpr float FloorZ = 0.05f; // sin(~3 deg)
		if (RefZ <= 0.0f)
		{
			return 1.0f;
		}
		const float Den = MoonZ > MinZ ? MoonZ : MinZ;
		return RefZ / (Den > FloorZ ? Den : FloorZ);
	}

	// Remastered moon phases (issue #1478). The client places every celestial body by a
	// sky-arc angle that sweeps linearly from MinAngle to MaxAngle across the body's authored
	// fraction-of-day window [BeginTime, EndTime] (RegionDesc SkyObject keyframes, pinned in
	// re/offsets/weather.md "Celestial bodies"; the live samples there sit within ~1 deg of
	// this line). A moon's published arc therefore encodes the client's day fraction, and the
	// day fraction gives the sun's arc even at night, when the sun body is filtered out of
	// the live array: inside the sun's window its own line, outside it a second line from
	// the setting angle back round to the rising angle + 360 over the night, so the sun
	// passes under the world continuously (periodic, no step at the window edges).
	constexpr float DayFractionFromArc(
		float ArcDeg, float MinAngle, float MaxAngle, float BeginTime, float EndTime)
	{
		const float Span = MaxAngle - MinAngle;
		if (Span <= 0.0f || EndTime <= BeginTime)
		{
			return BeginTime;
		}
		return BeginTime + (ArcDeg - MinAngle) / Span * (EndTime - BeginTime);
	}
	constexpr float SunArcDeg(
		float DayFraction, float MinAngle, float MaxAngle, float BeginTime, float EndTime)
	{
		const float Window = EndTime - BeginTime;
		if (Window <= 0.0f || Window >= 1.0f)
		{
			return MinAngle;
		}
		float T = DayFraction - static_cast<float>(static_cast<int>(DayFraction));
		if (T < 0.0f) { T += 1.0f; }
		if (T >= BeginTime && T <= EndTime)
		{
			return MinAngle + (MaxAngle - MinAngle) * (T - BeginTime) / Window;
		}
		// Night: from EndTime (MaxAngle) forward to BeginTime + 1 (MinAngle + 360).
		const float Night = 1.0f - Window;
		const float Since = T > EndTime ? T - EndTime : T + 1.0f - EndTime;
		return MaxAngle + (MinAngle + 360.0f - MaxAngle) * Since / Night;
	}
	// The scale that lets a light at height ToZ (the sine of its elevation) light flat ground as the same light
	// would from FromZ. Floored at ~3 deg like MoonElevationScale.
	constexpr float FlatGroundScale(float FromZ, float ToZ)
	{
		return (FromZ > 0.0f ? FromZ : 0.0f) / (ToZ > 0.05f ? ToZ : 0.05f);
	}
	static_assert(FlatGroundScale(0.5f, 0.5f) == 1.0f, "the same height is unscaled");
	static_assert(FlatGroundScale(0.25f, 0.5f) == 0.5f, "a low sun counts for half from twice its height");
	// Whether the sky's clock moved further between two ticks than play ever runs it: 0.0015 of a day is
	// 11 s of the 7620 s day, in which no body moves 3 degrees (FAcGroundLightBody::Continues). Midnight wraps.
	constexpr bool HasClockJumped(float FromDayFraction, float ToDayFraction)
	{
		const float Moved = ToDayFraction > FromDayFraction
			? ToDayFraction - FromDayFraction : FromDayFraction - ToDayFraction;
		return (Moved > 0.5f ? 1.0f - Moved : Moved) > 0.0015f;
	}
	static_assert(!HasClockJumped(0.1f, 0.10001f) && !HasClockJumped(0.9999f, 0.0001f),
		"the running clock never jumps, over midnight either");
	static_assert(HasClockJumped(0.9f, 0.1f) && HasClockJumped(0.2f, 0.1f) && HasClockJumped(0.1f, 0.1025f), "a pinned or changed time does");
	// The fraction of a moon's disc the sun lights as seen from the ground, from the dot of
	// the two unit sky directions (ground -> moon, ground -> sun): opposite the sun is full,
	// beside it new. The observer sits at the sky origin, so the phase angle is the angle
	// between the two directions.
	constexpr float IlluminatedFraction(float MoonDotSun)
	{
		return Clamp((1.0f - MoonDotSun) * 0.5f, 0.0f, 1.0f);
	}
	// The moon-light intensity scale for a phase: a thin crescent still lights the ground
	// at Floor of a full moon so the validated night never collapses to black.
	constexpr float PhaseLightScale(float Illuminated, float Floor)
	{
		const float F = Clamp(Floor, 0.0f, 1.0f);
		return F + (1.0f - F) * Clamp(Illuminated, 0.0f, 1.0f);
	}

	static_assert(SkyFactor(0.0f, 0.02f) == 0.02f, "full night uses the configured floor");
	static_assert(SkyFactor(0.5f, 0.02f) == 0.25f, "half day blend uses quadratic rolloff");
	static_assert(SkyFactor(1.0f, 0.02f) == 1.0f, "full day remains full strength");
	static_assert(SkyFactor(1.0f - MoonBlend(0.25f, 0.5f, 0.215f), 0.017f) == 0.017f,
		"the authored nonzero night sun scale reaches the sky floor");
	static_assert(SkyFactor(1.0f - MoonBlend(0.5f, 0.5f, 0.215f), 0.017f) == 1.0f,
		"rebasing the sky preserves full daytime brightness");
	static_assert(NightElevationDeg(0.0f, 25.0f) == 25.0f, "full night uses the configured lift");
	static_assert(NightElevationDeg(0.5f, 25.0f) == 12.5f, "elevation blends continuously");
	static_assert(NightElevationDeg(1.0f, 25.0f) == 0.0f, "day uses the authored direction");
	static_assert(MoonBlend(0.5f, 0.5f, 0.215f) == 0.0f, "full day keeps the sun term");
	static_assert(MoonBlend(0.215f, 0.5f, 0.215f) == 1.0f, "authored night is full moon");
	static_assert(MoonBlend(0.75f, 1.0f, 0.5f) == 0.5f, "blend is continuous between anchors");
	static_assert(MoonBlend(0.1f, 0.5f, 0.215f) == 1.0f, "below the night floor stays full moon");
	static_assert(MoonBlend(0.3f, 0.2f, 0.4f) == 0.0f, "degenerate anchors disable the blend");
	static_assert(MoonBlend(0.7f, 0.5f, 0.215f) == 0.0f, "above the day anchor stays full sun");
	static_assert(SkyIntensityScale(1.0f, 0.02f, 0.0f, 0.0f) == 1.0f, "clear day is unchanged");
	// 1.0f + 0.55f sits exactly on a float rounding tie, so an exact compare passes or
	// fails with the compiler's floating-point mode (it failed the Development game
	// target while passing the DebugGame editor). The window is about two ulps either
	// side (one ulp at 1.55 is ~1.2e-7): the handful of adjacent representable results
	// that rounding can produce, and nothing a real arithmetic change could hide in.
	static_assert(SkyIntensityScale(1.0f, 0.02f, 0.0f, 1.0f) >= 1.55f - 2.5e-7f
		&& SkyIntensityScale(1.0f, 0.02f, 0.0f, 1.0f) <= 1.55f + 2.5e-7f,
		"the day flash matches the old SkyFactor * (1 + 0.55E) composition");
	static_assert(SkyIntensityScale(0.0f, 0.02f, 0.0f, 1.0f) > 0.5f,
		"a night flash bypasses the SkyFactor floor and actually lights the sky");
	static_assert(SkyIntensityScale(0.0f, 0.02f, 0.0f, 0.0f) == 0.02f,
		"idle night keeps the configured floor");
	static_assert(MoonElevationScale(0.5f, 0.5f, 0.2f) == 1.0f,
		"a moon at the reference elevation is unscaled");
	static_assert(MoonElevationScale(0.5f, 1.0f, 0.2f) == 0.5f,
		"a zenith moon is scaled down to the reference flat-ground level");
	static_assert(MoonElevationScale(0.5f, 0.0f, 0.25f) == 2.0f,
		"a low moon is normalised at its lifted minimum elevation");
	static_assert(MoonElevationScale(0.0f, 0.5f, 0.2f) == 1.0f,
		"no reference elevation disables the normalisation");
	static_assert(MoonElevationScale(0.5f, 0.01f, 0.0f) > 9.99f
		&& MoonElevationScale(0.5f, 0.01f, 0.0f) < 10.01f,
		"a degenerate minimum elevation floors the denominator at ~3 deg");
	// Moon phases (#1478): Alb'arel's authored line is -20..190 deg over day 0..0.23.
	static_assert(DayFractionFromArc(-20.0f, -20.0f, 190.0f, 0.0f, 0.23f) == 0.0f,
		"a moon at its rising angle is at the start of its window");
	static_assert(DayFractionFromArc(190.0f, -20.0f, 190.0f, 0.0f, 0.23f) > 0.2299f
		&& DayFractionFromArc(190.0f, -20.0f, 190.0f, 0.0f, 0.23f) < 0.2301f,
		"a moon at its setting angle is at the end of its window");
	static_assert(DayFractionFromArc(85.0f, -20.0f, 190.0f, 0.0f, 0.23f) > 0.1149f
		&& DayFractionFromArc(85.0f, -20.0f, 190.0f, 0.0f, 0.23f) < 0.1151f,
		"the arc maps linearly to the day fraction");
	static_assert(DayFractionFromArc(50.0f, 0.0f, 0.0f, 0.1f, 0.2f) == 0.1f,
		"a static body (no sweep) reports the start of its window");
	// The sun's authored line is -23..203 deg over day 0.16..0.94.
	static_assert(SunArcDeg(0.16f, -23.0f, 203.0f, 0.16f, 0.94f) == -23.0f,
		"the sun rises at its authored angle at the start of its window");
	static_assert(SunArcDeg(0.94f, -23.0f, 203.0f, 0.16f, 0.94f) > 202.99f
		&& SunArcDeg(0.94f, -23.0f, 203.0f, 0.16f, 0.94f) < 203.01f,
		"the sun sets at its authored angle at the end of its window");
	static_assert(SunArcDeg(0.55f, -23.0f, 203.0f, 0.16f, 0.94f) > 89.99f
		&& SunArcDeg(0.55f, -23.0f, 203.0f, 0.16f, 0.94f) < 90.01f,
		"mid-window is the zenith");
	static_assert(SunArcDeg(0.9999f, -23.0f, 203.0f, 0.16f, 0.94f) > 203.0f
		&& SunArcDeg(0.9999f, -23.0f, 203.0f, 0.16f, 0.94f) < 337.0f,
		"after sunset the sun keeps going under the world");
	static_assert(SunArcDeg(0.0625f, -23.0f, 203.0f, 0.16f, 0.94f) > 270.0f
		&& SunArcDeg(0.0625f, -23.0f, 203.0f, 0.16f, 0.94f) < 337.0f,
		"the authored night phase has the sun past nadir, climbing toward sunrise");
	static_assert(SunArcDeg(0.1599f, -23.0f, 203.0f, 0.16f, 0.94f) > 336.9f
		&& SunArcDeg(0.1599f, -23.0f, 203.0f, 0.16f, 0.94f) < 337.1f,
		"the night line lands on the rising angle (+360) so sunrise is continuous");
	static_assert(SunArcDeg(1.55f, -23.0f, 203.0f, 0.16f, 0.94f) > 89.9f
		&& SunArcDeg(1.55f, -23.0f, 203.0f, 0.16f, 0.94f) < 90.1f,
		"the day fraction wraps");
	static_assert(SunArcDeg(0.5f, -23.0f, 203.0f, 0.5f, 0.5f) == -23.0f,
		"a degenerate window disables the sweep");
	static_assert(IlluminatedFraction(-1.0f) == 1.0f, "opposite the sun is a full moon");
	static_assert(IlluminatedFraction(1.0f) == 0.0f, "beside the sun is a new moon");
	static_assert(IlluminatedFraction(0.0f) == 0.5f, "at right angles is a half moon");
	static_assert(PhaseLightScale(0.0f, 0.35f) == 0.35f, "a new moon lights at the floor");
	static_assert(PhaseLightScale(1.0f, 0.35f) == 1.0f, "a full moon lights in full");
	// Strength multiplier (0..1) for the simulated directional cloud-shadow light function (#8815).
	// Fades smoothly out near horizon grazing angles (where ray projection would stretch),
	// softens under moonlight so night stays legible, and disables when clouds are hidden or empty.
	constexpr float CloudShadowStrength(float SunDirZ, float MoonBlend, float Coverage, bool bVisible, float UserScale)
	{
		if (!bVisible || Coverage <= 0.01f || UserScale <= 0.0f) { return 0.0f; }
		const float ElevT = Clamp((SunDirZ - 0.05f) / 0.19f, 0.0f, 1.0f);
		const float ElevFade = ElevT * ElevT * (3.0f - 2.0f * ElevT);
		const float NightScale = 1.0f - 0.55f * Clamp(MoonBlend, 0.0f, 1.0f);
		const float CovFade = Clamp((Coverage - 0.01f) / 0.08f, 0.0f, 1.0f);
		return Clamp(ElevFade * NightScale * CovFade * UserScale, 0.0f, 1.0f);
	}

	static_assert(PhaseLightScale(0.5f, 0.0f) == 0.5f, "no floor is a plain phase scale");
	static_assert(CloudShadowStrength(0.6f, 0.0f, 0.4f, true, 1.0f) == 1.0f,
		"midday clouds cast full simulated cloud shadow strength");
	static_assert(CloudShadowStrength(0.6f, 0.0f, 0.4f, false, 1.0f) == 0.0f,
		"hidden clouds cast no ground shadow");
	static_assert(CloudShadowStrength(0.03f, 0.0f, 0.4f, true, 1.0f) == 0.0f,
		"grazing horizon sun fades cloud shadows out cleanly");
	static_assert(CloudShadowStrength(0.6f, 1.0f, 0.4f, true, 1.0f) > 0.44f
		&& CloudShadowStrength(0.6f, 1.0f, 0.4f, true, 1.0f) < 0.46f,
		"moonlight softens cloud shadow strength to 45%");
}
