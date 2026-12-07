#include "AcItemStudioMotion.h"

#include "Math/Matrix.h"

// A swing at speed 1: about the pace of a retail melee attack's strike.
static constexpr double AcSwingSeconds = 0.6;
// A run at speed 1: about a retail character's run speed, and its stride.
static constexpr double AcRunCmPerSecond = 350.0;
static constexpr double AcRunStepsPerSecond = 2.6;
static constexpr double AcRunBobCm = 3.0;
static constexpr double AcRunSwayDeg = 4.0;
static constexpr double AcIdleSwayDeg = 5.0;
static constexpr double AcIdleSwayPerSecond = 0.35;
static constexpr double AcIdleBobCm = 1.5;
static constexpr double AcIdleBobPerSecond = 0.5;

bool AcItemStudioMotion::IsHeld(const AcItemStudio::FOptions& Options)
{
	return Options.Pose == AcItemStudio::EPose::World || !Options.Element.IsEmpty() ||
		Options.Motion != AcItemStudio::EMotion::None;
}

void AcItemStudioMotion::FindAxes(const FBox& Bounds, FVector& OutLength, FVector& OutFace)
{
	// The same axes AcStudioFrame frames by.
	const FVector Extent = Bounds.GetExtent();
	const int32 LongAxis = Extent.X >= Extent.Y && Extent.X >= Extent.Z ? 0 : Extent.Y >= Extent.Z ? 1 : 2;
	const int32 ThinAxis = Extent.X <= Extent.Y && Extent.X <= Extent.Z ? 0 : Extent.Y <= Extent.Z ? 1 : 2;
	OutLength = FVector::ZeroVector;
	OutFace = FVector::ZeroVector;
	OutLength[LongAxis] = Bounds.Max[LongAxis] >= -Bounds.Min[LongAxis] ? 1.0 : -1.0;
	OutFace[ThinAxis == LongAxis ? (LongAxis + 1) % 3 : ThinAxis] = 1.0;
}

FQuat AcItemStudioMotion::FindHoldRotation(const FVector& Length, const FVector& Face,
	const AcItemStudio::FOptions& Options)
{
	const double Pitch = FMath::DegreesToRadians(FMath::Clamp(Options.PosePitch, -90.0, 90.0));
	const FVector WorldLength(FMath::Cos(Pitch), 0.0, FMath::Sin(Pitch));
	const FVector WorldFace = FQuat(WorldLength, FMath::DegreesToRadians(Options.PoseRoll)).RotateVector(FVector::RightVector);
	// Rows are each frame's axes: a vector's item coordinates, then those coordinates as a world vector.
	const FMatrix Item(Length, Face, Length ^ Face, FVector::ZeroVector);
	const FMatrix World(WorldLength, WorldFace, WorldLength ^ WorldFace, FVector::ZeroVector);
	FQuat Hold(Item.GetTransposed() * World);
	Hold.Normalize();
	return Hold;
}

FVector AcItemStudioMotion::FindEyeDirection(double YawDeg, double PitchDeg)
{
	const double Yaw = FMath::DegreesToRadians(YawDeg);
	const double Pitch = FMath::DegreesToRadians(FMath::Clamp(PitchDeg, -89.0, 89.0));
	return FVector(-FMath::Sin(Yaw) * FMath::Cos(Pitch), FMath::Cos(Yaw) * FMath::Cos(Pitch), FMath::Sin(Pitch));
}

static double AcPace(const AcItemStudio::FOptions& Options)
{
	return FMath::Clamp(Options.Speed, 0.05, 20.0);
}

double AcItemStudioMotion::GetSwingSeconds(const AcItemStudio::FOptions& Options)
{
	return AcSwingSeconds / AcPace(Options);
}

AcItemStudioMotion::FMotionPose AcItemStudioMotion::Evaluate(const AcItemStudio::FOptions& Options,
	const FVector& WorldLength, const FVector& WorldFace, double Seconds)
{
	using AcItemStudio::EMotion;
	const double Time = FMath::Max(Seconds, 0.0);
	const double Pace = AcPace(Options);
	FMotionPose Pose;
	switch (Options.Motion)
	{
	case EMotion::Swing:
	{
		// Smoothstep: the blade gathers speed, strikes, and slows to a stop.
		const double Progress = FMath::Clamp(Time / GetSwingSeconds(Options), 0.0, 1.0);
		const double Eased = Progress * Progress * (3.0 - 2.0 * Progress);
		// About +Face, a positive turn carries the length from up toward down (Z -> X -> -Z).
		const double AngleDeg = -Options.Arc * 0.5 + Options.Arc * Eased;
		Pose.Rotation = FQuat(WorldFace.GetSafeNormal(), FMath::DegreesToRadians(AngleDeg));
		break;
	}
	case EMotion::Run:
	{
		FVector Heading(WorldLength.X, WorldLength.Y, 0.0);
		Heading = Heading.IsNearlyZero(1.0e-3) ? FVector::ForwardVector : Heading.GetSafeNormal();
		const double Stride = UE_TWO_PI * AcRunStepsPerSecond * Pace * Time;
		Pose.Follow = Heading * (AcRunCmPerSecond * Pace * Time);
		Pose.Offset = Pose.Follow + FVector::UpVector * (AcRunBobCm * FMath::Sin(Stride));
		Pose.Rotation = FQuat(WorldFace.GetSafeNormal(), FMath::DegreesToRadians(AcRunSwayDeg * FMath::Sin(Stride * 0.5)));
		break;
	}
	case EMotion::Idle:
	{
		const double Sway = UE_TWO_PI * AcIdleSwayPerSecond * Pace * Time;
		const double Bob = UE_TWO_PI * AcIdleBobPerSecond * Pace * Time;
		Pose.Rotation = FQuat(WorldFace.GetSafeNormal(), FMath::DegreesToRadians(AcIdleSwayDeg * FMath::Sin(Sway)));
		Pose.Offset = FVector::UpVector * (AcIdleBobCm * FMath::Sin(Bob));
		break;
	}
	case EMotion::None:
	default:
		break;
	}
	return Pose;
}
