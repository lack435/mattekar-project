#pragma once

#include "AcOriginalViewCameraControls.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"
#include "Math/Rotator.h"
#include "Math/RotationMatrix.h"
#include "Math/Transform.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

/** Resolve an optional comparison-shot camera value without changing live-input defaults. */
struct FAcCameraOverrideRange final
{
	static float Resolve(float OverrideValue, float LiveValue, float Minimum, float Maximum)
	{
		return OverrideValue >= Minimum && OverrideValue <= Maximum ? OverrideValue : LiveValue;
	}
};

/** Click/drag arbitration shared by ordinary and OS double-click presses. */
class FAcCameraOrbitGesture final
{
public:
	void Begin(const FVector2D& Position, double Now)
	{
		bHeld = true;
		bDragging = false;
		PressPosition = Position;
		PressSeconds = Now;
		Travel = FVector2D::ZeroVector;
	}

	/** #3490: this move takes a held press past the drag threshold (Move would start dragging). */
	bool CrossesDragThreshold(const FVector2D& Delta) const
	{
		return bHeld && !bDragging && (Travel + Delta).SizeSquared() > FMath::Square(DragThreshold);
	}

	bool Move(const FVector2D& Delta)
	{
		if (!bHeld) { return false; }
		Travel += Delta;
		if (Travel.SizeSquared() > FMath::Square(DragThreshold))
		{
			bDragging = true;
			LastClickSeconds = -1.0;
		}
		return bDragging;
	}

	// 0 = no click, 1 = select, 2 = select and use.
	int32 End(bool bOverWorld)
	{
		int32 ClickCount = 0;
		if (bHeld && !bDragging && bOverWorld)
		{
			const bool bDouble = LastClickSeconds >= 0.0 &&
				PressSeconds - LastClickSeconds < 0.35 &&
				FVector2D::DistSquared(PressPosition, LastClickPosition) <= FMath::Square(6.0);
			ClickCount = bDouble ? 2 : 1;
			LastClickSeconds = bDouble ? -1.0 : PressSeconds;
			LastClickPosition = PressPosition;
		}
		else { LastClickSeconds = -1.0; }
		bHeld = false;
		bDragging = false;
		return ClickCount;
	}

	void Cancel() { *this = FAcCameraOrbitGesture(); }
	bool IsHeld() const { return bHeld; }
	bool IsDragging() const { return bDragging; }
	/** Where the held press went down (screen space). */
	const FVector2D& GetPressPosition() const { return PressPosition; }

private:
	static constexpr double DragThreshold = 6.0;

	bool bHeld = false;
	bool bDragging = false;
	FVector2D PressPosition = FVector2D::ZeroVector;
	FVector2D LastClickPosition = FVector2D::ZeroVector;
	FVector2D Travel = FVector2D::ZeroVector;
	double PressSeconds = 0.0;
	double LastClickSeconds = -1.0;
};

/** Presentation-only world yaw. Never feeds the client's character heading. */
class FAcCameraOrbitYaw final
{
public:
	static bool HasPlayerMotion(const FVector& PreviousLocation, const FVector& Location,
		float PreviousYaw, float Yaw)
	{
		const double DistanceSquared = FVector::DistSquaredXY(PreviousLocation, Location);
		const float Turn = FMath::Abs(FMath::FindDeltaAngleDegrees(PreviousYaw, Yaw));
		// Ignore sub-sample noise and discontinuities. A/D turning counts even in place.
		return (DistanceSquared > 0.01 && DistanceSquared < 1000000.0) ||
			(Turn > 0.05f && Turn < 90.0f);
	}

	float Update(float FollowYaw, float DeltaYaw, bool bRotated, bool bDragging,
		bool bMouseLook, bool bMoving, double Now, float DeltaSeconds)
	{
		if (bMouseLook)
		{
			bFreeOrbit = false;
			bReturning = false;
		}
		if (!bFreeOrbit)
		{
			Yaw = FollowYaw;
			bReturning = false;
		}
		if (bRotated && !bMouseLook)
		{
			bFreeOrbit = true;
			bReturning = false;
			Yaw = FRotator::NormalizeAxis(Yaw + DeltaYaw);
			LastRotationSeconds = Now;
		}
		if (bFreeOrbit && !bDragging && bMoving && Now - LastRotationSeconds >= 1.0)
		{
			if (!bReturning)
			{
				ReturnOffsetYaw = FMath::FindDeltaAngleDegrees(FollowYaw, Yaw);
				bReturning = true;
			}
			ReturnOffsetYaw *= FMath::Exp(-3.0f * FMath::Max(DeltaSeconds, 0.0f));
			// Keep the return offset character-local. This applies A/D turns at full rate
			// while only the leftover free-orbit angle is smoothed away.
			Yaw = FRotator::NormalizeAxis(FollowYaw + ReturnOffsetYaw);
			if (FMath::Abs(ReturnOffsetYaw) < 0.1f)
			{
				Yaw = FollowYaw;
				bFreeOrbit = false;
				bReturning = false;
			}
		}
		return Yaw;
	}

