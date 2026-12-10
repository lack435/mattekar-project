#include "AcNativeRynthDrive.h"

#include "AcCore/AcMotionInterpreter.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace MotionCommand = AcCore::MotionCommand;

static constexpr uint32 ForwardAxis = AC_IN_FORWARD | AC_IN_BACKWARD;
static constexpr uint32 SidestepAxis = AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT;
// RynthLink's JUMP speeds (SPEC.md): a forward speed of at most 3.12, or 2.03 backward, is a walk.
static constexpr float WalkForwardSpeed = 3.12f;
static constexpr float WalkBackwardSpeed = 2.03f;
static constexpr float SpeedTolerance = 0.01f;

bool FAcNativeRynthDrive::ApplyKey(uint32 Motion, bool bDown, bool bInRun)
{
	if (bDown)
	{
		// A press after the player's Stop moves again, as a key the player presses again does.
		switch (Motion)
		{
		case MotionCommand::WalkForward:
		case MotionCommand::RunForward:
		case MotionCommand::WalkBackwards:
			StopLatch &= ~ForwardAxis;
			break;
		case MotionCommand::TurnRight:
		case MotionCommand::TurnLeft:
			StopLatch &= ~uint32(AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT);
			break;
		case MotionCommand::SidestepRight:
		case MotionCommand::SidestepLeft:
			StopLatch &= ~SidestepAxis;
			break;
		default:
			break;
		}
	}
	// As Rynth's own driver keeps its keys: a key's release lets go only of the motion it pressed.
	switch (Motion)
	{
	case MotionCommand::WalkForward:
	case MotionCommand::RunForward:
		if (bDown)
		{
			Forward = AC_IN_FORWARD;
			bRun = bInRun || Motion == MotionCommand::RunForward;
		}
		else if (Forward == AC_IN_FORWARD)
		{
			Forward = 0;
		}
		return true;
	case MotionCommand::WalkBackwards:
		if (bDown)
		{
			Forward = AC_IN_BACKWARD;
			bRun = bInRun;
			bAutorun = false;
		}
		else if (Forward == AC_IN_BACKWARD)
		{
			Forward = 0;
		}
		return true;
	case MotionCommand::TurnRight:
	case MotionCommand::TurnLeft:
	{
		const uint32 Button = Motion == MotionCommand::TurnRight ? AC_IN_TURN_RIGHT : AC_IN_TURN_LEFT;
		if (bDown)
		{
			Turn = Button;
		}
		else if (Turn == Button)
		{
			Turn = 0;
		}
		return true;
	}
	case MotionCommand::SidestepRight:
	case MotionCommand::SidestepLeft:
	{
		const uint32 Button = Motion == MotionCommand::SidestepRight ? AC_IN_STRAFE_RIGHT : AC_IN_STRAFE_LEFT;
		if (bDown)
		{
			Sidestep = Button;
		}
		else if (Sidestep == Button)
		{
			Sidestep = 0;
		}
		return true;
	}
	case MotionCommand::Ready:
		// Stop forward: the forward or backward motion and the autorun.
		if (bDown)
		{
			Forward = 0;
			bAutorun = false;
		}
		return true;
	default:
		return false;
	}
}

void FAcNativeRynthDrive::Release()
{
	Forward = 0;
	Turn = 0;
	Sidestep = 0;
	bRun = true;
	bAutorun = false;
	StopLatch = 0;
	JumpPhase = EJumpPhase::None;
	JumpButtons = 0;
}

void FAcNativeRynthDrive::LatchStop()
{
	StopLatch = Forward | Turn | Sidestep;
	bAutorun = false;
	JumpPhase = EJumpPhase::None;
	JumpButtons = 0;
}

void FAcNativeRynthDrive::StartJump(float Extent, const AcCore::FVector3& Velocity, double Now)
{
	uint32 Buttons = 0;
	bool bJumpRun = true;
	if (Velocity.Y > 0.0f)
	{
		Buttons |= AC_IN_FORWARD;
		bJumpRun = Velocity.Y > WalkForwardSpeed + SpeedTolerance;
	}
	else if (Velocity.Y < 0.0f)
	{
		Buttons |= AC_IN_BACKWARD;
		bJumpRun = -Velocity.Y > WalkBackwardSpeed + SpeedTolerance;
	}
	if (Velocity.X > 0.0f)
	{
		Buttons |= AC_IN_STRAFE_RIGHT;
	}
	else if (Velocity.X < 0.0f)
	{
		Buttons |= AC_IN_STRAFE_LEFT;
	}
	JumpButtons = Buttons | (Buttons && bJumpRun ? AC_IN_RUN : 0u);
	JumpExtent = Extent;
	JumpDeadline = Now + JumpTimeoutSeconds;
	JumpPhase = EJumpPhase::Pressing;
}

uint32 FAcNativeRynthDrive::GetButtons(std::optional<float> Charge, double Now)
{
	if (JumpPhase == EJumpPhase::Charging && (!Charge || *Charge >= JumpExtent || Now >= JumpDeadline))
	{
		JumpPhase = EJumpPhase::Releasing;
	}
	else if (JumpPhase == EJumpPhase::Pressing && Now >= JumpDeadline)
	{
		JumpPhase = EJumpPhase::None;
	}
	uint32 Buttons = (Forward | Turn | Sidestep) & ~StopLatch;
	if (Buttons)
	{
		Buttons |= bRun ? AC_IN_RUN : 0u;
	}
	if (JumpPhase == EJumpPhase::None)
	{
		return Buttons;
	}
	// The jump's own motions take their axes, and their gait, from the held keys while it lasts.
	const uint32 JumpDirections = JumpButtons & ~AC_IN_RUN;
	if (JumpDirections & ForwardAxis)
	{
		Buttons &= ~ForwardAxis;
	}
	if (JumpDirections & SidestepAxis)
	{
		Buttons &= ~SidestepAxis;
	}
	if (JumpDirections)
	{
		Buttons = (Buttons & ~AC_IN_RUN) | JumpButtons;
	}
	return Buttons | (JumpPhase == EJumpPhase::Releasing ? 0u : AC_IN_JUMP);
}

void FAcNativeRynthDrive::ObserveApplied(uint32 AppliedButtons)
{
	if (JumpPhase == EJumpPhase::Pressing && (AppliedButtons & AC_IN_JUMP))
	{
		JumpPhase = EJumpPhase::Charging;
	}
	else if (JumpPhase == EJumpPhase::Releasing && !(AppliedButtons & AC_IN_JUMP))
	{
		JumpPhase = EJumpPhase::None;
		JumpButtons = 0;
	}
}
