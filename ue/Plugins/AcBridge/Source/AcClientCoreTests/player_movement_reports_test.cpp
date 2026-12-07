#include "../AcClientCore/Private/AcCore/AcPlayerMovementReports.h"
#include "AcCore/AcMotionInterpreter.h"

#include <cassert>

int main()
{
	using namespace AcCore;
	FPlayerMovementReports Reports;
	FObjectPosition Position{0xABCD0001u, {}, {1.0f, 0.0f, 0.0f, 0.0f}};
	const FMotionTimestamps Stamps{9, 8, 7, 6};
	FDatPlane Plane{{0, 0, 1}, 0};
	FAutonomousPosition PositionEvent;
	FMoveToState MovementEvent;
	FJump JumpEvent;

	Reports.CheckPosition(2.0, Position, Stamps, Plane, false);
	assert(Reports.TakeAction(1).empty());
	Reports.CheckPosition(2.0, Position, Stamps, Plane, true);
	std::vector<uint8_t> Bytes = Reports.TakeAction(2);
	assert(DecodeAutonomousPosition(Bytes.data(), Bytes.size(), PositionEvent));
	assert(PositionEvent.Sequence == 2 && PositionEvent.Position.CellId == Position.CellId && PositionEvent.bHasContact);
	assert(PositionEvent.Timestamps.Instance == 9 && PositionEvent.Timestamps.ServerControl == 8);
	assert(PositionEvent.Timestamps.Teleport == 7 && PositionEvent.Timestamps.ForcePosition == 6);
	Reports.CheckPosition(3.0, Position, Stamps, Plane, true);
	assert(Reports.TakeAction(3).empty());

	FRawMotionState Raw;
	Raw.ForwardCommand = MotionCommand::WalkForward;
	Raw.CurrentHoldKey = 2;
	Reports.MotionChanged(4.0, Raw, Position, Stamps, true, false);
	Bytes = Reports.TakeAction(3);
	assert(DecodeMoveToState(Bytes.data(), Bytes.size(), MovementEvent));
	assert(MovementEvent.Sequence == 3 && MovementEvent.State.ForwardCommand == Raw.ForwardCommand);
	assert(MovementEvent.State.CurrentHoldKey == 2 && MovementEvent.bHasContact && !MovementEvent.bLongJumpMode);

	Position.Origin.X = 3.0f;
	Reports.CheckPosition(4.999, Position, Stamps, Plane, true);
	assert(Reports.TakeAction(4).empty());
	Reports.CheckPosition(5.0, Position, Stamps, Plane, true);
	Bytes = Reports.TakeAction(4);
	assert(DecodeAutonomousPosition(Bytes.data(), Bytes.size(), PositionEvent));
	assert(PositionEvent.Position.Origin.X == 3.0f);

	Plane.Distance = 0.0002f;
	Reports.CheckPosition(5.001, Position, Stamps, Plane, true);
	Bytes = Reports.TakeAction(5);
	assert(DecodeAutonomousPosition(Bytes.data(), Bytes.size(), PositionEvent));
	Position.CellId++;
	Reports.CheckPosition(5.002, Position, Stamps, Plane, false);
	assert(Reports.TakeAction(6).empty());
	Reports.CheckPosition(5.003, Position, Stamps, Plane, true);
	Bytes = Reports.TakeAction(6);
	assert(DecodeAutonomousPosition(Bytes.data(), Bytes.size(), PositionEvent));
	assert(PositionEvent.Position.CellId == Position.CellId);

	Reports.Jump(0.25f, {0, 4.0f, 2.5f}, Position, Stamps);
	Bytes = Reports.TakeAction(7);
	assert(DecodeJump(Bytes.data(), Bytes.size(), JumpEvent));
	assert(JumpEvent.Sequence == 7 && JumpEvent.Extent == 0.25f && JumpEvent.Velocity.Y == 4.0f);
	assert(Reports.TakeAction(8).empty());
}
