#include "AcWaterWadingWake.h"

namespace
{
	// Churn eases in quickly as the body gets going and dies away a little slower, so a stop
	// leaves a moment of settling foam rather than a hard cut.
	constexpr float IntensityRiseRatePerSecond = 6.0f;
	constexpr float IntensityFallRatePerSecond = 3.0f;
	// A crumb dropped moving carries at least this much ripple energy, so shallow ankle/shin
	// wading leaves crisp visible V-ripples and surface disturbance across the shoreline.
	constexpr float MinMovingCrumbStrength = 0.48f;
	constexpr float IdleRingStrength = 0.32f;
}

float FAcWaterWadingWakeV1::ResolveDepth01(float InDepthCm)
{
	if (!FMath::IsFinite(InDepthCm))
	{
		return 0.0f;
	}
	return FMath::Clamp((InDepthCm - WadeMinDepthCm) / (WaistDepthCm - WadeMinDepthCm), 0.0f, 1.0f);
}

float FAcWaterWadingWakeV1::ResolveTargetIntensity(float InDepth01, float InSpeedCmPerSecond)
{
	if (!FMath::IsFinite(InDepth01) || !FMath::IsFinite(InSpeedCmPerSecond) || InDepth01 <= 0.0f ||
		InSpeedCmPerSecond <= StandingSpeedCmPerSecond)
	{
		return 0.0f;
	}
	// A walk still churns: easing the speed puts a walk at about half of a run.
	const float Speed01 = FMath::Clamp(InSpeedCmPerSecond / RunSpeedCmPerSecond, 0.0f, 1.0f);
	return FMath::Clamp(InDepth01, 0.0f, 1.0f) * FMath::Sqrt(Speed01);
}

void FAcWaterWadingWakeV1::Reset()
{
	*this = FAcWaterWadingWakeV1();
}

bool FAcWaterWadingWakeV1::IsActive(double ClockSeconds) const
{
	if (Intensity > 0.0f)
	{
		return true;
	}
	for (const FAcWaterWakeCrumbV1& Crumb : Crumbs)
	{
		if (Crumb.Strength > 0.0f && ClockSeconds - Crumb.BirthClockSeconds < CrumbLifeSeconds)
		{
			return true;
		}
	}
	return false;
}

float FAcWaterWadingWakeV1::GetMaxLiveSpeedCmPerSecond(double ClockSeconds) const
{
	float MaxSpeed = SpeedCmPerSecond;
	for (const FAcWaterWakeCrumbV1& Crumb : Crumbs)
	{
		if (Crumb.Strength > 0.0f && ClockSeconds - Crumb.BirthClockSeconds < CrumbLifeSeconds)
		{
			MaxSpeed = FMath::Max(MaxSpeed, Crumb.SpeedCmPerSecond);
		}
	}
	return MaxSpeed;
}

void FAcWaterWadingWakeV1::DropCrumb(const FVector& AbsoluteCm, double ClockSeconds, float Strength)
{
	FAcWaterWakeCrumbV1& Crumb = Crumbs[NextCrumb];
	Crumb.AbsoluteXY = FVector2D(AbsoluteCm.X, AbsoluteCm.Y);
	Crumb.BirthClockSeconds = ClockSeconds;
	Crumb.Strength = FMath::Clamp(Strength, 0.0f, 1.0f);
	Crumb.SpeedCmPerSecond = FMath::Clamp(SpeedCmPerSecond, 0.0f, MaxBodySpeedCmPerSecond);
	NextCrumb = (NextCrumb + 1) % CrumbCount;
	LastDropClockSeconds = ClockSeconds;
}

