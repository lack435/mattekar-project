#pragma once

#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

/** A sky body that can light the ground. */
struct FAcGroundLightBody
{
	/** The moon's gfx id; 0 is the sun, and the night-lifted sun azimuth that stands in when no moon is up. */
	uint32 Id = 0;
	FVector Dir = FVector::UpVector; // ground -> body, UE space
	FLinearColor Tint = FLinearColor::White; // the moonlight's colour
	/** What the moonlight and the sunlight count for from this body's place. In twilight the one light carries
	 *  both, so the part that belongs to another height is scaled to light flat ground as it would from there. */
	float MoonScale = 1.0f;
	float SunScale = 1.0f;

	double DegreesFrom(const FAcGroundLightBody& Other) const
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
			FVector::DotProduct(Dir.GetSafeNormal(), Other.Dir.GetSafeNormal()), -1.0, 1.0)));
	}
	/** Whether Other is this body a tick later, and not in another place in the sky. */
	bool Continues(const FAcGroundLightBody& Other) const
	{
		return Id == Other.Id && DegreesFrom(Other) < 3.0;
	}
};

/**
 * Which body the one shadow-casting directional light follows (#10291). The light never travels between
 * two places in the sky, which swept every shadow over the ground: it fades out where it stands, turns while
 * it gives no light, and fades in from the new place. While its body moves on its arc it follows it exactly.
 */
struct FAcGroundLight
{
	FAcGroundLightBody Body;
	/** Progress of the fade, 0 (dark) to 1 (full). */
	float Fade = 1.0f;
	/** False = take the wanted body at full light on the next step (first frame, relogin, after indoors). */
	bool bValid = false;

	/** One tick. Bodies[0] is the body that should light the ground; the rest are others still in the sky, so
	 *  a body that is fading out keeps moving on its arc. One that has left the sky keeps its last place. */
	void Follow(TConstArrayView<FAcGroundLightBody> Bodies, float Dt, float FadeTime)
	{
		if (Bodies.IsEmpty())
		{
			return;
		}
		const FAcGroundLightBody& Wanted = Bodies[0];
		if (!bValid || FadeTime <= KINDA_SMALL_NUMBER)
		{
			Body = Wanted;
			Fade = 1.0f;
			bValid = true;
			Watched = Wanted;
			WatchedSeconds = 0.0f;
			bTurning = false;
			return;
		}
		WatchTurning(Wanted, FMath::Max(0.0f, Dt));
		const float Step = FMath::Max(0.0f, Dt) / FadeTime;
		if (Body.Id == Wanted.Id && (bTurning || Body.Continues(Wanted)))
		{
			// The light stands still while its body is turned round, and fades over to the new place after that.
			const FVector Held = Body.Dir;
			Body = Wanted;
			if (bTurning)
			{
				Body.Dir = Held;
			}
			Fade = FMath::Min(1.0f, Fade + Step);
			return;
		}
		for (const FAcGroundLightBody& Other : Bodies)
		{
			if (Body.Continues(Other))
			{
				Body.Dir = Other.Dir;
				break;
			}
		}
		Fade = FMath::Max(0.0f, Fade - Step);
		if (Fade <= 0.0f)
		{
			Body = Wanted;
		}
	}

	/** The share of its full strength the light gives now, eased at both ends. */
	float GetStrength() const
	{
		return FMath::SmoothStep(0.0f, 1.0f, Fade);
	}

	/** Whether the wanted body is being turned round, and the light waits where it stands. */
	bool IsTurning() const { return bTurning; }

private:
	/** The client's light data turns the sun's azimuth from west to east in the last 7.6 s before midnight, 23
	 *  degrees a second. The sun and the moons themselves never move faster than 0.2. */
	void WatchTurning(const FAcGroundLightBody& Wanted, float Dt)
	{
		constexpr double SmallTurn = 0.5; // degrees
		constexpr double FastTurn = 4.0; // degrees a second
		constexpr float SettledSeconds = 0.25f;
		if (Watched.Id != Wanted.Id)
		{
			Watched = Wanted;
			WatchedSeconds = 0.0f;
			bTurning = false;
			return;
		}
		WatchedSeconds += Dt;
		const double Turned = Watched.DegreesFrom(Wanted);
		if (Turned > SmallTurn || WatchedSeconds >= SettledSeconds)
		{
			bTurning = Turned > SmallTurn && Turned > FastTurn * WatchedSeconds;
			Watched = Wanted;
			WatchedSeconds = 0.0f;
		}
	}

	FAcGroundLightBody Watched;
	float WatchedSeconds = 0.0f;
	bool bTurning = false;
};
