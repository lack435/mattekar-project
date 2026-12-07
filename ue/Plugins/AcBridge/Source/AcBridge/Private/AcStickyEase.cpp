#include "AcStickyEase.h"

#include "Math/Rotator.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"

static TAutoConsoleVariable<float> CVarStickyEaseSettleSeconds(
	TEXT("ac.Crowd.Melee.StickyEaseSeconds"),
	0.03f,
	TEXT("Modern sticky melee ease (#7283): the spring time constant that pulls the drawn local player back onto its\n")
	TEXT("simulated turn and position while stuck to a melee target. Larger is softer and later; a 38 deg snap\n")
	TEXT("settles in about 5x this. 0 draws the simulation exactly. Only while Smooth Melee Turns is Modern."),
	ECVF_Default);

FAcStickyEaseTuning FAcStickyEaseTuning::FromConsole()
{
	FAcStickyEaseTuning Tuning;
	Tuning.SettleSeconds = FMath::Max(0.0f, CVarStickyEaseSettleSeconds.GetValueOnGameThread());
	return Tuning;
}

void FAcStickyEase::Reset()
{
	PreviousSimSeconds = 0.0;
	StuckFromSeconds = 0.0;
	StuckUntilSeconds = -1.0;
	bStuck = false;
	RestartOnPath();
}

void FAcStickyEase::RestartOnPath()
{
	LastPath = FVector::ZeroVector;
	LastYaw = 0.0;
	LastSeconds = 0.0;
	Offset = FVector2D::ZeroVector;
	OffsetVelocity = FVector2D::ZeroVector;
	YawOffset = 0.0;
	YawOffsetVelocity = 0.0;
	bHasLast = false;
	bActive = false;
}

bool FAcStickyEase::IsArmed(uint32 StickyTargetId, double SimSeconds, double NowSeconds)
{
	if (StickyTargetId != 0)
	{
		if (!bStuck)
		{
			// The step that stuck runs from the sim's previous pose to this one.
			StuckFromSeconds = PreviousSimSeconds > 0.0 && PreviousSimSeconds < SimSeconds ? PreviousSimSeconds : SimSeconds;
			bStuck = true;
		}
		StuckUntilSeconds = SimSeconds;
	}
	else
	{
		bStuck = false;
	}
	if (SimSeconds != PreviousSimSeconds)
	{
		PreviousSimSeconds = SimSeconds;
	}
	return NowSeconds >= StuckFromSeconds && (bStuck || NowSeconds <= StuckUntilSeconds);
}

// One step of a critically damped spring toward zero: x(t) = (x0 + (v0 + w x0) t) e^-wt.
static void StepSpring(double& Value, double& Velocity, double Omega, double Seconds)
{
	const double Decay = FMath::Exp(-Omega * Seconds);
	const double Carry = Velocity + Omega * Value;
	Value = (Value + Carry * Seconds) * Decay;
	Velocity = (Velocity - Omega * Carry * Seconds) * Decay;
}

FAcStickyEasePose FAcStickyEase::Apply(const FVector& Path, double PathYaw, uint32 StickyTargetId, double SimSeconds,
	double NowSeconds, const FAcStickyEaseTuning& Tuning)
{
	const bool bArmed = IsArmed(StickyTargetId, SimSeconds, NowSeconds);
	const double Elapsed = NowSeconds - LastSeconds;
	if (!bHasLast || Elapsed < 0.0 || Elapsed > Tuning.GapSeconds || Tuning.SettleSeconds <= 0.0 ||
		FVector::Dist(Path, LastPath) > Tuning.SnapDistance)
	{
		// A first frame, a pause, a cut or the ease turned off starts again on the path.
		RestartOnPath();
		bHasLast = true;
		LastPath = Path;
		LastYaw = PathYaw;
		LastSeconds = NowSeconds;
		return {Path, PathYaw};
	}
	if (Elapsed > 0.0 && (bArmed || bActive))
	{
		if (bArmed)
		{
			// The body holds where it was drawn; the path's motion since then becomes offset for the spring.
			Offset -= FVector2D(Path - LastPath);
			YawOffset -= FMath::UnwindDegrees(PathYaw - LastYaw);
			bActive = true;
		}
		const double Omega = 1.0 / Tuning.SettleSeconds;
		StepSpring(Offset.X, OffsetVelocity.X, Omega, Elapsed);
		StepSpring(Offset.Y, OffsetVelocity.Y, Omega, Elapsed);
		StepSpring(YawOffset, YawOffsetVelocity, Omega, Elapsed);
		Offset = Offset.GetClampedToMaxSize(Tuning.MaxOffset);
		YawOffset = FMath::Clamp(YawOffset, -Tuning.MaxYawOffset, Tuning.MaxYawOffset);
		if (!bArmed && Offset.Size() < 0.5 && FMath::Abs(YawOffset) < 0.1 && OffsetVelocity.Size() < 5.0 &&
			FMath::Abs(YawOffsetVelocity) < 1.0)
		{
			Offset = FVector2D::ZeroVector;
			OffsetVelocity = FVector2D::ZeroVector;
			YawOffset = 0.0;
			YawOffsetVelocity = 0.0;
			bActive = false;
		}
	}
	LastPath = Path;
	LastYaw = PathYaw;
	LastSeconds = NowSeconds;
	return {FVector(Path.X + Offset.X, Path.Y + Offset.Y, Path.Z), FRotator::NormalizeAxis(PathYaw + YawOffset)};
}
