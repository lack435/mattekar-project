#pragma once

#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include <cmath>
#include "AcWindField.ush"

/**
 * A rigid fixture hanging in a dungeon, swung by the dungeon breeze the foliage feels (#4281). The breeze decides
 * how it hangs and how hard it swings: its heading is the plane of the swing, its strength and the gust fronts of
 * AcWindField.ush passing the fixture (the fronts every plant spring feels) hold a slight downwind lean and feed
 * the swing, which grows with a run of strong fronts and dies back between them. The fixture decides when it
 * swings: a pendulum at its own length's period, a few percent off by placement, with a phase of its own. Driven
 * straight by the fronts, every fixture swung at their one period and two in a room moved in step. Pure: no
 * per-fixture state, so a fixture streaming in picks up mid-swing.
 */
namespace AcHangingSway
{
	/** What MPC_AcWeather carries for it: BiomeWind's XY, WindPhaseOffset's XY and BiomeReducedMotion. */
	struct FWind
	{
		FVector2D Wind = FVector2D::ZeroVector;
		FVector2D PhaseOffset = FVector2D::ZeroVector;
		float Reduced = 0.0f;
	};

	/** The swing about the pivot, radians: Along tips the bottom downwind, Across to the left of it. Direction is
	 *  the wind's heading (world XY, unit), zero in calm. */
	struct FSwing
	{
		float Along = 0.0f;
		float Across = 0.0f;
		FVector2D Direction = FVector2D::ZeroVector;
	};

	/** At most the dungeon breeze's top (ac.weather.DungeonWindStrength 0.3, wandering a sixth either side), whatever
	 *  a forced wind says. */
	inline constexpr float BreezeStrength = 0.35f;
	/** Never more than this either way, radians (about 3 degrees). */
	inline constexpr float MaxAngle = 0.05f;
	/** A front feeds the swing most this long after it passes, s, then its share fades. */
	inline constexpr float FrontFeedSeconds = 3.0f;
	/** Fronts summed into the swing's size: the oldest (24 s back) adds under a percent of its peak, so its
	 *  dropping out never shows. */
	inline constexpr int32 FrontsRemembered = 8;
	/** How far a placement's rate may sit off its pendulum's, either way. */
	inline constexpr float RateSpread = 0.08f;

	/**
	 * How much the passing fronts feed the swing at Phase (AcWindGustFieldPhase at the fixture): their strengths,
	 * each rising to its share FrontFeedSeconds after it arrives and fading after. About the mean front strength
	 * (0.15 to 1), rising through a run of strong fronts. Continuous in time.
	 */
	inline float FrontFeed(float Phase, float StrongFronts)
	{
		const float Fronts = Phase * (1.0f / 6.2831853f);
		const float Latest = AcWindCeil(Fronts);
		// AC_WIND_GUST_PERIOD: one front passes a fixed spot every 3 s.
		const float Since = (Latest - Fronts) * 3.0f;
		float Feed = 0.0f;
		for (int32 Index = 0; Index < FrontsRemembered; ++Index)
		{
			const float Age = Since + Index * 3.0f;
			if (Age <= 0.0f) { continue; }
			float Strength = AcWindFrontStrength(Latest + Index);
			Strength += StrongFronts * (0.5f - 0.5f * Strength);
			const float Share = Age / FrontFeedSeconds;
			Feed += Strength * Share * AcWindExp(1.0f - Share);
		}
		// One front every 3 s, each feeding e * FrontFeedSeconds in all.
		return Feed * 3.0f / (2.7182818f * FrontFeedSeconds);
	}

	/** A placement's own swing: its rate as a share of its pendulum's, and its phases along and across. */
	struct FPlacement
	{
		float Rate = 1.0f;
		float AlongPhase = 0.0f;
		float AcrossPhase = 0.0f;
	};

	/** From where it hangs (absolute XY, cm): stable for the placement, different for its neighbours. */
	inline FPlacement Placement(const FVector2D& AbsolutePivot)
	{
		const float First = static_cast<float>(FMath::Frac(AbsolutePivot.X * 0.0137 + AbsolutePivot.Y * 0.0291));
		const float Second = static_cast<float>(FMath::Frac(AbsolutePivot.X * 0.0071 + AbsolutePivot.Y * 0.0113));
		FPlacement Result;
		Result.Rate = 1.0f - RateSpread + 2.0f * RateSpread * First;
		Result.AlongPhase = 6.2831853f * Second;
		Result.AcrossPhase = 6.2831853f * FMath::Frac(3.0f * First);
		return Result;
	}

	/**
	 * The swing at Time (the world's seconds) of a fixture hanging LengthCm from its pivot at AbsolutePivot
	 * (absolute world XY, cm, so rebases do not move it).
	 */
	inline FSwing Swing(const FWind& Wind, const FVector2D& AbsolutePivot, float LengthCm, float Time)
	{
		FSwing Result;
		const double Size = Wind.Wind.Size();
		if (!FMath::IsFinite(Size) || Size < 0.0001 || Wind.Reduced > 0.999f || AbsolutePivot.ContainsNaN() ||
			!FMath::IsFinite(Time) || !(LengthCm > 0.0f))
		{
			return Result;
		}
		const float Strength = FMath::Min(AcWindClamp(static_cast<float>(Size)), BreezeStrength);
		Result.Direction = Wind.Wind / Size;
		const FVector2D CrossWind{-Result.Direction.Y, Result.Direction.X};
		const float Along = static_cast<float>(FVector2D::DotProduct(AbsolutePivot, Result.Direction) + Wind.PhaseOffset.X);
		const float Across = static_cast<float>(FVector2D::DotProduct(AbsolutePivot, CrossWind) + Wind.PhaseOffset.Y);
		const float Storm = AcWindSmoothStep(0.9f, 1.0f, Strength);
		const float Strong = AcWindStrongFronts(AcWindClamp(Strength / 0.9f), Storm);
		const float Feed = FrontFeed(AcWindGustFieldPhase(Along, Across, Time, Storm), Strong);
		const FPlacement Own = Placement(AbsolutePivot);
		// A pendulum's angular frequency is sqrt(g / L), g 980 cm/s2.
		const float Rate = AcWindSqrt(980.0f / LengthCm) * Own.Rate;
		const float Scale = Strength * (1.0f - AcWindClamp(Wind.Reduced));
		// About half a degree each way at a typical front, a centimetre or two at a short chain's ring: in the
		// Holtburg tavern a degree and a half read as too much.
		const float Lean = 0.01f + 0.025f * Feed;
		const float Sway = 0.05f * Feed;
		Result.Along = FMath::Clamp(Scale * (Lean + Sway * AcWindSin(Rate * Time + Own.AlongPhase)), -MaxAngle, MaxAngle);
		// Across the wind it swings half as far, a little faster, so the ring traces a slowly turning ellipse.
		Result.Across = FMath::Clamp(Scale * 0.5f * Sway * AcWindSin(1.07f * Rate * Time + Own.AcrossPhase), -MaxAngle, MaxAngle);
		return Result;
	}
}
