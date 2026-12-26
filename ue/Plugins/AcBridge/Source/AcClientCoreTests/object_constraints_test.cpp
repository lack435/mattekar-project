#include "AcCore/AcObjectPositionConstraints.h"
#include "AcCore/AcRemotePositionManager.h"
#include "../AcClientCore/Private/AcCore/AcObjectFrame.h"

#include <cassert>
#include <cmath>
#include <limits>
#include <vector>

using AcCore::FDatFrame;
using AcCore::FObjectPositionConstraints;
using AcCore::FObjectUpdateState;
using AcCore::FStickyTargetChange;
using AcCore::FTransitionContact;
using AcCore::FTransitionPosition;

static constexpr uint32_t Cell = 0x11220001;

static FObjectUpdateState MakeState()
{
	FObjectUpdateState State{};
	State.CellId = Cell;
	State.Frame.Origin = {10, 10, 0};
	State.Contact = FTransitionContact{Cell, {{0, 0, 1}, 0}};
	State.bWalkable = true;
	State.bCellResolved = true;
	State.bActive = true;
	State.bHasMovementManager = true;
	return State;
}

static void CheckStickyTracking()
{
	std::vector<FStickyTargetChange> Events;
	FObjectPositionConstraints Manager([&](const FStickyTargetChange& Change) { Events.push_back(Change); });
	const FObjectUpdateState State = MakeState();
	FDatFrame Local{{1, 0, 0}, 1};
	Manager.StickTo({100, 0.4f, 20}, 36000.0);
	Manager.UpdateTarget(101, FTransitionPosition{Cell, {100, 100, 0}});
	Manager.AdjustOffset(State, {}, 0.4f, 0.0f, 0.1f, Local);
	assert(Local.Origin.X == 1.0f && Events.size() == 1 && Events[0].TrackTarget == 100u);
	Manager.UpdateTarget(100, FTransitionPosition{Cell, {10.5f, 10, 0}});
	Manager.AdjustOffset(State, {}, 0.4f, 0.0f, 0.1f, Local);
	assert(std::abs(Local.Origin.X + 0.6f) < 0.0001f);

	const AcCore::FStickyTargetLookup FindLive = [](uint32_t ObjectId) -> std::optional<FTransitionPosition>
	{
		assert(ObjectId == 100);
		return FTransitionPosition{Cell, {10.5f, 10, 2}};
	};
	Manager.AdjustOffset(State, FindLive, 0.4f, 0.0f, 0.1f, Local);
	assert(std::abs(Local.Origin.X - (std::sqrt(4.25f) - 1.1f)) < 0.0001f);
	assert(Local.Origin.Z == 0 && std::abs(std::abs(Local.Z) - std::sqrt(0.5f)) < 0.0001f);

	Manager.StickTo({102, 0.4f, 0}, 36000.0);
	assert(Events.size() == 3 && Events[1].bClearTarget && Events[1].CancelMoveTo == 0x36u);
	assert(Events[2].TrackTarget == 102u);
	Manager.FinishSubstep(36001.0);
	assert(Manager.HasStickyTarget() && Events.size() == 3);
	Manager.FinishSubstep(36001.00001);
	assert(!Manager.HasStickyTarget() && Events.size() == 4 && Events.back().bClearTarget);

	Manager.StickTo({103, 0.4f, 0}, 36001.0);
	Manager.UpdateTarget(103, std::nullopt);
	assert(!Manager.HasStickyTarget() && Events.back().CancelMoveTo == 0x36u);
}

static void CheckDistanceConstraint()
{
	FObjectUpdateState State = MakeState();
	FObjectPositionConstraints Manager;
	Manager.ConstrainTo(State, {Cell, {10, 40, 0}});
	FDatFrame Local{{8, 0, 0}, 1};
	Manager.AdjustOffset(State, {}, 0, 0, 0.1f, Local);
	assert(Local.Origin.X == 4.0f && !Manager.IsFullyConstrained());
	Local.Origin.X = 40.0f;
	Manager.AdjustOffset(State, {}, 0, 0, 0.1f, Local);
	assert(Local.Origin.X == 16.0f && Manager.IsFullyConstrained());
	Local.Origin.X = 8.0f;
	Manager.AdjustOffset(State, {}, 0, 0, 0.1f, Local);
	assert(Local.Origin.X == 0.0f);
	State.Contact.reset();
	Local.Origin.X = 8.0f;
	Manager.AdjustOffset(State, {}, 0, 0, 0.1f, Local);
	assert(Local.Origin.X == 8.0f);
	Manager.Unconstrain();
	assert(Manager.IsFullyConstrained());

	State.Contact = FTransitionContact{Cell, {{0, 0, 1}, 0}};
	State.CellId = 0x11220100;
	Manager.ConstrainTo(State, {State.CellId, {10, 27, 0}});
	Local.Origin.X = 5.0f;
	Manager.AdjustOffset(State, {}, 0, 0, 0.1f, Local);
	assert(Local.Origin.X == 1.0f && !Manager.IsFullyConstrained());
}

