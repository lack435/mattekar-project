#include "Util/AcRetailCameraMath.h"

#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "SceneView.h"

// Exponential smoothing of the per-frame velocity; a run's speed is steady, a frame's timing is not.
static constexpr double RetailLeadSmoothingSeconds = 0.1;
// Faster than any run or ride (cm/s): a sample that moves this fast is a teleport or a rebase.
static constexpr double RetailLeadMaxSpeedCmPerSecond = 3000.0;

void FAcRetailLeadVelocity::Add(uint64 SourceFrameIndex, double ObservedSeconds, const FVector& LocationCm)
{
	if (bHaveSample && SourceFrameIndex == LastFrameIndex)
	{
		return;
	}
	const double Elapsed = ObservedSeconds - LastObservedSeconds;
	if (bHaveSample && Elapsed > 0.0)
	{
		const FVector Sample = (LocationCm - LastLocationCm) / Elapsed;
		if (Sample.Size() > RetailLeadMaxSpeedCmPerSecond)
		{
			Velocity = FVector::ZeroVector;
		}
		else
		{
			const double Alpha = 1.0 - FMath::Exp(-Elapsed / RetailLeadSmoothingSeconds);
			Velocity += (Sample - Velocity) * Alpha;
		}
	}
	LastLocationCm = LocationCm;
	LastFrameIndex = SourceFrameIndex;
	LastObservedSeconds = ObservedSeconds;
	bHaveSample = true;
}

void FAcRetailLeadVelocity::Reset()
{
	Velocity = FVector::ZeroVector;
	bHaveSample = false;
}

float AcUtil::UeRenderedVerticalFovRadians(const UCameraComponent& Camera, EAspectRatioAxisConstraint PlayerConstraint,
	const FIntPoint& ViewportSize)
{
	if (ViewportSize.X <= 0 || ViewportSize.Y <= 0)
	{
		return 0.0f;
	}
	// The fields UCameraComponent::GetCameraView copies that shape the projection.
	FMinimalViewInfo View;
	View.FOV = Camera.FieldOfView;
	View.AspectRatio = Camera.AspectRatio;
	View.bConstrainAspectRatio = Camera.bConstrainAspectRatio;
	View.ProjectionMode = Camera.ProjectionMode;
	if (Camera.bOverrideAspectRatioAxisConstraint)
	{
		View.AspectRatioAxisConstraint = Camera.AspectRatioAxisConstraint;
	}
	if (View.ProjectionMode != ECameraProjectionMode::Perspective)
	{
		return 0.0f;
	}
	const FIntRect Rect(0, 0, ViewportSize.X, ViewportSize.Y);
	FSceneViewProjectionData Projection;
	Projection.SetViewRectangle(Rect);
	FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle(View, PlayerConstraint, Rect, Projection);
	// The perspective matrix's [1][1] is 1 / tan(vertical half-FOV).
	const double YScale = Projection.ProjectionMatrix.M[1][1];
	return YScale > 0.0 ? static_cast<float>(2.0 * FMath::Atan(1.0 / YScale)) : 0.0f;
}
