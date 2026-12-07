#pragma once

#include "Math/RandomStream.h"
#include "Math/Vector.h"
#include "Math/Quat.h"
#include "Math/Color.h"

// Pure math for the Remastered night sky (issue #1832): the sky's rotation from the client day
// fraction and the shooting-star paths. No UObject state; UAcRemasteredSky consumes it.
namespace AcSkyMath
{
	// One turn per game day about the AC north axis, in the sun's sense: a point on the east horizon
	// rises toward the zenith. The authored catalogue is the sky at day fraction 0 (midnight); the
	// offset is a calibration knob in turns. Result in [0, 1) turns.
	constexpr float SkyRotationTurns(float DayFraction, float OffsetTurns)
	{
		const float Turns = DayFraction + OffsetTurns;
		const float Whole = static_cast<float>(static_cast<int>(Turns));
		const float Fraction = Turns - Whole;
		return Fraction < 0.0f ? Fraction + 1.0f : Fraction;
	}
	static_assert(SkyRotationTurns(0.0f, 0.0f) == 0.0f, "midnight is the authored sky");
	static_assert(SkyRotationTurns(0.25f, 0.0f) == 0.25f, "a quarter day is a quarter turn");
	static_assert(SkyRotationTurns(0.9f, 0.2f) > 0.0999f && SkyRotationTurns(0.9f, 0.2f) < 0.1001f,
		"the rotation wraps past a whole turn");
	static_assert(SkyRotationTurns(0.1f, -0.3f) > 0.7999f && SkyRotationTurns(0.1f, -0.3f) < 0.8001f,
		"a negative offset wraps into [0, 1)");

	/** The sky's rotation in UE space for a number of turns: about the AC north axis, which is UE -Y
	 *  after the (x, -y, z) mirror, so AC east (1, 0, 0) goes to (cos, 0, sin) -- the moons' ArcRot. */
	inline FQuat SkyRotation(float Turns)
	{
		return FQuat(FVector(0.0, -1.0, 0.0), 2.0 * UE_DOUBLE_PI * Turns);
	}

	/** One shooting star: unit sky directions (UE space, from the viewer) of where the head starts and
	 *  ends, how long the head takes, and how the streak looks. A fireball is longer, brighter,
	 *  tinted, and leaves a glowing train that fades for TrainSeconds after the head passes. */
	struct FAcMeteorPath
	{
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		float DurationSeconds = 0.0f;
		float TrainSeconds = 0.0f;
		float TailFraction = 0.0f;      // tail length as a fraction of the path
		float Brightness = 0.0f;
		FLinearColor Color = FLinearColor::White;
		bool bFireball = false;
	};

	/** Seconds until the next shooting star: an exponential wait with the given mean (a Poisson
	 *  process), clamped so the sky is never busy and never silent for a whole night. */
	inline float NextMeteorDelaySeconds(FRandomStream& Random, float MeanSeconds)
	{
		const float Mean = FMath::Max(1.0f, MeanSeconds);
		const float Uniform = FMath::Clamp(Random.GetFraction(), 1e-4f, 1.0f - 1e-4f);
		return FMath::Clamp(-Mean * FMath::Loge(1.0f - Uniform), Mean * 0.15f, Mean * 4.0f);
	}

	/** A random path across the visible sky: the head starts 25..70 deg up, travels a random,
	 *  mostly downward direction for 6..18 deg (25..40 for a fireball), and never ends below 4 deg. */
	inline FAcMeteorPath MakeMeteorPath(FRandomStream& Random, float FireballChance)
	{
		FAcMeteorPath Path;
		Path.bFireball = Random.GetFraction() < FireballChance;
		const float Azimuth = Random.FRandRange(0.0f, 2.0f * UE_PI);
		const float Elevation = FMath::DegreesToRadians(Random.FRandRange(25.0f, 70.0f));
		Path.Start = FVector(FMath::Cos(Elevation) * FMath::Cos(Azimuth),
			FMath::Cos(Elevation) * FMath::Sin(Azimuth), FMath::Sin(Elevation));
		// Travel along the local horizon frame: mostly sideways, biased downward.
		const FVector LocalEast = FVector::CrossProduct(FVector::UpVector, Path.Start).GetSafeNormal();
		const FVector LocalUp = FVector::CrossProduct(Path.Start, LocalEast).GetSafeNormal();
		const float Heading = Random.FRandRange(-0.45f * UE_PI, 0.45f * UE_PI) + (Random.GetFraction() < 0.5f ? 0.0f : UE_PI);
		const float Dip = Random.FRandRange(0.15f, 0.85f);
		const FVector Travel = (LocalEast * FMath::Cos(Heading) - LocalUp * Dip).GetSafeNormal();
		float Length = FMath::DegreesToRadians(Path.bFireball ? Random.FRandRange(25.0f, 40.0f) : Random.FRandRange(6.0f, 18.0f));
		const FVector Axis = FVector::CrossProduct(Path.Start, Travel).GetSafeNormal();
		Path.End = FQuat(Axis, Length).RotateVector(Path.Start);
		const float MinSine = FMath::Sin(FMath::DegreesToRadians(4.0f));
		for (int32 Step = 0; Step < 8 && Path.End.Z < MinSine; ++Step)
		{
			Length *= 0.6f;
			Path.End = FQuat(Axis, Length).RotateVector(Path.Start);
		}
		Path.DurationSeconds = Path.bFireball ? Random.FRandRange(1.8f, 3.0f) : Random.FRandRange(0.35f, 1.0f);
		Path.TrainSeconds = Path.bFireball ? Random.FRandRange(1.2f, 2.2f) : 0.0f;
		Path.TailFraction = Path.bFireball ? Random.FRandRange(0.35f, 0.5f) : Random.FRandRange(0.2f, 0.4f);
		Path.Brightness = Path.bFireball ? Random.FRandRange(12.0f, 18.0f) : Random.FRandRange(3.0f, 7.0f);
		// Ordinary meteors burn white to faint blue; fireballs show metal tints (green or amber).
		Path.Color = Path.bFireball
			? (Random.GetFraction() < 0.5f ? FLinearColor(0.55f, 1.0f, 0.62f) : FLinearColor(1.0f, 0.72f, 0.42f))
			: FLinearColor(0.88f, 0.94f, 1.0f);
		return Path;
	}
}
