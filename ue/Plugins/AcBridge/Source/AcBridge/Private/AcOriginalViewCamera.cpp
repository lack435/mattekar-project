#include "AcOriginalViewCamera.h"

#include "AcBridgeInput.h"
#include "Math/UnrealMathUtility.h"
#if WITH_EDITOR
#include "HAL/IConsoleManager.h"
#endif

static constexpr double DefaultFollowRadiusCm = 275.0;
static constexpr double DefaultFollowRiseCm = 82.5;
static constexpr double OriginalViewMouseIdleSeconds = 0.2;

#if WITH_EDITOR
static TAutoConsoleVariable<int32> CVarOriginalViewMouseReplayTrace(TEXT("ac.Camera.MouseReplayTrace"), 0,
	TEXT("Log logical pointer samples and resolved Original View poses during camera replay."));

bool AcOriginalView::IsMouseReplayTraceEnabled()
{
	return CVarOriginalViewMouseReplayTrace.GetValueOnGameThread() != 0;
}
#endif

void FAcOriginalViewMouseInput::Begin(double Now)
{
	ClearGesture();
	LastPointerSeconds = Now;
}

void FAcOriginalViewMouseInput::ClearGesture()
{
	PendingCounts = FVector2f::ZeroVector;
	Streak = FIntPoint::ZeroValue;
	TurnRate = 0.0f;
}

TOptional<FVector2f> FAcOriginalViewMouseInput::Poll(double Now)
{
	const FVector2f Counts = PendingCounts;
	PendingCounts = FVector2f::ZeroVector;
	if (Counts.X != 0.0f || Counts.Y != 0.0f)
	{
		LastPointerSeconds = Now;
		return Counts;
	}
	return Now - LastPointerSeconds > OriginalViewMouseIdleSeconds ? TOptional<FVector2f>(Counts) : TOptional<FVector2f>();
}

static double CameraAdjustmentSeconds(TOptional<double>& LastAdjustment, double Now, double FrameSeconds)
{
	if (!LastAdjustment.IsSet())
	{
		LastAdjustment = Now - FrameSeconds;
	}
	return Now - LastAdjustment.GetValue();
}

FVector2f FAcOriginalViewMouseInput::Accept(const FVector2f& Counts, double Now, float Sensitivity, float Smoothing,
	bool bInvert, bool bTurnsPlayer, double FrameSeconds, float AdjustmentSpeed)
{
	if (bTurnsPlayer && Counts.IsZero())
	{
		TurnRate = 0.0f;
	}
	const double SinceInput = Now - LastSampleSeconds;
	const float Weight = SinceInput <= 0.25 ? 0.5f * Smoothing : 0.0f;
	PriorFiltered = FMath::Lerp(Counts, PriorFiltered, Weight);
	LastSampleSeconds = Now;
	const FVector2f Scaled = PriorFiltered * (Sensitivity * (bInvert ? -1.0f : 1.0f) / 15.0f);
	const auto Qualify = [](float Axis, int32& Count)
	{
		Count = Axis == 0.0f ? 0 : FMath::Min(Count + 1, 6);
		return Count == 6 ? Axis : 0.0f;
	};
	FVector2f Qualified(Qualify(Scaled.X, Streak.X), Qualify(Scaled.Y, Streak.Y));
	if (Qualified.X != 0.0f)
	{
		const double Elapsed = CameraAdjustmentSeconds(LastRotateAdjustment, Now, FrameSeconds);
		if (Elapsed < 0.0002)
		{
			Qualified.X = 0.0f;
			return Qualified;
		}
		if (FMath::Abs(Qualified.X) == 1.0f)
		{
			Qualified.X *= static_cast<float>(Elapsed * AdjustmentSpeed);
		}
		if (bTurnsPlayer)
		{
			// In Follow, positive handler X selects TurnLeft.
			if (FMath::Abs(Qualified.X) < 0.02f)
			{
				TurnRate = 0.0f;
				return Qualified;
			}
			TurnRate = FMath::Clamp(-2.0f * Qualified.X, -1.5f, 1.5f);
		}
		LastRotateAdjustment.Reset();
	}
	return Qualified;
}

float FAcOriginalViewMouseInput::StartVerticalAdjustment(float Extent, double Now, double FrameSeconds, float AdjustmentSpeed)
{
	const double Elapsed = CameraAdjustmentSeconds(LastVerticalAdjustment, Now, FrameSeconds);
	if (Elapsed < 0.0002)
	{
		return 0.0f;
	}
	LastVerticalAdjustment = Now;
	return FMath::Abs(Extent) == 1.0f ? Extent * static_cast<float>(Elapsed * AdjustmentSpeed) : Extent;
}

float AcOriginalView::StepInHeadPitch(float PitchDeg, bool bLookUp)
{
	float Vertical = 0.0f;
	float Horizontal = 0.0f;
	FMath::SinCos(&Vertical, &Horizontal, FMath::DegreesToRadians(PitchDeg));
	Vertical = FMath::Clamp(Vertical + (bLookUp ? 0.2f : -0.2f), -0.8f, 0.8f);
	return FMath::RadiansToDegrees(FMath::Atan2(Vertical, Horizontal));
}

