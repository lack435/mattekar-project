#pragma once

#include "AcOriginalViewCameraControls.h"
#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

struct FAcNativeViewerControls
{
	FVector Offset = FVector::ZeroVector;
	float HeadingOffset = 0.0f;
	float AimPitch = 0.0f;
	FAcOriginalViewStiffness Stiffness;
	EAcCameraView View = EAcCameraView::Follow;
	bool bAlignToSlope = true;
};

struct FAcNativeViewerPose
{
	FTransform Realized = FTransform::Identity;
	uint32 Cell = 0;
	uint32 Generation = 0;
	uint64 RequestFrame = 0;
	EAcCameraView View = EAcCameraView::Follow;
};

struct FAcOriginalViewEyeTarget
{
	FVector Pivot = FVector::ZeroVector;
	FTransform Sought = FTransform::Identity;
};

namespace AcOriginalView
{
	inline constexpr double EyeHeightCm = 150.0;
	ACCLIENTNATIVE_API bool AlignFollowOffsetToSlope(const FVector& Offset);
	ACCLIENTNATIVE_API FAcOriginalViewEyeTarget MakeFollowEyeTarget(const FVector& PlayerLocation, const FRotator& Aim,
		const FVector& Offset, const TOptional<FVector>& CombatTarget = {});
	ACCLIENTNATIVE_API FAcOriginalViewEyeTarget MakeInHeadEyeTarget(const FVector& PlayerLocation, const FRotator& Aim);
	ACCLIENTNATIVE_API FAcOriginalViewEyeTarget MakeEyeTarget(const FVector& PlayerLocation, const FRotator& Aim,
		const FVector& Offset, EAcCameraView View, const TOptional<FVector>& CombatTarget = {});
}

/** Stock chase response advances once per player physics publication. Poses use absolute UE coordinates. */
class ACCLIENTNATIVE_API FAcOriginalViewFollow final
{
public:
	void Seed(const FTransform& Realized, double PhysicsSeconds);
	void ResetPosition(const FTransform& Pose)
	{
		Sought = Pose;
		Realized = Pose;
	}
	FTransform Update(const FTransform& Target, double PhysicsSeconds, FAcOriginalViewStiffness Stiffness);
	FVector2f GetSlopeOffset(const FVector& Velocity, const TOptional<FVector>& ContactNormal,
		float PlayerYaw, double PhysicsSeconds);
	void ResetSlope() { SlopeVelocities.Reset(); }
	void SetRealizedPose(const FTransform& Pose) { Realized = Pose; }
	void Reset()
	{
		LastPhysicsSeconds = 0.0;
		ResetSlope();
	}

private:
	FTransform Sought = FTransform::Identity;
	FTransform Realized = FTransform::Identity;
	double LastPhysicsSeconds = 0.0;
	TArray<FVector, TInlineAllocator<5>> SlopeVelocities;
};
