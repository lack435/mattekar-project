#include "AcCore/AcMotionInterpreter.h"

#include <cassert>
#include <cmath>
#include <limits>

using AcCore::CalculateRunRate;
using AcCore::FMotionInterpreter;
using AcCore::FMotionMovement;
using AcCore::FMotionWeenie;
using AcCore::FRawMotionState;

namespace Command = AcCore::MotionCommand;

static void AssertNear(float Actual, float Expected)
{
	assert(std::abs(Actual - Expected) < 0.000001f);
}

static void TestHoldRun()
{
	FMotionInterpreter Interpreter;
	FRawMotionState Raw;
	Raw.Style = 0x80000043u;
	Raw.ForwardCommand = Command::WalkForward;
	Raw.SidestepCommand = Command::SidestepLeft;
	Raw.SidestepSpeed = 0.5f;
	Raw.TurnCommand = Command::TurnLeft;
	Raw.TurnHoldKey = 1; // An explicit None ignores the run key.
	const FMotionWeenie Weenie{true, 2.75f};

	assert(!Interpreter.SetHoldRun(Raw, false, Weenie));
	const std::optional<FMotionMovement> Run = Interpreter.SetHoldRun(Raw, true, Weenie);
	assert(Run && Raw.CurrentHoldKey == 2);
	assert(Run->Style == Raw.Style);
	assert(Run->Forward.Command == Command::RunForward && Run->Forward.Rate == 2.75f);
	assert(Run->Sidestep.Command == Command::SidestepRight);
	AssertNear(Run->Sidestep.Rate, -1.716f);
	assert(Run->Turn.Command == Command::TurnRight && Run->Turn.Rate == -1.0f);
	assert(!Interpreter.SetHoldRun(Raw, true, Weenie));

	const std::optional<FMotionMovement> Walk = Interpreter.SetHoldRun(Raw, false, Weenie);
	assert(Walk && Raw.CurrentHoldKey == 1);
	assert(Walk->Forward.Command == Command::WalkForward && Walk->Forward.Rate == 1.0f);
	assert(Walk->Sidestep.Command == Command::SidestepRight);
	AssertNear(Walk->Sidestep.Rate, -0.624f);
	assert(Raw.SidestepCommand == Command::SidestepLeft && Raw.SidestepSpeed == 0.5f);
	assert(Raw.TurnCommand == Command::TurnLeft && Raw.TurnHoldKey == 1);

	Raw.TurnHoldKey = 2; // An explicit Run applies even when the global key is None.
	assert(Interpreter.InterpretRawMovement(Raw, Weenie).Turn.Rate == -1.5f);
}

static void TestRateFallback()
{
	FMotionInterpreter Interpreter;
	Interpreter.SetFallbackRunRate(2.0f);
	FRawMotionState Raw;
	Raw.CurrentHoldKey = 2;
	Raw.ForwardCommand = Command::WalkBackwards;
	Raw.SidestepCommand = Command::SidestepRight;
	Raw.SidestepSpeed = 2.0f;

	FMotionMovement Movement = Interpreter.InterpretRawMovement(Raw, FMotionWeenie{});
	assert(Movement.Forward.Command == Command::WalkForward);
	AssertNear(Movement.Forward.Rate, -1.3f);
	assert(Movement.Sidestep.Rate == 3.0f);

	Movement = Interpreter.InterpretRawMovement(Raw);
	AssertNear(Movement.Forward.Rate, -0.65f); // A missing weenie uses 1.
	AssertNear(Movement.Sidestep.Rate, 2.496f);

	Raw.ForwardCommand = Command::RunForward;
	Raw.ForwardSpeed = 4.0f;
	Raw.SidestepCommand = Command::SidestepLeft;
	Movement = Interpreter.InterpretRawMovement(Raw, FMotionWeenie{true, 2.0f});
	assert(Movement.Forward.Command == Command::RunForward && Movement.Forward.Rate == 4.0f);
	assert(Movement.Sidestep.Rate == -3.0f);

	Raw.ForwardCommand = Command::WalkForward;
	Raw.ForwardSpeed = 0.5f;
	Raw.SidestepCommand = 0;
	Movement = Interpreter.InterpretRawMovement(Raw, FMotionWeenie{});
	assert(Movement.Forward.Command == Command::RunForward && Movement.Forward.Rate == 2.0f);
	assert(Movement.Sidestep.Command == 0 && Movement.Sidestep.Rate == 2.0f);
}

static void TestAdjustmentBoundaries()
{
	FMotionInterpreter Interpreter;
	FRawMotionState Raw;
	Raw.ForwardCommand = Command::WalkBackwards;
	Raw.CurrentHoldKey = 2;
	FMotionMovement Movement = Interpreter.InterpretRawMovement(Raw, FMotionWeenie{false, 2.0f});
	assert(Movement.Forward.Command == Command::WalkBackwards && Movement.Forward.Rate == 1.0f);

	Raw.ForwardCommand = Command::WalkForward;
	Raw.ForwardSpeed = -0.0f;
	Movement = Interpreter.InterpretRawMovement(Raw);
	assert(Movement.Forward.Command == Command::WalkForward && std::signbit(Movement.Forward.Rate));

	Raw.ForwardSpeed = 1.0f;
	Movement = Interpreter.InterpretRawMovement(Raw, FMotionWeenie{true, 0.0f});
	assert(Movement.Forward.Command == Command::RunForward && Movement.Forward.Rate == 0.0f);

	Raw.ForwardSpeed = std::numeric_limits<float>::quiet_NaN();
	Raw.SidestepCommand = Command::SidestepRight;
	Raw.SidestepSpeed = Raw.ForwardSpeed;
	Movement = Interpreter.InterpretRawMovement(Raw);
	assert(Movement.Forward.Command == Command::WalkForward && std::isnan(Movement.Forward.Rate));
	assert(std::isnan(Movement.Sidestep.Rate));
}

int main()
{
	assert(CalculateRunRate(200, 0.5f) == 2.375f);
	assert(CalculateRunRate(200, 1.0f) == 2.375f);
	assert(CalculateRunRate(200, 1.5f) == 1.6875f);
	assert(CalculateRunRate(200, 2.0f) == 1.0f);
	assert(CalculateRunRate(800, 3.0f) == 4.5f);
	TestHoldRun();
	TestRateFallback();
	TestAdjustmentBoundaries();
}
