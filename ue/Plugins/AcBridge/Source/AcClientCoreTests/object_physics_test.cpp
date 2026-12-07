#include "AcCore/AcObjectUpdate.h"
#include "AcCore/AcRemotePositionManager.h"
#include "AcCore/AcSmartBoxFrame.h"

#include <array>
#include <cassert>
#include <cmath>

using AcCore::AdvanceObject;
using AcCore::FDatLandBlock;
using AcCore::FDatSphere;
using AcCore::FObjectUpdateBody;
using AcCore::FObjectUpdateState;
using AcCore::FSphereTransitionWorld;
using AcCore::FTransitionContact;
using AcCore::FTransitionPosition;

static constexpr uint32_t FirstCell = 0x11220001;

static FObjectUpdateState MakeObject(float X = 10.0f, float Z = 0.0f)
{
	FObjectUpdateState State{};
	State.CellId = FirstCell;
	State.Frame.Origin = {X, 7.0f, Z};
	State.bCellResolved = true;
	State.bActive = true;
	return State;
}

static bool IsClose(float Left, float Right)
{
	return std::abs(Left - Right) < 0.0001f;
}

static void CheckClock(const FSphereTransitionWorld& World)
{
	FObjectUpdateState State = MakeObject();
	assert(AdvanceObject(State, {}, World, 0.0001).Substeps == 0 && State.UpdateTime == 0.0001);
	State.UpdateTime = 0.0;
	assert(AdvanceObject(State, {}, World, 0.0002f).Substeps == 1);
	State.UpdateTime = 0.0;
	assert(AdvanceObject(State, {}, World, 0.22).Substeps == 1 && State.UpdateTime == 0.2);
	assert(AdvanceObject(State, {}, World, 0.24).Substeps == 1 && State.UpdateTime == 0.24);
	State.UpdateTime = 0.0;
	assert(AdvanceObject(State, {}, World, 0.46).Substeps == 3 && State.UpdateTime == 0.46);
	assert(AdvanceObject(State, {}, World, 3.0).Substeps == 0 && State.UpdateTime == 3.0);
	assert(AdvanceObject(State, {}, World, 2.0).Substeps == 0 && State.UpdateTime == 2.0);

	State.bParented = true;
	assert(AdvanceObject(State, {}, World, 2.1).Substeps == 0 && !State.bActive && State.UpdateTime == 2.0);
	State.bParented = false;
	const FTransitionPosition Distant{FirstCell, {110, 7, 0}};
	AcCore::FObjectUpdateInput Input;
	Input.Player = Distant;
	assert(AdvanceObject(State, {}, World, 2.2, Input).Substeps == 0 && !State.bActive);
	const FTransitionPosition InRange{FirstCell, {106, 7, 0}};
	Input.Player = InRange;
	assert(AdvanceObject(State, {}, World, 2.3, Input).Substeps == 0);
	assert(State.bActive && State.UpdateTime == 2.3);
	assert(AdvanceObject(State, {}, World, 2.4, Input).Substeps == 1);
}

static void CheckInertia(const FSphereTransitionWorld& World, const FObjectUpdateBody& Body)
{
	FObjectUpdateState State = MakeObject(10.0f, 10.0f);
	State.PhysicsFlags = 0x400;
	State.Omega.Z = 1.0f;
	assert(AdvanceObject(State, Body, World, 0.1).Substeps == 1);
	assert(State.Frame.Origin.Z == 10.0f && IsClose(State.Velocity.Z, -0.98f));
	assert(IsClose(State.Frame.Z, std::sin(0.05f)));
	AdvanceObject(State, Body, World, 0.2);
	assert(IsClose(State.Frame.Origin.Z, 9.853f) && IsClose(State.Velocity.Z, -1.96f));
	assert(IsClose(State.CachedVelocity.Z, -1.47f) && !State.Contact);

	State = MakeObject(10.0f, 10.0f);
	State.Velocity.X = 100.0f;
	AdvanceObject(State, Body, World, 0.1);
	assert(State.Velocity.X == 50.0f && IsClose(State.Frame.Origin.X, 15.0f));
	const float PreviousX = State.Frame.Origin.X;
	State.Velocity.X = 0.25f;
	AdvanceObject(State, Body, World, 0.2);
	assert(State.Velocity.X == 0.0f && State.Frame.Origin.X == PreviousX);

	State = MakeObject(10.0f, 10.0f);
	State.Velocity.X = 4.0f;
	State.Omega.Z = 1.0f;
	AdvanceObject(State, {}, World, 0.1);
	assert(State.Frame.Origin.X == 10.0f && State.CachedVelocity.X == 0.0f && State.Frame.Z != 0.0f);
}