void FAcWaterWadingWakeV1::Update(const FAcWaterWadingSampleV1& Sample)
{
	const double Clock = Sample.ClockSeconds;
	// The water clock restarts with the weather (a new world); crumbs on the old clock would
	// read as unborn or ancient, so start over.
	if (!FMath::IsFinite(Clock) || (LastClockSeconds >= 0.0 && Clock < LastClockSeconds))
	{
		Reset();
	}
	LastClockSeconds = Clock;
	const float Dt = FMath::IsFinite(Sample.Dt) ? FMath::Clamp(Sample.Dt, 0.0f, 0.1f) : 0.0f;

	if (!Sample.bBodyValid || Sample.BodyAbsoluteCm.ContainsNaN())
	{
		// Hold through a transient dropout; a longer absence is the player gone (the rings
		// already dropped finish on their own).
		SpeedCmPerSecond = 0.0f;
		if (LastBodyClockSeconds < 0.0 || Clock - LastBodyClockSeconds > BodyLostSeconds)
		{
			DepthCm = 0.0f;
			Depth01 = 0.0f;
		}
	}
	else
	{
		LastBodyClockSeconds = Clock;
		RadiusCm = FMath::IsFinite(Sample.RadiusCm) ? FMath::Clamp(Sample.RadiusCm, 20.0f, 120.0f) : 30.0f;
		const FVector2D BodyXY(Sample.BodyAbsoluteCm.X, Sample.BodyAbsoluteCm.Y);
		if (bHaveLastBody && Dt > 0.0f)
		{
			const FVector2D Step = (BodyXY - LastBodyXY) / Dt;
			if (Step.Size() > MaxBodySpeedCmPerSecond)
			{
				SmoothedVelocity = FVector2D::ZeroVector;
			}
			else
			{
				const float Alpha = 1.0f - FMath::Exp(-Dt / VelocitySmoothingSeconds);
				SmoothedVelocity += (Step - SmoothedVelocity) * Alpha;
			}
		}
		LastBodyXY = BodyXY;
		bHaveLastBody = true;
		const FVector2D Velocity = Sample.bOverrideVelocity
			? FVector2D(Sample.VelocityCmPerSecond.X, Sample.VelocityCmPerSecond.Y) : SmoothedVelocity;
		SpeedCmPerSecond = Velocity.ContainsNaN() ? 0.0f : static_cast<float>(Velocity.Size());
		if (SpeedCmPerSecond > StandingSpeedCmPerSecond)
		{
			Heading = Velocity / SpeedCmPerSecond;
		}
		const bool bWaterline = Sample.bWaterlineValid && FMath::IsFinite(Sample.WaterlineAbsoluteCm);
		DepthCm = bWaterline
			? Sample.WaterlineAbsoluteCm - static_cast<float>(Sample.BodyAbsoluteCm.Z) : 0.0f;
		Depth01 = ResolveDepth01(DepthCm);
		// Without a waterline this frame (a dry cell) the fading churn keeps the last one.
		const double SurfaceZ = bWaterline ? static_cast<double>(Sample.WaterlineAbsoluteCm)
			: (bHaveSurface ? SurfaceAbsoluteCm.Z : Sample.BodyAbsoluteCm.Z);
		bHaveSurface |= bWaterline;
		SurfaceAbsoluteCm = FVector(Sample.BodyAbsoluteCm.X, Sample.BodyAbsoluteCm.Y, SurfaceZ);
	}

	const float Target = ResolveTargetIntensity(Depth01, SpeedCmPerSecond);
	Intensity = FMath::FInterpTo(Intensity, Target, Dt,
		Target > Intensity ? IntensityRiseRatePerSecond : IntensityFallRatePerSecond);
	if (Intensity < 0.005f)
	{
		Intensity = 0.0f;
	}

	if (!Sample.bBodyValid || Depth01 <= 0.0f)
	{
		return;
	}
	const bool bMoving = SpeedCmPerSecond > StandingSpeedCmPerSecond;
	const double Interval = bMoving
		? static_cast<double>(CrumbLifeSeconds) / CrumbCount : IdleRingIntervalSeconds;
	if (LastDropClockSeconds >= 0.0 && Clock - LastDropClockSeconds < Interval)
	{
		return;
	}
	const float RippleDepth = FMath::Pow(Depth01, 0.35f);
	const float Strength = bMoving
		? FMath::Max(Intensity, MinMovingCrumbStrength * RippleDepth)
		: IdleRingStrength * RippleDepth;
	DropCrumb(SurfaceAbsoluteCm, Clock, Strength);
}