static void CheckSameSubstep()
{
	FObjectUpdateState State = MakeState();
	const auto Resolve = [](const AcCore::FObjectLocation& Target)
	{
		return AcCore::FSphereTransitionResult{{Target.CellId, Target.Frame.Origin},
			FTransitionContact{Target.CellId, {{0, 0, 1}, 0}}, true, true};
	};
	std::vector<FStickyTargetChange> Events;
	FObjectPositionConstraints Manager([&](const FStickyTargetChange& Change) { Events.push_back(Change); });
	AcCore::FRemotePositionManager Remote({}, Resolve);
	AcCore::FPositionPack Packet{};
	Packet.CellId = Cell;
	Packet.Origin = {10, 16, 0};
	Packet.Rotation.W = 1;
	Packet.bHasContact = true;
	Packet.PositionTimestamp = 1;
	assert(Remote.ApplyPosition(State, Packet, 2, false) == AcCore::ERemotePositionUpdate::Queued);
	Manager.StickTo({33, 0.4f, 0}, 0.0);
	Manager.UpdateTarget(33, FTransitionPosition{Cell, {14, 10, 0}});
	Manager.ConstrainTo(State, {Cell, {10, 40, 0}});
	AcCore::FObjectUpdateInput Input;
	Input.Constraints = &Manager;
	Input.RemotePosition = &Remote;
	AcCore::FObjectUpdateBody Body{};
	Body.Sphere = AcCore::FDatSphere{{0, 0, 0.4f}, 0.4f};
	Body.Radius = 0.4f;
	AcCore::FSphereTransitionWorld World({});
	AcCore::FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	AcCore::AdvanceObject(State, Body, World, 0.1, Input);
	assert(std::abs(State.Frame.Origin.X - 10.75f) < 0.0001f && State.Frame.Origin.Y == 10.0f);

	Packet.PositionTimestamp = 2;
	Packet.TeleportTimestamp = 1;
	assert(Remote.ApplyPosition(State, Packet, 2, false, &Manager) == AcCore::ERemotePositionUpdate::Teleported);
	assert(!Remote.IsInterpolating() && !Manager.HasStickyTarget());
	assert(Events.size() == 3 && Events[1].CancelMoveTo == 0x3cu && Events[2].CancelMoveTo == 0x36u);
}

// The player's frame goes back to the server, so a turn or facing that is not a number must not enter it.
static void CheckFrameStaysFinite()
{
	const float NotANumber = std::numeric_limits<float>::quiet_NaN();
	const auto IsFinite = [](const FDatFrame& Frame)
	{
		return std::isfinite(Frame.W) && std::isfinite(Frame.X) && std::isfinite(Frame.Y) && std::isfinite(Frame.Z);
	};
	FDatFrame Turned{{1, 2, 3}, 1};
	AcCore::ObjectFrame::RotateWorld(Turned, {0, 0, NotANumber});
	assert(IsFinite(Turned) && Turned.Origin.X == 1.0f);
	FDatFrame Faced{{}, 0.6f, 0, 0, 0.8f};
	AcCore::ObjectFrame::SetFacing(Faced, {NotANumber, 0, 0});
	AcCore::ObjectFrame::SetFacing(Faced, {0, 1, NotANumber});
	AcCore::ObjectFrame::SetFacing(Faced, {0, 0, 0});
	assert(Faced.W == 0.6f && Faced.Z == 0.8f);
}

int main()
{
	CheckStickyTracking();
	CheckDistanceConstraint();
	CheckSameSubstep();
	CheckFrameStaysFinite();
}
