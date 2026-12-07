#pragma once

#include "AcNativeCamera.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"

namespace AcOriginalView
{
	FVector MakeFollowOffset(float PitchDeg, float ArmLengthCm);
	FVector OffsetElevation(const FVector& Offset, double Degrees);
	bool TryMouseElevation(FVector& Offset, double Degrees);
#if WITH_EDITOR
	bool IsMouseReplayTraceEnabled();
#endif
	float LocalRigCameraOpacity(const FVector& PlayerLocation, const FVector& CameraLocation);
	float ClampFollowArm(float ArmLengthCm);
	float StepInHeadPitch(float PitchDeg, bool bLookUp);
	float ParseCameraStiffness(const FString& Preference);
	inline constexpr float DefaultCameraAdjustmentSpeed = 40.0f;
	float ParseCameraAdjustmentSpeed(const FString& Preference);
	inline constexpr float DefaultGameLensDegrees = 90.0f;
	/** Render.FieldOfView as the game lens in degrees; the default when missing, unreadable or outside 10 to 160. */
	float ParseGameLensDegrees(const FString& Preference);
	/** Unreal's horizontal FOV for retail's game lens: vertical FOV is the lens / (aspect - 0.1), held below 179. */
	float CameraHorizontalFovDeg(const FIntPoint& ViewportSize, float LensDegrees);
}
