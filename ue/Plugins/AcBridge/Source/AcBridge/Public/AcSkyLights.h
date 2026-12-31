#pragma once

#include "AcGroundLight.h"
#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Templates/UnrealTemplate.h"

/** One of the two directional lights that light the sky and the clouds. */
struct FAcSkyLight
{
	FAcGroundLightBody Body;
	/** Its strength, as a factor on the sky's own level for this time of day. */
	float Level = 0.0f;

	bool IsLit() const { return Level > 0.0f; }
};

/**
 * The two lights on the sky (#10458). Neither travels between two places: at midnight, at moonrise and at dawn
 * that drew the sun's disc, or its glow on the clouds, over the whole sky. A light that is dark takes the new
 * place and the two change roles, so the old place fades out while the new one fades in.
 */
struct FAcSkyLights
{
	FAcSkyLight Primary;
	FAcSkyLight Second;
	/** False = take the wanted places at once on the next step. */
	bool bValid = false;
	/** At dusk the primary light leaves the setting sun and stays up to light the sky. The sun's visible disc then
	 *  sets with the sun: the dark second light draws it, and nothing else. */
	bool bDiscApart = false;
	FVector DiscDir = FVector::UpVector;
	/** The brightness of the sun's disc: it goes out just above the horizon, where the client's sun stops. */
	float Disc = 0.0f;
	/** The strength of the light that only draws the disc, as a share of the primary's. It lights nothing. */
	static constexpr float DiscOnlyLevel = 1.0f / 4096.0f;

	/** One tick. Bodies[0] is the body that should light the sky; the rest are others still in the sky, so a light
	 *  that is fading out keeps moving with its body. SecondWanted is the one of them that the second light
	 *  should show, or null. Alpha is the share of a fade done in this Dt seconds long tick
	 *  (1 = at once). */
	void Follow(TConstArrayView<FAcGroundLightBody> Bodies, float PrimaryLevel, const FAcGroundLightBody* SecondWanted,
		float SecondLevel, float Alpha, float Dt)
	{
		if (Bodies.IsEmpty())
		{
			return;
		}
		const FAcGroundLightBody& Wanted = Bodies[0];
		if (!bValid || Alpha >= 1.0f)
		{
			Primary = {Wanted, PrimaryLevel};
			Second = {SecondWanted ? *SecondWanted : Second.Body, SecondWanted ? SecondLevel : 0.0f};
			bValid = true;
			bTracksSun = true;
			return;
		}
		for (FAcSkyLight* Light : {&Primary, &Second})
		{
			for (const FAcGroundLightBody& Body : Bodies)
			{
				if (Light->Body.Continues(Body))
				{
					MoveWith(*Light, Body, Dt);
					break;
				}
			}
		}
		if (!Primary.Body.Continues(Wanted))
		{
			if (!Second.IsLit() && !Second.Body.Continues(Wanted))
			{
				Second = {Wanted, 0.0f};
			}
			if (Second.Body.Continues(Wanted))
			{
				Swap(Primary, Second);
			}
		}
		// While the second light is still lit elsewhere, the primary one keeps its place and its strength.
		const bool bArrived = Primary.Body.Continues(Wanted);
		if (bArrived && SecondWanted && !Second.IsLit())
		{
			Second.Body = *SecondWanted;
		}
		const bool bShowSecond = bArrived && SecondWanted && Second.Body.Continues(*SecondWanted);
		Ease(Primary.Level, bArrived ? PrimaryLevel : Primary.Level, Alpha);
		Ease(Second.Level, bShowSecond ? SecondLevel : 0.0f, Alpha);
	}

	/** After Follow. ToSun is the client's sun, or null when it has none. The second light takes the disc over where
	 *  both lights stand at the same place, or while the sun is so low that the disc is out, so nothing jumps. */
	void FollowSunDisc(const FVector* ToSun)
	{
		constexpr double SamePlace = 0.02; // degrees
		const FVector Sun = ToSun ? ToSun->GetSafeNormal() : -FVector::UpVector;
		const double Apart = Primary.Body.DegreesFrom({0, Sun});
		Disc = FMath::SmoothStep(1.0f, 3.5f, static_cast<float>(FMath::RadiansToDegrees(FMath::Asin(Sun.Z))));
		bTracksSun = ToSun && Primary.Body.Id == 0 && !Second.IsLit() &&
			(bTracksSun || Apart <= SamePlace || Disc <= 0.0f);
		bDiscApart = bTracksSun && Apart > SamePlace;
		DiscDir = Sun;
	}

private:
	/** The disc has followed the client's sun since it could be handed over, or the lights were placed at once. */
	bool bTracksSun = false;

	/** Follow a body on its course, never faster than one moves by itself (0.16 degrees a second): the client's
	 *  data turns the sun's azimuth round at midnight, and a disc must not start with it. */
	static void MoveWith(FAcSkyLight& Light, const FAcGroundLightBody& Body, float Dt)
	{
		constexpr double FastestCourse = 0.2; // degrees a second
		const FVector Before = Light.Body.Dir.GetSafeNormal();
		const double Turn = Light.Body.DegreesFrom(Body);
		const double Allowed = FastestCourse * FMath::Max(0.0f, Dt);
		Light.Body = Body;
		if (Turn > Allowed)
		{
			Light.Body.Dir = FMath::Lerp(Before, Body.Dir.GetSafeNormal(), Allowed / Turn).GetSafeNormal();
		}
	}

	/** An exponential response that lands: a settled light is exact, and one that fades out gets dark. */
	static void Ease(float& Value, float Target, float Alpha)
	{
		constexpr float Dark = 0.01f;
		Value = FMath::Lerp(Value, Target, Alpha);
		if (FMath::IsNearlyEqual(Value, Target, Target > 0.0f ? 1e-4f : Dark))
		{
			Value = Target;
		}
	}
};
