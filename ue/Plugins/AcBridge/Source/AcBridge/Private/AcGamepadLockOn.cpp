#include "AcGamepadLockOn.h"
#include "AcNativeSessionTypes.h"

#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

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
	UnseenSeconds = 0.0f;
	LostSeconds = 0.0f;
	CameraGoal.Reset();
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
	bMoving = bRun = false;
	PushSeconds = WalkSeconds = 0.0f;
	Forward = Side = 0;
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
	if (!IsLocked())
	{
		if (Facts.bAutomatic && Facts.bInCombat && !bLetGo && MayLock())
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
			Release();
		}
		return;
	}
	if (Facts.TargetId != LockedId)
	{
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

void FAcGamepadLockOn::ReadStick(const FVector2D& Stick)
{
	// Degrees off straight sideways within which a push only circles, and off straight ahead within which it only walks.
	// Each is wider for a push already doing it, so a thumb near an edge does not flicker: every new forward or backward
	// press breaks off a repeating attack.
	constexpr double SideDeg = 35.0;
	constexpr double StraightDeg = 22.0;
	static constexpr double KeepDeg = 8.0;
	const double Sideways = FMath::RadiansToDegrees(FMath::Atan2(FMath::Abs(Stick.X), FMath::Abs(Stick.Y)));
	const int32 AheadSign = Stick.Y >= 0.0 ? 1 : -1;
	const int32 SideSign = Stick.X >= 0.0 ? 1 : -1;
	const auto Kept = [this](bool bDoingIt) { return !bMoving ? 0.0 : bDoingIt ? KeepDeg : -KeepDeg; };
	const bool bHasForward = 90.0 - Sideways > SideDeg + Kept(Forward == 0);
	const bool bHasSide = Sideways > StraightDeg + Kept(Side == 0);
	Forward = bHasForward ? AheadSign : 0;
	Side = bHasSide ? SideSign : 0;
}

TOptional<FAcGamepadLockOn::FMove> FAcGamepadLockOn::Move(const FVector2D& Stick, float CharacterHeadingDeg,
	float DeltaSeconds)
{
	constexpr float TurnDegPerSecond = 720.0f;
	constexpr double RunAbove = 0.6;
	constexpr double WalkBelow = 0.5;
	constexpr float WalkAfterSeconds = 0.12f;
	// A stick just leaving its middle, or springing back to it, points anywhere.
	constexpr double ClearPush = 0.3;
	constexpr float LightPushSeconds = 0.08f;
	const double Push = Stick.Size();
	if (!IsLocked() || Push <= 0.0)
	{
		bMoving = bRun = false;
		PushSeconds = WalkSeconds = 0.0f;
		return {};
	}
	PushSeconds += DeltaSeconds;
	if (Push >= ClearPush || (!bMoving && PushSeconds >= LightPushSeconds) || (bMoving && WalkSeconds >= WalkAfterSeconds))
	{
		if (!bMoving)
		{
			HeadingDeg = CharacterHeadingDeg;
		}
		ReadStick(Stick);
		bMoving = true;
	}
	if (!bMoving)
	{
		return {};
	}
	if (Push >= RunAbove)
	{
		bRun = true;
	}
	WalkSeconds = Push < WalkBelow ? WalkSeconds + DeltaSeconds : 0.0f;
	if (WalkSeconds >= WalkAfterSeconds)
	{
		bRun = false;
	}
	if (const TOptional<float> TargetYaw = GetTargetYaw())
	{
		// AC heading 90 (east) is UE yaw 0.
		const float MostTurn = TurnDegPerSecond * FMath::Max(DeltaSeconds, 0.0f);
		HeadingDeg = FRotator3f::ClampAxis(HeadingDeg +
			FMath::Clamp(FMath::FindDeltaAngleDegrees(HeadingDeg, *TargetYaw + 90.0f), -MostTurn, MostTurn));
	}
	FMove Result;
	Result.HeadingDeg = HeadingDeg;
	Result.Buttons = (Forward > 0 ? AC_IN_FORWARD : Forward < 0 ? AC_IN_BACKWARD : 0u) |
		(Side > 0 ? AC_IN_STRAFE_RIGHT : Side < 0 ? AC_IN_STRAFE_LEFT : 0u) | (bRun ? AC_IN_RUN : 0u);
	return Result;
}