static void CheckNativeFallClock(const FSphereTransitionWorld& World, const FObjectUpdateBody& Body)
{
	// A standing jump at its apex has no horizontal velocity. A 25 ms frame
	// builds too little fall speed to escape the inertia stop threshold.
	FObjectUpdateState Player = MakeObject(10.0f, 0.35f);
	Player.PhysicsFlags = 0x400;
	Player.bHasMovementManager = true;
	Player.UpdateTime = 1.0;
	AcCore::TNativeSmartBoxFrames<int> Frames;
	assert(Frames.Pump(1.0, [](bool) {}, [](int) {}));
	while (Frames.GetDeadline() <= 1.5 && !Player.bWalkable)
	{
		const double Now = Frames.GetDeadline();
		assert(Frames.Pump(Now, [&](bool) { AdvanceObject(Player, Body, World, Now); }, [](int) {}));
	}
	assert(Player.bWalkable && Player.Contact && IsClose(Player.Frame.Origin.Z, 0.0f));
}

static void CheckContact(const FSphereTransitionWorld& World, FObjectUpdateBody Body)
{
	FObjectUpdateState State = MakeObject(191.9f);
	State.CellId = 0x11220039;
	State.Contact = FTransitionContact{State.CellId, {{0, 0, 1}, 0}};
	State.bWalkable = true;
	State.PhysicsFlags = 0x400;
	State.Velocity = {4.0f, 0.0f, -1.0f};
	State.Omega.Z = 1.0f;
	Body.Friction = 0.75f;
	AdvanceObject(State, Body, World, 0.1);
	const float ExpectedVelocity = 4.0f * std::pow(0.25f, 0.1f);
	assert(State.CellId == 0x12220001 && IsClose(State.Frame.Origin.X, -0.1f + ExpectedVelocity * 0.1f));
	assert(State.Contact && State.Contact->CellId == State.CellId && State.bWalkable);
	assert(IsClose(State.CachedVelocity.X, ExpectedVelocity));
	assert(State.CachedVelocity.Z == 0.0f && State.Velocity.Z == 0.0f && State.Omega.Z == 0.0f);
	State.Velocity = {};
	AdvanceObject(State, Body, World, 0.2);
	assert(State.Contact && State.bWalkable && !State.bActive && State.CachedVelocity.X == 0.0f);

	State = MakeObject(10.0f, 0.25f);
	State.PhysicsFlags = 0x400;
	State.Velocity.Z = -4.0f;
	AdvanceObject(State, Body, World, 0.1);
	assert(State.CellId == FirstCell && State.Contact && State.bWalkable);
	assert(IsClose(State.Frame.Origin.Z, 0.0f));
	assert(IsClose(State.Velocity.Z, 0.249f) && State.SlidingNormal);

	State = MakeObject(10.0f, 0.1f);
	State.Velocity.Z = -2.0f;
	Body.Elasticity = 0.25f;
	AdvanceObject(State, Body, World, 0.1);
	assert(State.bWalkable && State.Contact && IsClose(State.Velocity.Z, 0.5f));
	AdvanceObject(State, Body, World, 0.2);
	assert(!State.Contact && !State.bWalkable && IsClose(State.Frame.Origin.Z, 0.05f));
}

