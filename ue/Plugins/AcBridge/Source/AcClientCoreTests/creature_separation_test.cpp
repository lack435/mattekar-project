#include "../AcClientCore/Private/AcCore/AcCreatureSeparation.h"
#include "AcCore/AcObjectUpdate.h"

#include <cassert>
#include <cmath>

// #7283 Modern creature separation: soft separation, and the sweep's creature collision modes.
using AcCore::AdvanceObject;
using AcCore::ComputeSeparationVelocities;
using AcCore::ECreatureCollision;
using AcCore::FDatLandBlock;
using AcCore::FDatSphere;
using AcCore::FDatVector;
using AcCore::FObjectUpdateBody;
using AcCore::FObjectUpdateInput;
using AcCore::FObjectUpdateResult;
using AcCore::FObjectUpdateState;
using AcCore::FSphereTransitionWorld;
using AcCore::FTransitionCollisionObject;
using AcCore::FTransitionContact;
using AcCore::FTransitionPosition;

static constexpr uint32_t Cell = 0x11220001u;

static bool IsClose(float Left, float Right)
{
	return std::abs(Left - Right) < 0.0001f;
}

static void CheckSeparation()
{
	// 0.35 m of overlap, 0.2 m past the tolerance, parts two moving bodies at 0.5 * 3 * 0.2 m/s each.
	std::map<uint32_t, FDatVector> Velocities = ComputeSeparationVelocities({{1, {Cell, {10.0f, 7.0f, 0.0f}}, 0.5f, true},
		{2, {Cell, {10.65f, 7.0f, 0.0f}}, 0.5f, true}, {3, {Cell, {20.0f, 7.0f, 0.0f}}, 0.5f, true}});
	assert(IsClose(Velocities[1].X, -0.3f) && IsClose(Velocities[2].X, 0.3f) && Velocities[1].Y == 0.0f);
	assert(!Velocities.count(3));

	// A moving body next to a still one takes the whole ease; the still one is not moved.
	Velocities = ComputeSeparationVelocities({{1, {Cell, {10.0f, 7.0f, 0.0f}}, 0.5f, true},
		{2, {Cell, {10.65f, 7.0f, 0.0f}}, 0.5f, false}});
	assert(IsClose(Velocities[1].X, -0.6f) && !Velocities.count(2));

	// A resting pack settles: still bodies, or overlap within the tolerance, are left alone.
	assert(ComputeSeparationVelocities({{1, {Cell, {10.0f, 7.0f, 0.0f}}, 0.5f, false},
		{2, {Cell, {10.3f, 7.0f, 0.0f}}, 0.5f, false}}).empty());
	assert(ComputeSeparationVelocities({{1, {Cell, {10.0f, 7.0f, 0.0f}}, 0.5f, true},
		{2, {Cell, {10.9f, 7.0f, 0.0f}}, 0.5f, true}}).empty());

	// Deep overlap is capped; bodies on one spot still part.
	Velocities = ComputeSeparationVelocities({{1, {Cell, {10.0f, 7.0f, 0.0f}}, 1.0f, true},
		{2, {Cell, {10.0f, 7.0f, 0.0f}}, 1.0f, true}});
	assert(IsClose(std::hypot(Velocities[1].X, Velocities[1].Y), AcCore::FCreatureSeparationTuning{}.MaxSpeed));
	assert(IsClose(Velocities[1].X, -Velocities[2].X));
}

static FObjectUpdateState MakeWalker()
{
	FObjectUpdateState State{};
	State.CellId = Cell;
	State.Frame.Origin = {10.0f, 7.0f, 0.0f};
	State.bCellResolved = true;
	State.bActive = true;
	State.Contact = FTransitionContact{Cell, {{0, 0, 1}, 0}};
	State.bWalkable = true;
	State.PhysicsFlags = 0x400;
	State.Velocity = {4.0f, 0.0f, 0.0f};
	return State;
}

static float Pushed(const FSphereTransitionWorld& World, const FObjectUpdateInput& Input)
{
	FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{0, 0, 0.4f}, 0.4f};
	Body.StepUpHeight = 0.3f;
	Body.StepDownHeight = 0.4f;
	FObjectUpdateState State = MakeWalker();
	const FObjectUpdateResult Result = AdvanceObject(State, Body, World, 0.1, Input);
	return std::hypot(Result.CollisionPush.X, Result.CollisionPush.Y);
}

static void CheckCollisionModes()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	FTransitionCollisionObject Drudge{};
	Drudge.CellId = Cell;
	Drudge.ObjectId = 0x80000007;
	Drudge.bIsCreature = true;
	Drudge.Position = {{10.9f, 7.3f, 0.0f}, 1};
	Drudge.Cylinders.push_back({{}, 0.4f, 2.0f});
	World.SetCollisionObjects(Cell, {Drudge});

	FObjectUpdateInput Input;
	assert(Pushed(World, Input) > 0.01f);
	Input.CreatureCollision = ECreatureCollision::Ignore;
	assert(Pushed(World, Input) == 0.0f);

	// The block pushes it back, away from a server position ahead of it: the server has it past, so pass through.
	Input.CreatureCollision = ECreatureCollision::ServerGuided;
	Input.ServerHint = FTransitionPosition{Cell, {12.0f, 7.0f, 0.0f}};
	assert(Pushed(World, Input) == 0.0f);
	// The server has it behind: the block stands.
	Input.ServerHint = FTransitionPosition{Cell, {8.0f, 7.0f, 0.0f}};
	assert(Pushed(World, Input) > 0.01f);

	// Players still block in every mode.
	Drudge.DescriptionFlags = 0x8;
	World.SetCollisionObjects(Cell, {Drudge});
	Input.CreatureCollision = ECreatureCollision::Ignore;
	assert(Pushed(World, Input) > 0.01f);

	// Separation moves it through the sweep, on top of its own motion.
	World.SetCollisionObjects(Cell, {});
	FObjectUpdateInput Separating;
	Separating.SeparationVelocity = {0.0f, 1.0f, 0.0f};
	FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{0, 0, 0.4f}, 0.4f};
	FObjectUpdateState State = MakeWalker();
	AdvanceObject(State, Body, World, 0.1, Separating);
	assert(IsClose(State.Frame.Origin.Y, 7.1f) && State.Frame.Origin.X > 10.0f);
}

int main()
{
	CheckSeparation();
	CheckCollisionModes();
}