FVector AcOriginalView::MakeFollowOffset(float PitchDeg, float ArmLengthCm)
{
	const double DefaultElevation = FMath::RadiansToDegrees(FMath::Atan2(DefaultFollowRiseCm, DefaultFollowRadiusCm));
	const double DefaultArm = FMath::Sqrt(FMath::Square(DefaultFollowRadiusCm) + FMath::Square(DefaultFollowRiseCm));
	return -FRotator(PitchDeg - UAcBridgeInput::DefaultPitchDeg - DefaultElevation, 0.0, 0.0).Vector() *
		(DefaultArm * ArmLengthCm / UAcBridgeInput::DefaultArmLengthCm);
}

FVector AcOriginalView::OffsetElevation(const FVector& Offset, double Degrees)
{
	const double Horizontal = Offset.Size2D();
	const double Elevation = FMath::Atan2(Offset.Z, Horizontal) + FMath::DegreesToRadians(Degrees);
	const double Radius = Offset.Size();
	const FVector Basis = Horizontal > 0.0 ? FVector(Offset.X / Horizontal, Offset.Y / Horizontal, 0.0)
		: -FVector::ForwardVector;
	return Basis * (Radius * FMath::Cos(Elevation)) + FVector::UpVector * (Radius * FMath::Sin(Elevation));
}

bool AcOriginalView::TryMouseElevation(FVector& Offset, double Degrees)
{
	const FVector Candidate = OffsetElevation(Offset, Degrees);
	const auto CrossesAxis = [](double Previous, double Next)
	{
		return (Previous < 0.0 && Next >= 0.0) || (Previous > 0.0 && Next <= 0.0);
	};
	if (Degrees > 0.0 ? CrossesAxis(Offset.X, Candidate.X) || CrossesAxis(Offset.Y, Candidate.Y)
		: Candidate.Z < 0.0 && Candidate.SizeSquared2D() < FMath::Square(120.0))
	{
		return false;
	}
	Offset = Candidate;
	return true;
}

float AcOriginalView::LocalRigCameraOpacity(const FVector& PlayerLocation, const FVector& CameraLocation)
{
	constexpr double HideDistanceCm = 20.0;
	constexpr double OpaqueDistanceCm = 45.0;
	const FVector Eye = PlayerLocation + FVector(0.0, 0.0, EyeHeightCm);
	const double Distance = FVector::Distance(CameraLocation, Eye);
	return static_cast<float>(FMath::Clamp((Distance - HideDistanceCm) / (OpaqueDistanceCm - HideDistanceCm), 0.0, 1.0));
}

float AcOriginalView::ClampFollowArm(float ArmLengthCm)
{
	// Stock's open-terrain horizontal limits at the default follow angle.
	constexpr float ArmUnitsPerCm = UAcBridgeInput::DefaultArmLengthCm / static_cast<float>(DefaultFollowRadiusCm);
	return FMath::Clamp(ArmLengthCm, 49.0f * ArmUnitsPerCm, 998.4f * ArmUnitsPerCm);
}

float AcOriginalView::ParseCameraStiffness(const FString& Preference)
{
	const FString Value = Preference.TrimStartAndEnd();
	const float Stiffness = Value.IsNumeric() ? FCString::Atof(*Value) : 0.0f;
	return Stiffness >= 0.2857f && Stiffness <= 1.0f ? Stiffness : 0.45f;
}

float AcOriginalView::ParseCameraAdjustmentSpeed(const FString& Preference)
{
	const FString Value = Preference.TrimStartAndEnd();
	const float Speed = Value.IsNumeric() ? FCString::Atof(*Value) : 0.0f;
	return Speed >= 5.0f && Speed <= 80.0f ? Speed : DefaultCameraAdjustmentSpeed;
}

float AcOriginalView::ParseGameLensDegrees(const FString& Preference)
{
	const FString Value = Preference.TrimStartAndEnd();
	if (!Value.IsNumeric())
	{
		return DefaultGameLensDegrees;
	}
	const float Lens = FCString::Atof(*Value);
	return Lens >= 10.0f && Lens <= 160.0f ? Lens : DefaultGameLensDegrees;
}

float AcOriginalView::CameraHorizontalFovDeg(const FIntPoint& ViewportSize, float LensDegrees)
{
	const double Aspect = ViewportSize.X > 0 && ViewportSize.Y > 0
		? static_cast<double>(ViewportSize.X) / ViewportSize.Y : 4.0 / 3.0;
	// Retail divides its game lens by (aspect - 0.1) for the vertical FOV. Bound the perspective only where that
	// expression would reach 179 degrees or more.
	const double Lens = FMath::Clamp(static_cast<double>(LensDegrees), 1.0, 179.0);
	const double VerticalHalfRadians = FMath::DegreesToRadians(Lens) / (2.0 * FMath::Max(Aspect - 0.1, Lens / 179.0));
	return static_cast<float>(FMath::RadiansToDegrees(2.0 * FMath::Atan(Aspect * FMath::Tan(VerticalHalfRadians))));
}