static void CheckLedgeState()
{
	std::array<float, 256> Heights{};
	Heights[1] = -40.0f;
	FSphereTransitionWorld World(Heights);
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	Block.Heights[18] = 1;
	Block.Heights[19] = 1;
	World.AddLandBlock(Block);

	FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{0, 0, 0.5f}, 0.5f};
	Body.StepDownHeight = 0.4f;
	FObjectUpdateState Ordinary = MakeObject(23.9f);
	Ordinary.Velocity = {2.0f, 2.0f, 0};
	Ordinary.Contact = FTransitionContact{FirstCell, {{0, 0, 1}, 0}};
	Ordinary.bWalkable = true;
	Ordinary.bHasMovementManager = true;

	FObjectUpdateState Protected = Ordinary;
	Protected.PhysicsFlags = 0x00400000;
	AdvanceObject(Protected, Body, World, 0.1);
	assert(Protected.CellId == FirstCell && Protected.bWalkable);
	assert(IsClose(Protected.Frame.Origin.X, 23.9f) && IsClose(Protected.Frame.Origin.Y, 7.2f));

	FObjectUpdateState Airborne = Ordinary;
	Airborne.PhysicsFlags = Protected.PhysicsFlags;
	Airborne.Contact.reset();
	Airborne.bWalkable = false;
	Airborne.Velocity.Z = 2.0f;
	AdvanceObject(Airborne, Body, World, 0.1);
	assert(Airborne.CellId == 0x11220009 && !Airborne.Contact);
	assert(IsClose(Airborne.Frame.Origin.X, 24.1f) && IsClose(Airborne.Frame.Origin.Z, 0.2f));

	AdvanceObject(Ordinary, Body, World, 0.1);
	assert(Ordinary.CellId == 0x11220009 && !Ordinary.Contact);
}

static void CheckRecordedMissileCrossing()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x0603FFFF;
	World.AddLandBlock(Block);
	FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{}, 0.1f};
	FObjectUpdateState State = MakeObject();
	State.CellId = 0x06030032;
	State.PhysicsFlags = 0x28B48;
	State.Frame.Origin = {144.43759155f, 47.98797607f, 26.55187035f};
	State.Velocity = {-11.48542118f, -9.61366940f, -0.81393290f};
	Body.Friction = 0.95f;

	// Outdoor 475349-475352. The second tick's time comes from the observed
	// displacement along the launch velocity, between its two publications.
	AdvanceObject(State, Body, World, 0.01986450);
	assert(State.CellId == 0x06030032 && !State.Contact && !State.bWalkable);
	assert(IsClose(State.Frame.Origin.X, 144.20944214f));
	assert(IsClose(State.Frame.Origin.Y, 47.79700851f));
	assert(IsClose(State.Frame.Origin.Z, 26.53569984f));
	AdvanceObject(State, Body, World, 0.053299);
	assert(State.CellId == 0x0603002A && !State.Contact && !State.bWalkable);
	assert(IsClose(State.Frame.Origin.X, 143.82542419f));
	assert(IsClose(State.Frame.Origin.Y, 47.47556686f));
	assert(IsClose(State.Frame.Origin.Z, 26.50848579f));
	assert(State.Velocity.X == -11.48542118f && State.Velocity.Z == -0.81393290f);
}

