#include "AcNativeCamera.h"

#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"

bool AcOriginalView::AlignFollowOffsetToSlope(const FVector& Offset)
{
	return FMath::Abs(Offset.Y) <= 100.0 && Offset.X <= 0.0;
}

FAcOriginalViewEyeTarget AcOriginalView::MakeFollowEyeTarget(const FVector& PlayerLocation, const FRotator& Aim,
	const FVector& Offset, const TOptional<FVector>& CombatTarget)
{
	const FVector Pivot = PlayerLocation + FVector(0.0, 0.0, EyeHeightCm);
	const FVector ToTarget = CombatTarget ? CombatTarget.GetValue() - Pivot : FVector::ZeroVector;
	const FRotator OrbitFrame = ToTarget.IsNearlyZero() ? Aim : ToTarget.Rotation();
	const FVector Sought = Pivot + OrbitFrame.RotateVector(Offset);
	const bool bLookAtPivot = CombatTarget.IsSet() || !AlignFollowOffsetToSlope(Offset) || Offset.Z < -50.0 || Offset.Z > 75.0;
	return {Pivot, FTransform(bLookAtPivot ? (Pivot - Sought).Rotation() : OrbitFrame, Sought)};
}

FAcOriginalViewEyeTarget AcOriginalView::MakeInHeadEyeTarget(const FVector& PlayerLocation, const FRotator& Aim)
{
	constexpr double InHeadOffsetCm = 18.0;
	const FVector Pivot = PlayerLocation + FVector(0.0, 0.0, EyeHeightCm);
	return {Pivot, FTransform(Aim, Pivot + Aim.Vector() * InHeadOffsetCm)};
}

FAcOriginalViewEyeTarget AcOriginalView::MakeEyeTarget(const FVector& PlayerLocation, const FRotator& Aim,
	const FVector& Offset, EAcCameraView View, const TOptional<FVector>& CombatTarget)
{
	if (View == EAcCameraView::FirstPerson)
	{
		return MakeInHeadEyeTarget(PlayerLocation, Aim);
	}
	if (View == EAcCameraView::Follow)
	{
		return MakeFollowEyeTarget(PlayerLocation, Aim, Offset, CombatTarget);
	}
	const FVector Pivot = PlayerLocation + FVector(0.0, 0.0, EyeHeightCm);
	return {Pivot, FTransform(Aim, Pivot + Aim.RotateVector(Offset))};
}

void FAcOriginalViewFollow::Seed(const FTransform& Pose, double PhysicsSeconds)
{
	ResetPosition(Pose);
	LastPhysicsSeconds = PhysicsSeconds;
}

FTransform FAcOriginalViewFollow::Update(const FTransform& Target, double PhysicsSeconds,
	FAcOriginalViewStiffness Stiffness)
{
	if (LastPhysicsSeconds == 0.0 || (PhysicsSeconds > 0.0 && PhysicsSeconds < LastPhysicsSeconds))
	{
		Seed(Target, PhysicsSeconds);
	}
	else if (PhysicsSeconds > LastPhysicsSeconds)
	{
		constexpr float SnapThreshold = 0.9998f;
		const double Elapsed = PhysicsSeconds - LastPhysicsSeconds;
		const bool bSnapTranslation = Stiffness.Translation > SnapThreshold;
		const bool bSnapRotation = Stiffness.Rotation > SnapThreshold;
		const float TranslationWeight = bSnapTranslation ? 1.0f :
			static_cast<float>(FMath::Min(1.0, 10.0 * Stiffness.Translation * Elapsed));
		const float RotationWeight = bSnapRotation ? 1.0f :
			static_cast<float>(FMath::Min(1.0, 10.0 * Stiffness.Rotation * Elapsed));
		const FQuat PriorRotation = Realized.GetRotation();
		const FQuat TargetRotation = Target.GetRotation();
		const FVector Location = FMath::Lerp(Realized.GetLocation(), Target.GetLocation(), TranslationWeight);
		const FQuat Rotation = 1.0 - FMath::Abs(PriorRotation | TargetRotation) < 0.0002
			? FQuat::FastLerp(PriorRotation, TargetRotation, RotationWeight).GetNormalized()
			: FQuat::Slerp(PriorRotation, TargetRotation, RotationWeight);
		Sought = !bSnapTranslation && !bSnapRotation &&
			FVector::DistSquared(Location, Realized.GetLocation()) < FMath::Square(0.04) &&
			Rotation.Equals(PriorRotation, 0.0002) ? Realized : FTransform(Rotation, Location);
		LastPhysicsSeconds = PhysicsSeconds;
	}
	return Sought;
}

FVector2f FAcOriginalViewFollow::GetSlopeOffset(const FVector& Velocity, const TOptional<FVector>& ContactNormal,
	float PlayerYaw, double PhysicsSeconds)
{
	constexpr int32 SampleCount = 5;
	constexpr double MinimumComponent = 0.0002;
	if (PhysicsSeconds < LastPhysicsSeconds)
	{
		ResetSlope();
	}
	if (PhysicsSeconds > 0.0 && PhysicsSeconds != LastPhysicsSeconds)
	{
		if (SlopeVelocities.Num() == SampleCount)
		{
			SlopeVelocities.RemoveAt(0);
		}
		SlopeVelocities.Add(Velocity);
	}
	FVector Travel = FVector::ZeroVector;
	for (const FVector& Sample : SlopeVelocities)
	{
		Travel += Sample;
	}
	Travel = Travel.GetSafeNormal();
	// Retail checks each normalized horizontal component before it uses the slope plane.
	if (FMath::Abs(Travel.X) < MinimumComponent || FMath::Abs(Travel.Y) < MinimumComponent)
	{
		return FVector2f::ZeroVector;
	}
	Travel.Z *= 0.1;
	const FVector Normal = ContactNormal.IsSet() ? ContactNormal.GetValue() :
		FVector::VectorPlaneProject(FVector::UpVector, Travel.GetSafeNormal()).GetSafeNormal();
	const FVector Forward = FRotator(0.0, PlayerYaw, 0.0).Vector();
	const FVector Planar = FVector::VectorPlaneProject(Forward, Normal);
	if (Planar.IsNearlyZero(MinimumComponent))
	{
		return FVector2f::ZeroVector;
	}
	const FRotator Facing = Planar.Rotation();
	return FVector2f(FMath::FindDeltaAngleDegrees(static_cast<double>(PlayerYaw), Facing.Yaw), Facing.Pitch);
}
