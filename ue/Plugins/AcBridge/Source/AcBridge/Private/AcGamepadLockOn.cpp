#include "AcGamepadLockOn.h"
#include "AcNativeSessionTypes.h"

#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"

static constexpr double FarthestCm = AcNativeLockOnReachMeters * 100.0;
/** A pillar passed while circling hides the target for less. */
static constexpr float LongestUnseenSeconds = 3.0f;
/** The game picks its next target well inside this once the last one is gone. */
static constexpr float LongestLostSeconds = 1.0f;
/** Nearer than this, center to center, a step swings the direction to the target wildly. */
static constexpr double NearestCm = 60.0;

bool FAcGamepadLockOn::MayLock() const
{
	return Latest.bCanLock && Latest.bPadInUse && Latest.TargetId != 0 && Latest.bInSight &&
		Latest.Offset.SizeSquared2D() <= FMath::Square(FarthestCm);
}

void FAcGamepadLockOn::LockOn(uint32 TargetId)
{
	LockedId = TargetId;
	LeftId = 0;
	UnseenSeconds = 0.0f;
	LostSeconds = 0.0f;
	CameraGoal.Reset();
}

void FAcGamepadLockOn::LetGo()
{
	LeftId = 0;
	if (IsLocked())
	{
		bLetGo = true;
	}
	Release();
}

void FAcGamepadLockOn::Release()
{
	LockedId = 0;
	Pause();
}

void FAcGamepadLockOn::Pause()
{
	CameraGoal.Reset();
	CameraSpeed = 0.0f;
}

bool FAcGamepadLockOn::Toggle()
{
	if (IsLocked())
	{
		bLetGo = true;
		Release();
		return true;
	}
	if (!MayLock())
	{
		return false;
	}
	bLetGo = false;
	LockOn(Latest.TargetId);
	return true;
}

void FAcGamepadLockOn::Follow(const FFacts& Facts, float DeltaSeconds)
{
	Latest = Facts;
	if (!Facts.bInCombat)
	{
		bLetGo = false;
	}
	if (Facts.bHelping || Facts.TargetId != PassedId)
	{
		PassedId = Facts.bHelping ? Facts.TargetId : 0;
	}
	// The way back to the fight's enemy is still to come while the one passed is selected.
	if (!Facts.bInCombat || !Facts.bCanLock || !Facts.bPadInUse ||
		(!Facts.bHelping && Facts.TargetId != 0 && Facts.TargetId != LeftId && Facts.TargetId != PassedId))
	{
		LeftId = 0;
	}
	if (!IsLocked())
	{
		const bool bReturns = !Facts.bHelping && LeftId != 0 && Facts.TargetId == LeftId;
		if ((bReturns || (Facts.bAutomatic && Facts.bInCombat && !bLetGo)) && MayLock())
		{
			LockOn(Facts.TargetId);
		}
		return;
	}
	if (!Facts.bCanLock || !Facts.bPadInUse)
	{
		Release();
		return;
	}
	if (Facts.TargetId == 0)
	{
		LostSeconds += DeltaSeconds;
		// Something else was picked that can't be locked on, or the target no longer may be; nothing selected, or a
		// target that just died, is waited out.
		const bool bOtherPicked = Facts.SelectedId != 0 && Facts.SelectedId != LockedId;
		if (bOtherPicked || Facts.bRefused || LostSeconds >= LongestLostSeconds)
		{
			LeftId = bOtherPicked && Facts.bInCombat ? LockedId : 0;
			Release();
		}
		return;
	}
	if (Facts.TargetId != LockedId)
	{
		if (Facts.bHelping)
		{
			// Another enemy passed on the way to a friend: as with the friend, the lock waits for its own.
			LeftId = Facts.bInCombat ? LockedId : 0;
			Release();
			return;
		}
		LockOn(Facts.TargetId);
	}
	LostSeconds = 0.0f;
	UnseenSeconds = Facts.bInSight ? 0.0f : UnseenSeconds + DeltaSeconds;
	if (UnseenSeconds >= LongestUnseenSeconds || Facts.Offset.SizeSquared2D() > FMath::Square(FarthestCm))
	{
		Release();
	}
}

TOptional<float> FAcGamepadLockOn::GetTargetYaw() const
{
	if (Latest.TargetId != LockedId || Latest.Offset.SizeSquared2D() < FMath::Square(NearestCm))
	{
		return {};
	}
	return static_cast<float>(Latest.Offset.Rotation().Yaw);
}

TOptional<float> FAcGamepadLockOn::GetTargetHeading() const
{
	const TOptional<float> TargetYaw = GetTargetYaw();
	// AC heading 90 (east) is UE yaw 0.
	return TargetYaw ? FRotator3f::ClampAxis(*TargetYaw + 90.0f) : TOptional<float>();
}

float FAcGamepadLockOn::TurnCamera(float CameraYawDeg, float DeltaSeconds)
{
	constexpr float SlackDeg = 2.0f;
	constexpr float EaseSeconds = 0.16f;
	constexpr float FastestDegPerSecond = 300.0f;
	if (!IsLocked() || DeltaSeconds <= 0.0f)
	{
		return 0.0f;
	}
	if (const TOptional<float> TargetYaw = GetTargetYaw())
	{
		const float Off = FMath::FindDeltaAngleDegrees(*TargetYaw, CameraGoal.Get(CameraYawDeg));
		CameraGoal = FRotator3f::NormalizeAxis(*TargetYaw + FMath::Clamp(Off, -SlackDeg, SlackDeg));
	}
	if (!CameraGoal)
	{
		return 0.0f;
	}
	// A critically damped spring: it starts and stops gently, and a goal that jumps, as a new target's does, bends its
	// speed and never the view.
	const float Left = FMath::FindDeltaAngleDegrees(CameraYawDeg, *CameraGoal);
	const float Omega = 2.0f / EaseSeconds;
	const float Reach = FMath::Clamp(Left, -FastestDegPerSecond * EaseSeconds, FastestDegPerSecond * EaseSeconds);
	const float Decay = FMath::Exp(-Omega * DeltaSeconds);
	const float Carry = (CameraSpeed - Omega * Reach) * DeltaSeconds;
	const float Turn = Reach - (Reach - Carry) * Decay;
	CameraSpeed = (CameraSpeed - Omega * Carry) * Decay;
	return Turn;
}