static void CheckMissileImpact()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{}, 0.25f};
	Body.StepDownHeight = 0.5f;
	AcCore::FTransitionCollisionObject Projectile{};
	Projectile.CellId = FirstCell;
	Projectile.Position.Origin = {10.25f, 7.0f, 1.0f};
	Projectile.Spheres.push_back({{}, 0.25f});
	Projectile.bMissile = true;
	AcCore::FTransitionCollisionObject Obstruction = Projectile;
	Obstruction.Position.Origin.X = 11.0f;
	Obstruction.bMissile = false;
	World.SetCollisionObjects(FirstCell, {Projectile, Obstruction});
	FObjectUpdateState State = MakeObject(10.0f, 1.0f);
	State.PhysicsFlags = 0x20340;
	State.Velocity = {10, 0, 0};
	AdvanceObject(State, Body, World, 0.1);
	assert(State.CellId == FirstCell && !State.Contact && !State.bWalkable);
	assert(State.Frame.Origin.X == 10.5f);
	assert(State.PhysicsFlags == 0x20000 && State.Velocity.X == 0.0f);
	AdvanceObject(State, Body, World, 0.2);
	assert(State.Frame.Origin.X == 10.5f);

	Obstruction.ObjectId = 2;
	Obstruction.bIgnoresCollisionReports = true;
	World.SetCollisionObjects(FirstCell, {Projectile, Obstruction});
	State = MakeObject(10.0f, 1.0f);
	State.PhysicsFlags = 0x20340;
	State.Velocity = {10, 0, 0};
	AdvanceObject(State, Body, World, 0.1);
	assert(State.Frame.Origin.X == 10.5f && State.Velocity.X == 0.0f);
	assert(State.PhysicsFlags == 0x20340 && !State.Contact);

	State = MakeObject(10.0f, 0.4f);
	State.PhysicsFlags = 0x20440;
	State.Velocity = {10, 0, -4};
	AdvanceObject(State, Body, World, 0.1);
	assert(State.CellId == FirstCell && State.Contact && State.bWalkable);
	assert(IsClose(State.Frame.Origin.X, 10.4f) && State.Frame.Origin.Z == 0.25f);
	assert(State.PhysicsFlags == 0x20400 && State.Velocity.X == 0.0f && State.Velocity.Z == 0.0f);

	const AcCore::FObjectLocation AtObstruction{FirstCell, {{11, 7, 1}, 1}};
	const AcCore::FSphereTransitionResult Placement =
		AcCore::ResolveObjectPlacement(World, AtObstruction, Body, 0x128274, false);
	assert(Placement.bSucceeded && Placement.Position.Origin.X == 11.0f && !Placement.Contact);
}

static void CheckRootMotion(const FSphereTransitionWorld& World, FObjectUpdateBody Body)
{
	constexpr uint32_t Style = 0x8000003D;
	constexpr uint32_t Ready = 0x41000003;
	AcCore::FDatMotionTable Table{};
	Table.DefaultStyle = Style;
	Table.StyleDefaults[Style] = Ready;
	auto& Cycle = Table.Cycles[(Style << 16) | (Ready & 0xFFFFFFu)];
	Cycle.Clips.push_back({0x03000001, 0, 3, 10.0f});
	Cycle.Velocity = AcCore::FDatVector{0, 1.0f, 0};

	AcCore::FDatAnimation Animation{};
	Animation.Frames.resize(4);
	Animation.RootFrames.resize(4, {{0, 0.15f, 0}, 1.0f});
	const auto FindAnimation = [&Animation](uint32_t) { return &Animation; };
	AcCore::FMotionSequence Motion;
	assert(Motion.Initialize(Table, [](uint32_t) { return 4u; }).bAccepted);
	FObjectUpdateState State = MakeObject();
	State.Contact = FTransitionContact{State.CellId, {{0, 0, 1}, 0}};
	State.bWalkable = true;
	State.bHasMovementManager = true;
	State.Frame.W = std::sqrt(0.5f);
	State.Frame.Z = -State.Frame.W;
	Body.Scale = 2.0f;
	AcCore::FObjectUpdateInput Input;
	Input.Motion = &Motion;
	Input.FindAnimation = FindAnimation;
	AdvanceObject(State, Body, World, 0.11, Input);
	assert(IsClose(State.Frame.Origin.X, 10.5f) && IsClose(State.Frame.Origin.Y, 7.0f));
	assert(Motion.GetCursor()->Frame > 1.0 && Motion.GetCursor()->Frame < 2.0);

	State = MakeObject(10.0f, 10.0f);
	AdvanceObject(State, Body, World, 0.11, Input);
	assert(State.Frame.Origin.Y == 7.0f && Motion.GetCursor()->Frame > 2.0);
	State.PhysicsFlags = 0x4000;
	const double Frame = Motion.GetCursor()->Frame;
	AdvanceObject(State, Body, World, 0.18, Input);
	assert(Motion.GetCursor()->Frame == Frame);

	// #7283 A/B: a motion origin share keeps that share of the ground offset the motion carries.
	const auto Walk = [&](const std::function<float()>& Share)
	{
		AcCore::FMotionSequence Sequence;
		assert(Sequence.Initialize(Table, [](uint32_t) { return 4u; }).bAccepted);
		FObjectUpdateState Walker = MakeObject();
		Walker.Contact = FTransitionContact{Walker.CellId, {{0, 0, 1}, 0}};
		Walker.bWalkable = true;
		Walker.bHasMovementManager = true;
		const auto Start = Walker.Frame.Origin;
		AcCore::FObjectUpdateInput WalkInput;
		WalkInput.Motion = &Sequence;
		WalkInput.FindAnimation = FindAnimation;
		WalkInput.MotionOriginScale = Share;
		AdvanceObject(Walker, Body, World, 0.11, WalkInput);
		return std::hypot(Walker.Frame.Origin.X - Start.X, Walker.Frame.Origin.Y - Start.Y);
	};
	const float Full = Walk({});
	const float Half = Walk([] { return 0.5f; });
	const float None = Walk([] { return 0.0f; });
	assert(Full > 0.1f && IsClose(Half, 0.5f * Full) && None == 0.0f);
}

