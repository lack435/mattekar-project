#include "AcGamepadMovement.h"

#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

/** A stick just leaving its middle, or springing back to it, points anywhere; a lighter push has to last. */
static constexpr double ClearPush = 0.3;
static constexpr float LightPushSeconds = 0.08f;
static constexpr double RunAbove = 0.6;

TOptional<FAcGamepadMovement::FCommand> FAcGamepadMovement::Update(const FVector2D& Stick, const FFacts& Facts,
	float FrameSeconds)
{
	// A long frame says nothing about how long the push it ends with has lasted.
	constexpr float LongestFrameSeconds = 0.05f;
	const float DeltaSeconds = FMath::Clamp(FrameSeconds, 0.0f, LongestFrameSeconds);
	const double Push = Stick.Size();
	if (Push <= 0.0)
	{
		const TOptional<float> Heading = HeadingDeg;
		Reset();
		HeadingDeg = Heading;
	}
	else
	{
		constexpr double Further = 0.05;
		PushSeconds += DeltaSeconds;
		LightSeconds = Push < ClearPush ? LightSeconds + DeltaSeconds : 0.0f;
		SettledSeconds += DeltaSeconds;
		if (Push > FurthestPush + Further)
		{
			FurthestPush = Push;
			SettledSeconds = 0.0f;
		}
		const bool bStarts = !bMoving && MayStart(Push, Facts.Gait);
		if (bStarts || (bMoving && (Push >= ClearPush || LightSeconds >= LightPushSeconds)))
		{
			ReadDirections(Stick);
			bMoving = true;
		}
	}
	if (!bMoving && !Facts.bAutorun)
	{
		HeadingDeg.Reset();
		return {};
	}
	if (!HeadingDeg)
	{
		HeadingDeg = Facts.CharacterHeadingDeg;
	}
	bFaced |= Face(Facts, DeltaSeconds);
	FCommand Command;
	Command.HeadingDeg = HeadingDeg.GetValue();
	if (!bMoving)
	{
		Command.Buttons = Facts.Gait == EAcGamepadGait::Walk ? 0u : AC_IN_RUN;
		return Command;
	}
	ReadGait(Push, Facts.Gait, DeltaSeconds);
	Command.Buttons = bRun ? AC_IN_RUN : 0u;
	if (bFaced)
	{
		Command.Buttons |= (Forward > 0 ? AC_IN_FORWARD : Forward < 0 ? AC_IN_BACKWARD : 0u) |
			(Side > 0 ? AC_IN_STRAFE_RIGHT : Side < 0 ? AC_IN_STRAFE_LEFT : 0u);
	}
	return Command;
}

bool FAcGamepadMovement::MayStart(double Push, EAcGamepadGait Gait) const
{
	// A stick held at the edge of its dead zone shakes in and out of it.
	constexpr double LeastPush = 0.08;
	constexpr float LongestWaitSeconds = 0.25f;
	if (Push < LeastPush)
	{
		return false;
	}
	if (Gait == EAcGamepadGait::ByPush && Push < RunAbove)
	{
		// It may be on its way to the edge, and a run must not begin with a step at a walk.
		return SettledSeconds >= LightPushSeconds || PushSeconds >= LongestWaitSeconds;
	}
	return Push >= ClearPush || PushSeconds >= LightPushSeconds;
}

void FAcGamepadMovement::ReadDirections(const FVector2D& Stick)
{
	// Degrees off straight sideways within which a push only sidesteps, and off straight up or down within which it only
	// runs or backsteps: the four straight ways and the four between them have 45 each. The way in force reaches a little
	// further, so a thumb near an edge does not flicker (every new direction breaks off a repeating attack), but a push
	// halfway between two straight ways goes both, whichever it came from.
	constexpr double HalfWayDeg = 22.5;
	static constexpr double KeepDeg = 6.0;
	const double Sideways = FMath::RadiansToDegrees(FMath::Atan2(FMath::Abs(Stick.X), FMath::Abs(Stick.Y)));
	const auto Kept = [this](bool bDoingIt) { return !bMoving ? 0.0 : bDoingIt ? KeepDeg : -KeepDeg; };
	const bool bHasForward = 90.0 - Sideways > HalfWayDeg + Kept(Forward == 0);
	const bool bHasSide = Sideways > HalfWayDeg + Kept(Side == 0);
	Forward = !bHasForward ? 0 : Stick.Y >= 0.0 ? 1 : -1;
	Side = !bHasSide ? 0 : Stick.X >= 0.0 ? 1 : -1;
}

void FAcGamepadMovement::ReadGait(double Push, EAcGamepadGait Gait, float DeltaSeconds)
{
	constexpr double WalkBelow = 0.5;
	// A released stick springs back through the walking range; that is a stop, not a walk.
	constexpr float WalkAfterSeconds = 0.12f;
	WalkSeconds = Push < WalkBelow ? WalkSeconds + DeltaSeconds : 0.0f;
	if (Gait != EAcGamepadGait::ByPush)
	{
		bRun = Gait == EAcGamepadGait::Run;
	}
	else if (Push >= RunAbove)
	{
		bRun = true;
	}
	else if (WalkSeconds >= WalkAfterSeconds)
	{
		bRun = false;
	}
}

bool FAcGamepadMovement::Face(const FFacts& Facts, float DeltaSeconds)
{
	constexpr float TurnDegPerSecond = 720.0f;
	// Until the character is turned this near, its forward is not yet the player's.
	constexpr float NearDeg = 50.0f;
	if (!Facts.FacingDeg)
	{
		return true;
	}
	const float MostTurn = TurnDegPerSecond * DeltaSeconds;
	const float Left = FMath::FindDeltaAngleDegrees(HeadingDeg.GetValue(), Facts.FacingDeg.GetValue());
	const float Turn = FMath::Clamp(Left, -MostTurn, MostTurn);
	HeadingDeg = FRotator3f::ClampAxis(HeadingDeg.GetValue() + Turn);
	return FMath::Abs(Left - Turn) <= NearDeg;
}
