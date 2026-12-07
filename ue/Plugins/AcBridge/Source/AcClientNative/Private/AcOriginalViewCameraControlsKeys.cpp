#include "AcOriginalViewCameraControls.h"

#include "Math/UnrealMathUtility.h"

static constexpr float RadiansPerCameraKeyUnit = 0.13962633907794952f;
static constexpr float CameraKeyMinimumStep = 0.0002f;
static constexpr float CameraSmallVectorMeters = 0.0002f;
static constexpr float RadiansPerDegree = 0.017453292f;

static double BeginCameraKeyStep(double& InOutClock, double Now, double FrameSeconds)
{
	if (InOutClock == 0.0)
	{
		InOutClock = Now - FrameSeconds;
	}
	return Now - InOutClock;
}

bool FAcOriginalViewCameraControls::PressRotation(EAcCameraRotation Direction, double Now, double FrameSeconds,
	float Speed, uint64 InputFrame)
{
	if (!StepRotation(Direction, Now, FrameSeconds, Speed))
	{
		return false;
	}
	HeadingPressFrame = InputFrame;
	return true;
}

bool FAcOriginalViewCameraControls::StepRotation(EAcCameraRotation Direction, double Now, double FrameSeconds,
	float Speed)
{
	const double Elapsed = BeginCameraKeyStep(LastRotationSeconds, Now, FrameSeconds);
	if (Elapsed < CameraKeyMinimumStep)
	{
		return false;
	}
	LeaveTemporaryView();
	HeldRotation = Direction;
	if (IsInHead(Viewpoint))
	{
		return true;
	}
	const double Angle = Elapsed * Speed * RadiansPerCameraKeyUnit *
		(Direction == EAcCameraRotation::Right ? -1.0 : 1.0);
	const double Sine = FMath::Sin(Angle);
	const double Cosine = FMath::Cos(Angle);
	const FVector3f Offset = Viewpoint.OffsetMeters;
	Viewpoint.OffsetMeters.X = static_cast<float>(Offset.X * Cosine - Offset.Y * Sine);
	Viewpoint.OffsetMeters.Y = static_cast<float>(Offset.X * Sine + Offset.Y * Cosine);
	Viewpoint.AimPitch = 0.0f;
	LastRotationSeconds = Now;
	return false;
}

TOptional<EAcCameraRotation> FAcOriginalViewCameraControls::UpdateRotation(double Now, double FrameSeconds,
	float Speed, uint64 InputFrame)
{
	// The press already dispatched this frame's heading. An intervening worker physics
	// step must not become the base of another relative request from the same input frame.
	if (HeadingPressFrame == InputFrame && IsInHead(Viewpoint))
	{
		return {};
	}
	const TOptional<EAcCameraRotation> Direction = HeldRotation;
	return Direction && StepRotation(Direction.GetValue(), Now, FrameSeconds, Speed) ? Direction : TOptional<EAcCameraRotation>();
}

void FAcOriginalViewCameraControls::ReleaseRotation()
{
	HeldRotation.Reset();
	HeadingPressFrame.Reset();
	LastRotationSeconds = 0.0;
}

static bool CameraOffsetCrossesAxis(float Previous, float Candidate)
{
	return (Previous < 0.0f && Candidate >= 0.0f) || (Previous > 0.0f && Candidate <= 0.0f);
}

void FAcOriginalViewCameraControls::SetElevation(EAcCameraElevation Direction, double Now, double FrameSeconds,
	float Speed, bool bMouseTurning)
{
	HeldElevation = Direction;
	const double Elapsed = BeginCameraKeyStep(LastElevationSeconds, Now, FrameSeconds);
	if (Elapsed < CameraKeyMinimumStep)
	{
		return;
	}
	const bool bRaise = Direction == EAcCameraElevation::Raise;
	if (HasTemporaryView())
	{
		float& Forward = Viewpoint.OffsetMeters.X;
		if (bRaise ? Forward >= -9.8f : Forward <= 0.8f)
		{
			Forward += bRaise ? -0.2f : 0.2f;
		}
		return;
	}
	if (IsInHead(Viewpoint))
	{
		const double Pitch = FMath::DegreesToRadians(static_cast<double>(Viewpoint.AimPitch));
		const float Z = FMath::Clamp(static_cast<float>(FMath::Sin(Pitch)) + (bRaise ? -0.2f : 0.2f), -0.8f, 0.8f);
		Viewpoint.AimPitch = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(static_cast<double>(Z),
			FMath::Cos(Pitch))));
		return;
	}

	LastElevationSeconds = Now;
	const FVector3f Offset = Viewpoint.OffsetMeters;
	const float Radius = static_cast<float>(FVector(Offset).Size());
	if (Radius < CameraSmallVectorMeters)
	{
		return;
	}
	const double Rate = Elapsed * Speed * (bMouseTurning ? 0.25 : 1.0);
	const float Pitch = static_cast<float>(FMath::RadiansToDegrees(
		FMath::Asin(static_cast<double>(Offset.Z * (1.0f / Radius)))));
	const float Heading = static_cast<float>(FMath::Fmod(360.0 +
		FMath::RadiansToDegrees(FMath::Atan2(static_cast<double>(Offset.Y), static_cast<double>(Offset.X))), 360.0));
	const double Bearing = Heading * RadiansPerDegree;
	const double Angle = static_cast<double>(Pitch) * RadiansPerDegree +
		(bRaise ? Rate : -Rate) * RadiansPerCameraKeyUnit;
	const double Horizontal = Radius * FMath::Cos(Angle);
	const FVector3f Candidate(static_cast<float>(Horizontal * FMath::Cos(Bearing)),
		static_cast<float>(Horizontal * FMath::Sin(Bearing)), static_cast<float>(Radius * FMath::Sin(Angle)));
	if (bRaise)
	{
		if (CameraOffsetCrossesAxis(Offset.X, Candidate.X) || CameraOffsetCrossesAxis(Offset.Y, Candidate.Y))
		{
			return;
		}
		if (Candidate.Z > -1.8f)
		{
			SetBothStiffness(SavedStiffness);
		}
	}
	else if (Candidate.Z < 0.0f && Candidate.SizeSquared2D() < 1.44f)
	{
		return;
	}
	else if (Candidate.Z <= -1.8f)
	{
		SetBothStiffness(1.0f);
	}
	Viewpoint.OffsetMeters = Candidate;
	Viewpoint.AimPitch = 0.0f;
}

void FAcOriginalViewCameraControls::UpdateElevation(double Now, double FrameSeconds, float Speed, bool bMouseTurning)
{
	if (HeldElevation)
	{
		SetElevation(HeldElevation.GetValue(), Now, FrameSeconds, Speed, bMouseTurning);
	}
}

void FAcOriginalViewCameraControls::ReleaseElevation(EAcCameraElevation Direction)
{
	if (HeldElevation && HeldElevation.GetValue() == Direction)
	{
		HeldElevation.Reset();
	}
	LastElevationSeconds = 0.0;
}

void FAcOriginalViewCameraControls::CancelCameraKeys()
{
	ReleaseRotation();
	HeldElevation.Reset();
	LastElevationSeconds = 0.0;
}