// #7283 motion debug: a walk into another object reports how far collision pushed it off its path, and what it hit.
static void CheckCollisionPush(const FSphereTransitionWorld& OpenWorld, const FObjectUpdateBody& Body)
{
	const auto MakeWalker = []
	{
		FObjectUpdateState State = MakeObject();
		State.Contact = FTransitionContact{State.CellId, {{0, 0, 1}, 0}};
		State.bWalkable = true;
		State.PhysicsFlags = 0x400;
		State.Velocity = {4.0f, 0.0f, 0.0f};
		return State;
	};
	FObjectUpdateState Open = MakeWalker();
	const AcCore::FObjectUpdateResult Clear = AdvanceObject(Open, Body, OpenWorld, 0.1);
	assert(Clear.CollisionPush.X == 0.0f && Clear.CollisionPush.Y == 0.0f && Clear.CollisionObjectId == 0);

	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	AcCore::FTransitionCollisionObject Drudge{};
	Drudge.CellId = FirstCell;
	Drudge.ObjectId = 0x80000007;
	Drudge.Position = {{10.9f, 7.3f, 0.0f}, 1};
	Drudge.Cylinders.push_back({{}, 0.4f, 2.0f});
	World.SetCollisionObjects(FirstCell, {Drudge});
	FObjectUpdateState Blocked = MakeWalker();
	const AcCore::FObjectUpdateResult Pushed = AdvanceObject(Blocked, Body, World, 0.1);
	assert(std::hypot(Pushed.CollisionPush.X, Pushed.CollisionPush.Y) > 0.01f);
	assert(Pushed.CollisionObjectId == Drudge.ObjectId);
}

int main()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	Block.Id = 0x1222FFFF;
	World.AddLandBlock(Block);

	FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{0, 0, 0.4f}, 0.4f};
	Body.StepUpHeight = 0.3f;
	Body.StepDownHeight = 0.4f;
	CheckClock(World);
	CheckInertia(World, Body);
	CheckNativeFallClock(World, Body);
	CheckContact(World, Body);
	CheckLedgeState();
	CheckRecordedMissileCrossing();
	CheckMissileImpact();
	CheckRootMotion(World, Body);
	CheckCollisionPush(World, Body);
}
