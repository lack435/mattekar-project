#pragma once

#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include <cmath>
#include "AcWindField.ush"

/**
 * The weather's wind sampled on the CPU as the foliage feels it (AcWindField.ush, MF_AcBiomeMotion): the steady wind
 * and the gust fronts travelling over it. Its inputs are what MPC_AcWeather carries, so a reader of that collection
 * cannot drift from the grass. Shared by the wind debug overlay and the weapon element effects (#3308).
 */
namespace AcWindGust
{
	/** What MPC_AcWeather carries for the wind: BiomeWind's XY (the travel heading scaled by the 0..1 strength),
	 *  WindPhaseOffset's XY and SnowWindBlend. */
	struct FState
	{
		FVector2D Wind = FVector2D::ZeroVector;
		FVector2D PhaseOffset = FVector2D::ZeroVector;
		float SnowBlend = 0.0f;
	};

	/** Air speed at full strength between fronts, cm/s, and what a front's peak adds on top of it. */
	inline constexpr float SteadyAirCmPerSecond = 200.0f;
	inline constexpr float GustAirCmPerSecond = 300.0f;

	inline float SmoothStep(float Edge0, float Edge1, float X)
	{
		const float T = AcWindClamp((X - Edge0) / (Edge1 - Edge0));
		return T * T * (3.0f - 2.0f * T);
	}

	/** How far the wind is into a storm: 0 up to strength 0.9, 1 at full strength. */
	inline float StormAmount(float WindAmount)
	{
		return SmoothStep(0.9f, 1.0f, WindAmount);
	}

	/**
	 * The gust force at one spot, 0 between fronts to about 1 at a strong front's peak: the force every plant spring
	 * feels in MF_AcBiomeMotion, blended into the snow front's pressure by the snow blend. Along and Across are the
	 * spot's rebase-stable coordinates on and across the heading, phase offset included.
	 */
	inline float Force(float Along, float Across, float Time, float WindAmount, float Snow)
	{
		const float Storm = StormAmount(WindAmount);
		const float StrongFronts = AcWindStrongFronts(SmoothStep(0.2f, 0.9f, WindAmount), Storm);
		const float Gust = AcWindGustForce(AcWindGustFieldPhase(Along, Across, Time, Storm), StrongFronts);
		return Snow > 0.0f ? FMath::Lerp(Gust, AcWindSnowDrive(Along, Across, Time), Snow) : Gust;
	}

	/**
	 * The air's velocity at AbsoluteXY (cm, absolute world XY, so rebases do not move the field) at Time (the world's
	 * seconds), cm/s and horizontal: downwind at the steady speed scaled by the strength, rising with each passing
	 * front. Zero in calm.
	 */
	inline FVector AirVelocity(const FState& State, const FVector2D& AbsoluteXY, float Time)
	{
		const double Size = State.Wind.Size();
		if (!FMath::IsFinite(Size) || Size < 0.0001 || AbsoluteXY.ContainsNaN() || !FMath::IsFinite(Time))
		{
			return FVector::ZeroVector;
		}
		const float WindAmount = AcWindClamp(static_cast<float>(Size));
		const FVector2D Direction = State.Wind / Size;
		const FVector2D CrossWind{-Direction.Y, Direction.X};
		const float Along = static_cast<float>(FVector2D::DotProduct(AbsoluteXY, Direction) + State.PhaseOffset.X);
		const float Across = static_cast<float>(FVector2D::DotProduct(AbsoluteXY, CrossWind) + State.PhaseOffset.Y);
		const float Gust = Force(Along, Across, Time, WindAmount, AcWindClamp(State.SnowBlend));
		const float Speed = WindAmount * (SteadyAirCmPerSecond + GustAirCmPerSecond * Gust);
		return FVector(Direction.X * Speed, Direction.Y * Speed, 0.0);
	}
}
