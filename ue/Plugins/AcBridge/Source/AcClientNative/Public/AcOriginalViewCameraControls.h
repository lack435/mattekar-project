#pragma once

#include "Math/Vector.h"
#include "Misc/Optional.h"

enum class EAcCameraView : uint8
{
	Follow,
	FirstPerson,
	Map,
	LookDown,
};

enum class EAcCameraZoom : uint8
{
	Closer,
	Farther,
};

enum class EAcCameraRotation : uint8
{
	Left,
	Right,
};

enum class EAcCameraElevation : uint8
{
	Raise,
	Lower,
};

struct FAcOriginalViewStiffness
{
	float Translation = 0.45f;
	float Rotation = 0.45f;
};

struct FAcOriginalViewViewpoint
{
	// Store binary32 metre values so each zoom step rounds only once, as in CameraSet.
	FVector3f OffsetMeters{-2.50f * 1.10f, 0.0f, 0.75f * 1.10f};
	float AimPitch = 0.0f;
};

/** CameraSet state before the worker follows the target or resolves viewer collision. */
class ACCLIENTNATIVE_API FAcOriginalViewCameraControls final
{
public:
	EAcCameraView GetView() const;
	FVector GetOffset() const;
	FVector GetFollowOffset() const;
	FAcOriginalViewViewpoint GetRestorableViewpoint() const;
	float GetAimPitch() const { return Viewpoint.AimPitch; }
	FAcOriginalViewStiffness GetStiffness() const { return ActiveStiffness; }
	bool HasTemporaryView() const { return SavedViewpoint.IsSet(); }

	void SetStiffnessPreference(float Stiffness);
	void SetDefaultView();
	void RestoreViewpoint(const FAcOriginalViewViewpoint& BaseViewpoint);
	void SetInHeadView();
	void ToggleLookDown();
	void ToggleMap();
	void LeaveTemporaryView();
	void SetFollowOffset(const FVector& Offset);
	void SetAimPitch(float Pitch) { Viewpoint.AimPitch = Pitch; }
	void ObserveFrame(float FrameSeconds);
	double GetZoomFrameSeconds(double StartupFrameSeconds) const;

	void SetZoom(EAcCameraZoom Direction, bool bHeld, double Now, double FrameSeconds, float Speed, float Extent = 1.0f);
	void ReleaseZoom(EAcCameraZoom Direction);
	void CancelZoom();
	void UpdateZoom(double Now, double FrameSeconds, float Speed);

	/** In-head rotation requests a player heading step instead of changing the offset. */
	bool PressRotation(EAcCameraRotation Direction, double Now, double FrameSeconds, float Speed, uint64 InputFrame);
	TOptional<EAcCameraRotation> UpdateRotation(double Now, double FrameSeconds, float Speed, uint64 InputFrame);
	void ReleaseRotation();
	void SetElevation(EAcCameraElevation Direction, double Now, double FrameSeconds, float Speed, bool bMouseTurning);
	void UpdateElevation(double Now, double FrameSeconds, float Speed, bool bMouseTurning);
	void ReleaseElevation(EAcCameraElevation Direction);
	void CancelCameraKeys();

private:
	static bool IsInHead(const FAcOriginalViewViewpoint& Pose);
	void EnterLookDown();
	void SetBothStiffness(float Stiffness) { ActiveStiffness = {Stiffness, Stiffness}; }
	bool StepZoom(EAcCameraZoom Direction, double Now, double FrameSeconds, float Speed, float Extent);
	bool StepRotation(EAcCameraRotation Direction, double Now, double FrameSeconds, float Speed);

	FAcOriginalViewViewpoint Viewpoint{};
	TOptional<FAcOriginalViewViewpoint> SavedViewpoint;
	FAcOriginalViewStiffness ActiveStiffness;
	float SavedStiffness = 0.45f;
	bool bMap = false;
	TOptional<EAcCameraZoom> HeldZoom;
	double LastZoomSeconds = 0.0;
	TOptional<EAcCameraRotation> HeldRotation;
	TOptional<uint64> HeadingPressFrame;
	TOptional<EAcCameraElevation> HeldElevation;
	double LastRotationSeconds = 0.0;
	double LastElevationSeconds = 0.0;
	static constexpr int32 FrameHistorySize = 20;
	float FrameHistory[FrameHistorySize] = {};
	int32 NextFrameInterval = 0;
	float FrameRate = 0.0f;
};