	bool IsFreeOrbit() const { return bFreeOrbit; }

	/** #3698: end a free orbit; the next Update follows the character again. */
	void Recenter()
	{
		bFreeOrbit = false;
		bReturning = false;
	}

private:
	float Yaw = 0.0f;
	float ReturnOffsetYaw = 0.0f;
	double LastRotationSeconds = 0.0;
	bool bFreeOrbit = false;
	bool bReturning = false;
};

/** The stock mouse input filter and the active player turn command. */
class FAcOriginalViewMouseInput final
{
public:
	void Begin(double Now);
	void ClearGesture();
	void Queue(const FVector2f& Counts) { PendingCounts += Counts; }
	TOptional<FVector2f> Poll(double Now);
	FVector2f Accept(const FVector2f& Counts, double Now, float Sensitivity, float Smoothing, bool bInvert,
		bool bTurnsPlayer, double FrameSeconds, float AdjustmentSpeed);
	float GetTurnRate() const { return TurnRate; }
	float StartVerticalAdjustment(float Extent, double Now, double FrameSeconds, float AdjustmentSpeed);
	void FinishVerticalAdjustment() { LastVerticalAdjustment.Reset(); }

private:
	FVector2f PendingCounts = FVector2f::ZeroVector;
	FVector2f PriorFiltered = FVector2f::ZeroVector;
	double LastPointerSeconds = -1.0;
	double LastSampleSeconds = -1.0;
	TOptional<double> LastRotateAdjustment;
	TOptional<double> LastVerticalAdjustment;
	FIntPoint Streak = FIntPoint::ZeroValue;
	float TurnRate = 0.0f;
};

/** Smooth the rig, then derive its camera pose: never lerp across the orbit chord. */
class FAcCameraOrbitRig final
{
public:
	void Reset()
	{
		bInitialized = false;
		bRecoveringCollision = false;
	}

	void Update(const FVector& TargetPivot, const FRotator& TargetRotation,
		float TargetArmLength, float TargetShoulderOffset, float Dt)
	{
		if (!bInitialized || Dt <= 0.0f)
		{
			Pivot = TargetPivot;
			Rotation = TargetRotation;
			ArmLength = TargetArmLength;
			ShoulderOffset = TargetShoulderOffset;
			bInitialized = true;
		}
		else
		{
			// The mirrored character transform is already presentation-interpolated. Follow that
			// rendered pose exactly so player and camera translate together; filtering the pivot a
			// second time makes their relative offset swing with movement speed (especially in jumps).
			Pivot = TargetPivot;
			Rotation = FMath::RInterpTo(Rotation, TargetRotation, Dt, 18.0f);
			ArmLength = FMath::FInterpTo(ArmLength, TargetArmLength, Dt, 10.0f);
			ShoulderOffset = FMath::FInterpTo(ShoulderOffset, TargetShoulderOffset, Dt, 10.0f);
		}
	}
	const FVector& GetPivot() const { return Pivot; }
	const FRotator& GetRotation() const { return Rotation; }
	FVector GetCameraLocation() const
	{
		return Pivot - Rotation.Vector() * ArmLength +
			FRotationMatrix(Rotation).GetUnitAxis(EAxis::Y) * ShoulderOffset;
	}
	float ResolveCollisionDistance(float Distance, bool bOccluded, float Dt)
	{
		if (bOccluded)
		{
			ResolvedDistance = Distance;
			bRecoveringCollision = true;
		}
		else if (bRecoveringCollision && Dt > 0.0f && Distance > ResolvedDistance)
		{
			ResolvedDistance = FMath::FInterpTo(ResolvedDistance, Distance, Dt, 10.0f);
			if (Distance - ResolvedDistance < 0.1f)
			{
				ResolvedDistance = Distance;
				bRecoveringCollision = false;
			}
		}
		else
		{
			// Ordinary zoom already has arm smoothing. Only collision recovery needs
			// this second stage; free zoom-in and zoom-out must have the same response.
			ResolvedDistance = Distance;
			bRecoveringCollision = false;
		}
		return ResolvedDistance;
	}
	/** #3713: a view that ignores collision (outdoor map mode) takes Distance as it is and ends any recovery. */
	float IgnoreCollision(float Distance)
	{
		ResolvedDistance = Distance;
		bRecoveringCollision = false;
		return Distance;
	}

private:
	FVector Pivot = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
	float ArmLength = 0.0f;
	float ShoulderOffset = 0.0f;
	bool bInitialized = false;
	float ResolvedDistance = 0.0f;
	bool bRecoveringCollision = false;
};
