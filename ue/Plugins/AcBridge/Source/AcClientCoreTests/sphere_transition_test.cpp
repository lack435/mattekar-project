#include "AcCore/AcObjectUpdate.h"

#include <array>
#include <cassert>
#include <cmath>
#include <initializer_list>
#include <utility>

using AcCore::FDatCellPortal;
using AcCore::FDatBspNode;
using AcCore::FDatCellStruct;
using AcCore::FDatEnvCell;
using AcCore::FDatEnvironment;
using AcCore::FDatLandBlock;
using AcCore::FDatPolygon;
using AcCore::FDatSphere;
using AcCore::FDatVector;
using AcCore::FSphereTransitionInput;
using AcCore::FSphereTransitionResult;
using AcCore::FSphereTransitionWorld;
using AcCore::FTransitionContact;

static void CheckDryLand()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	FSphereTransitionInput Input{};
	Input.Start = {0x11220001, {23.9f, 7, 0}};
	Input.Target = {0x11220009, {24.3f, 7, 0}};
	Input.Sphere = {{0, 0, 0.4f}, 0.4f};
	Input.Contact = FTransitionContact{Input.Start.CellId, {{0, 0, 1}, 0}};
	Input.StepUpHeight = 0.3f;
	Input.StepDownHeight = 0.4f;
	const FSphereTransitionResult Crossed = World.Sweep(Input);
	assert(Crossed.bSucceeded && Crossed.Position.CellId == Input.Target.CellId);
	assert(std::abs(Crossed.Position.Origin.X - 24.3f) < 0.0001f);
	assert(Crossed.bWalkable && Crossed.Contact && Crossed.Contact->CellId == Input.Target.CellId);

	Input.Target = Input.Start;
	Input.Target.Origin.X += 0.0001f;
	const FSphereTransitionResult Stopped = World.Sweep(Input);
	assert(!Stopped.bSucceeded && Stopped.Position.CellId == Input.Start.CellId);
	assert(Stopped.Position.Origin.X == Input.Start.Origin.X);

	Block.Id = 0x1222FFFF;
	World.AddLandBlock(Block);
	Input.Start = {0x11220039, {191.9f, 7, 0}};
	Input.Target = {0x12220001, {0.3f, 7, 0}};
	Input.Contact = FTransitionContact{Input.Start.CellId, {{0, 0, 1}, 0}};
	const FSphereTransitionResult Rebased = World.Sweep(Input);
	assert(Rebased.bSucceeded && Rebased.Position.CellId == Input.Target.CellId);
	assert(std::abs(Rebased.Position.Origin.X - 0.3f) < 0.0001f);
	assert(Rebased.bWalkable && Rebased.Contact && Rebased.Contact->CellId == Input.Target.CellId);
}

static void CheckObjectCollision(const FSphereTransitionWorld& World, uint32_t CellId)
{
	AcCore::FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{0, 0, 0.5f}, 0.5f};
	Body.Elasticity = 0.25f;
	AcCore::FObjectUpdateState Start{};
	Start.CellId = CellId;
	Start.Frame.Origin = {0.6f, 0, 1};
	Start.Velocity = {-2, 1, 0};
	Start.bCellResolved = true;
	Start.bActive = true;

	AcCore::FObjectUpdateState State = Start;
	AcCore::AdvanceObject(State, Body, World, 0.1);
	assert(State.Velocity.X == 0.5f && State.Velocity.Y == 1.0f);
	assert(State.Frame.Origin.X == Start.Frame.Origin.X && State.CachedVelocity.Y == 0.0f);
	assert(State.SlidingNormal && State.SlidingNormal->X == 1.0f);

	// A vector update points back towards the wall. The saved slide carries this step along it.
	State.Velocity = Start.Velocity;
	AcCore::AdvanceObject(State, Body, World, 0.2);
	assert(State.Frame.Origin.X == Start.Frame.Origin.X && std::abs(State.Frame.Origin.Y - 0.1f) < 0.0001f);
	assert(State.Velocity.X == Start.Velocity.X && !State.SlidingNormal);

	State = Start;
	State.PhysicsFlags = 0x20000;
	AcCore::AdvanceObject(State, Body, World, 0.1);
	assert(State.Velocity.X == 0.0f && State.Velocity.Y == 0.0f && State.SlidingNormal);

	State = Start;
	State.Contact = FTransitionContact{CellId, {{0, 0, 1}, -1}};
	State.bWalkable = true;
	State.PhysicsFlags = 0x400;
	State.StationaryFallFrames = 1;
	State.Velocity.Y = 0.0f;
	AcCore::AdvanceObject(State, Body, World, 0.1);
	assert(State.Velocity.X == 0.0f && State.CachedVelocity.X == 0.0f);
	assert(State.Contact && State.bWalkable && State.SlidingNormal && State.StationaryFallFrames == 0);
	State.Velocity.X = -2.0f;
	State.StationaryFallFrames = 1;
	AcCore::AdvanceObject(State, Body, World, 0.2);
	assert(State.Velocity.X == -2.0f && State.Contact && State.SlidingNormal && State.StationaryFallFrames == 1);

	State = Start;
	State.Frame.Origin = {1, 0, 2.9f};
	State.PhysicsFlags = 0x400;
	for (uint8_t Step = 1; Step <= 3; ++Step)
	{
		// Feed the same upward impulse between substeps to keep testing the blocked ceiling.
		State.Velocity = {0, 0, 3};
		AcCore::AdvanceObject(State, Body, World, Step * 0.1);
		assert(State.Frame.Origin.Z == 2.9f && State.CachedVelocity.Z == 0.0f);
		assert(State.SlidingNormal && State.SlidingNormal->Z == 0.0f);
		assert(State.StationaryFallFrames == (Step < 3 ? Step : 0));
		assert(State.bWalkable == (Step == 3));
		assert(Step == 1 ? State.Velocity.Z < 0.0f : State.Velocity.Z == 0.0f);
	}
	assert(State.Contact && State.Contact->CellId == CellId);
	assert(std::abs(State.Contact->Plane.Distance + State.Frame.Origin.Z) < 0.0001f);

	// A failed primary BSP adjustment discards the fallback plane before validation.
	FSphereTransitionInput Takeoff{};
	Takeoff.Start = {CellId, {1, 0, 2.9f}};
	Takeoff.Target = {CellId, {1, 0, 3.15f}};
	Takeoff.Sphere = *Body.Sphere;
	Takeoff.LastContact = State.Contact;
	Takeoff.bGravity = true;
	const FSphereTransitionResult Blocked = World.Sweep(Takeoff);
	assert(Blocked.bSucceeded && !Blocked.Contact && Blocked.StationaryFallFrames == 1);
	assert(Blocked.bClearedVelocity && Blocked.CollisionNormal && Blocked.CollisionNormal->Z == 1.0f);

	// The direct secondary-sphere collision reaches validation with the fallback plane still valid.
	Takeoff.Start.Origin.Z = 2.4f;
	Takeoff.Target.Origin.Z = 2.65f;
	Takeoff.SecondarySphere = FDatSphere{{0, 0, 1}, 0.5f};
	Takeoff.LastContact->Plane.Distance = -2.4f;
	const FSphereTransitionResult Recovered = World.Sweep(Takeoff);
	assert(Recovered.bSucceeded && Recovered.bWalkable && Recovered.StationaryFallFrames == 1);
	assert(Recovered.Contact && Recovered.Contact->CellId == CellId && Recovered.bClearedVelocity);
}

static void CheckBuilding()
{
	FSphereTransitionWorld World({});
	FDatEnvironment Environment{};
	Environment.Id = 0x0D000001;
	FDatCellStruct& Shape = Environment.Cells[1];
	Shape.CellBsp = std::make_unique<FDatBspNode>();
	Shape.CellBsp->SplittingPlane = {{1, 0, 0}, 0};
	Shape.PhysicsBsp = std::make_unique<FDatBspNode>();
	Shape.PhysicsBsp->Tag = 0x4C454146;
	Shape.PhysicsBsp->Sphere = FDatSphere{{0, 0, 2}, 20};
	Shape.PhysicsBsp->PolygonIds = {1, 2};
	Shape.Vertices = {{1, {0, -5, 0}}, {2, {0, 5, 0}}, {3, {0, 5, 5}}, {4, {0, -5, 5}},
		{5, {0, -5, 4}}, {6, {0, 5, 4}}, {7, {5, 5, 4}}, {8, {5, -5, 4}}};
	FDatPolygon Wall{};
	Wall.VertexIds = {1, 2, 3, 4};
	Shape.PhysicsPolygons[1] = std::move(Wall);
	FDatPolygon Ceiling{};
	Ceiling.VertexIds = {5, 6, 7, 8};
	Shape.PhysicsPolygons[2] = std::move(Ceiling);
	World.AddEnvironment(std::move(Environment));
	FDatEnvCell Cell{};
	Cell.Id = 0x11220100;
	Cell.EnvironmentId = 0x0D000001;
	Cell.CellStructure = 1;
	Cell.Position.W = 1;
	World.AddInteriorCell(Cell);

	FSphereTransitionInput Input{};
	Input.Start = {Cell.Id, {1, 0, 0}};
	Input.Target = {Cell.Id, {0.3f, 0, 0}};
	Input.Sphere = {{0, 0, 0.5f}, 0.5f};
	Input.Contact = FTransitionContact{Cell.Id, {{0, 0, 1}, 0}};
	Input.StepUpHeight = 0.2f;
	Input.StepDownHeight = 0.4f;
	const FSphereTransitionResult Hit = World.Sweep(Input);
	assert(Hit.bSucceeded && Hit.Position.CellId == Cell.Id);
	assert(Hit.Position.Origin.X >= 0.5f && Hit.Position.Origin.X < 1);

	// With the feet clear of the wall, only the offset upper sphere obstructs.
	Input.Target.Origin.X = 0.6f;
	assert(std::abs(World.Sweep(Input).Position.Origin.X - Input.Target.Origin.X) < 0.0001f);
	Input.SecondarySphere = FDatSphere{{-0.25f, 0, 1.5f}, 0.5f};
	const FSphereTransitionResult UpperHit = World.Sweep(Input);
	assert(UpperHit.bSucceeded && UpperHit.Position.Origin.X == Input.Start.Origin.X);
	assert(UpperHit.bClearedVelocity && UpperHit.CollisionNormal && UpperHit.CollisionNormal->X == 1.0f);
	Input.Contact.reset();
	const FSphereTransitionResult AirborneHit = World.Sweep(Input);
	assert(AirborneHit.bSucceeded && AirborneHit.Position.Origin.X == Input.Start.Origin.X);
	assert(AirborneHit.CollisionNormal && AirborneHit.CollisionNormal->X == 1.0f && !AirborneHit.bClearedVelocity);

	Input.SecondarySphere->Radius = -1;
	assert(!World.Sweep(Input).bSucceeded);
	CheckObjectCollision(World, Cell.Id);
}

static void CheckTerrainSeamSupport()
{
	std::array<float, 256> Heights{};
	Heights[1] = 80;
	Heights[2] = 102;
	Heights[3] = 36;
	Heights[4] = 32;
	Heights[5] = 22;
	Heights[6] = 24;
	FSphereTransitionWorld World(Heights);
	FDatLandBlock Block{};
	Block.Id = 0x0602FFFF;
	Block.Heights[6 * 9 + 3] = 1;
	Block.Heights[7 * 9 + 3] = 2;
	Block.Heights[6 * 9 + 4] = 3;
	Block.Heights[7 * 9 + 4] = 4;
	Block.Heights[6 * 9 + 5] = 5;
	Block.Heights[7 * 9 + 5] = 6;
	World.AddLandBlock(Block);

	// The first sub-step lands on the seam. Its clearance check must keep
	// the grounded state so the steep face does not add a sliding normal.
	FSphereTransitionInput Input{};
	Input.Start = {0x06020035, {149.330002f, 96.0538712f, 35.0802383f}};
	Input.Target = {Input.Start.CellId, {148.787231f, 95.7775955f, 35.0629272f}};
	Input.Sphere = {{0, 0, 0.296296865f}, 0.296296865f};
	Input.Contact = FTransitionContact{Input.Start.CellId, {{0.142494097f, 0.498729348f, 0.854964614f}, -99.1758957f}};
	Input.StepUpHeight = 0.0583481006f;
	Input.StepDownHeight = 0.771406353f;
	const FSphereTransitionResult Result = World.Sweep(Input);
	assert(Result.bSucceeded && Result.Position.CellId == 0x06020034);
	assert(Result.Contact && Result.Contact->CellId == 0x06020034 && !Result.bWalkable);
	assert(std::abs(Result.Position.Origin.Z - 35.6242218f) < 0.0001f);
}

static void AddTestFace(FDatCellStruct& Shape, uint16_t Id,
	std::initializer_list<FDatVector> Points, bool bCollision)
{
	FDatPolygon Face{};
	for (const FDatVector Point : Points)
	{
		const uint16_t VertexId = static_cast<uint16_t>(Shape.Vertices.size() + 1);
		Shape.Vertices.emplace(VertexId, Point);
		Face.VertexIds.push_back(VertexId);
	}
	if (bCollision)
	{
		Shape.PhysicsPolygons.emplace(Id, std::move(Face));
		Shape.PhysicsBsp->PolygonIds.push_back(Id);
	}
	else
	{
		Shape.Polygons.emplace(Id, std::move(Face));
	}
}

static FDatCellStruct& AddTestRoom(FDatEnvironment& Environment)
{
	Environment.Id = 0x0D000001;
	FDatCellStruct& Shape = Environment.Cells[1];
	Shape.CellBsp = std::make_unique<FDatBspNode>();
	Shape.CellBsp->SplittingPlane = {{1, 0, 0}, 0};
	Shape.PhysicsBsp = std::make_unique<FDatBspNode>();
	Shape.PhysicsBsp->Tag = 0x4C454146;
	Shape.PhysicsBsp->Sphere = FDatSphere{{5, 5, 2}, 20};
	return Shape;
}

static FDatEnvCell TestRoom(const FDatEnvironment& Environment)
{
	FDatEnvCell Cell{};
	Cell.Id = 0x11220100;
	Cell.EnvironmentId = Environment.Id;
	Cell.CellStructure = 1;
	Cell.Position.W = 1;
	return Cell;
}

static void CheckUpperSphereAdmitsCell()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	FDatEnvironment Environment{};
	FDatCellStruct& Shape = AddTestRoom(Environment);
	AddTestFace(Shape, 1, {{0, -5, 1}, {0, 5, 1}, {0, 5, 4}, {0, -5, 4}}, true);
	FDatEnvCell Cell = TestRoom(Environment);
	Cell.Position.Origin.X = 5;
	World.AddEnvironment(std::move(Environment));
	World.AddInteriorCell(Cell);

	FSphereTransitionInput Input{};
	Input.Start = {0x11220001, {4, 2, 0.25f}};
	Input.Target = {Input.Start.CellId, {4.3f, 2, 0.25f}};
	Input.Sphere = {{0, 0, 0.5f}, 0.5f};
	Input.SecondarySphere = FDatSphere{{0.5f, 0, 1.5f}, 0.5f};
	const FSphereTransitionResult Unlinked = World.Sweep(Input);
	assert(Unlinked.bSucceeded && Unlinked.Position.Origin.X == Input.Target.Origin.X);

	// The primary is outside the entry BSP's overlap range. The upper
	// sphere admits the entry as a collision candidate, while land owns the point.
	World.AddBuildingEntrance(Input.Start.CellId, Cell.Id);
	const FSphereTransitionResult Blocked = World.Sweep(Input);
	assert(Blocked.bSucceeded && Blocked.Position.CellId == Input.Start.CellId);
	assert(Blocked.Position.Origin.X == Input.Start.Origin.X);
}

static void CheckDeferredSlideRetainsContact()
{
	std::array<float, 256> Heights{};
	Heights[1] = 6;
	FSphereTransitionWorld World(Heights);
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	Block.Heights[9] = 1;
	Block.Heights[10] = 1;
	World.AddLandBlock(Block);
	FDatEnvironment Environment{};
	FDatCellStruct& Shape = AddTestRoom(Environment);
	AddTestFace(Shape, 1, {{5.5f, 0, 2.5f}, {5.5f, 10, 2.5f}, {5.5f, 10, 5}, {5.5f, 0, 5}}, true);
	AddTestFace(Shape, 2, {{5, 0, 0}, {5, 10, 0}, {5, 10, 5}, {5, 0, 5}}, false);
	FDatEnvCell Cell = TestRoom(Environment);
	FDatCellPortal Portal{};
	Portal.Flags = 4;
	Portal.PolygonId = 2;
	Cell.Portals.push_back(Portal);
	World.AddEnvironment(std::move(Environment));
	World.AddInteriorCell(Cell);

	FSphereTransitionInput Input{};
	const float Height = 5.15f * 0.25f;
	Input.Start = {Cell.Id, {4.9f, 2, Height}};
	Input.Target = {Cell.Id, {5.15f, 2.25f, Height}};
	Input.Sphere = {{0, 0, 0.5f}, 0.5f};
	Input.SecondarySphere = FDatSphere{{0, 0, 1.5f}, 0.5f};
	Input.Contact = FTransitionContact{Cell.Id, {{0, 0, 1}, -Height}};
	const FSphereTransitionResult Slid = World.Sweep(Input);
	assert(Slid.bSucceeded && Slid.Position.CellId == Cell.Id);
	assert(std::abs(Slid.Position.Origin.X - Input.Start.Origin.X) < 0.0001f);
	assert(std::abs(Slid.Position.Origin.Y - Input.Target.Origin.Y) < 0.0001f);
	// The retry point is above the terrain. Only the earlier pass can supply its plane.
	assert(Slid.bWalkable && Slid.Contact && Slid.Contact->CellId == 0x11220001);
	assert(Slid.Contact->Plane.Normal.X < -0.2f);
}

static void CheckTwoProbeStepDown()
{
	FSphereTransitionWorld World({});
	FDatEnvironment Environment{};
	FDatCellStruct& Shape = AddTestRoom(Environment);
	AddTestFace(Shape, 1, {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}}, true);
	const FDatEnvCell Cell = TestRoom(Environment);
	World.AddEnvironment(std::move(Environment));
	World.AddInteriorCell(Cell);

	FSphereTransitionInput Input{};
	Input.Sphere = {{0, 0, 0.1f}, 0.1f};
	Input.SecondarySphere = FDatSphere{{0, 0, 0.5f}, 0.1f};
	Input.StepDownHeight = 0.4f;
	for (const float Height : {0.12f, 0.32f})
	{
		Input.Start = {Cell.Id, {2, 2, Height}};
		Input.Target = {Cell.Id, {2.05f, 2, Height}};
		Input.Contact = FTransitionContact{Cell.Id, {{0, 0, 1}, -Height}};
		const FSphereTransitionResult Landed = World.Sweep(Input);
		assert(Landed.bSucceeded && Landed.Position.CellId == Cell.Id);
		assert(Landed.bWalkable && Landed.Contact && Landed.Contact->CellId == Cell.Id);
		assert(std::abs(Landed.Position.Origin.X - Input.Target.Origin.X) < 0.0001f);
		assert(std::abs(Landed.Position.Origin.Z) < 0.0001f);
	}
	// One probe at half the long drop's depth cannot reach the floor.
	Input.StepDownHeight = 0.2f;
	const FSphereTransitionResult Missed = World.Sweep(Input);
	assert(Missed.bSucceeded && !Missed.Contact);
	assert(Missed.Position.Origin.Z == Input.Start.Origin.Z);

	// Neither half-depth probe can reach the floor. Restore the check position.
	Input.StepDownHeight = 0.4f;
	Input.Start.Origin.Z = 0.52f;
	Input.Target.Origin.Z = Input.Start.Origin.Z;
	Input.Contact->Plane.Distance = -Input.Start.Origin.Z;
	const FSphereTransitionResult Restored = World.Sweep(Input);
	assert(Restored.bSucceeded && Restored.Position.CellId == Cell.Id);
	assert(!Restored.Contact && !Restored.bWalkable);
	assert(std::abs(Restored.Position.Origin.X - Input.Target.Origin.X) < 0.0001f);
	assert(Restored.Position.Origin.Z == Input.Target.Origin.Z);
}

static void CheckShallowBspLanding()
{
	FSphereTransitionWorld World({});
	FDatEnvironment Environment{};
	FDatCellStruct& Shape = AddTestRoom(Environment);
	AddTestFace(Shape, 1, {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}}, true);
	FDatEnvCell Cell = TestRoom(Environment);
	Cell.Position.Origin = {40, 40, 72};
	World.AddEnvironment(std::move(Environment));
	World.AddInteriorCell(Cell);

	// The radius puts the centre halfway between two floats at this altitude.
	// Rounding before versus after the movement changes the shallow landing fraction.
	constexpr float Radius = 0.375003814697265625f;
	FSphereTransitionInput Input{};
	Input.Start = {Cell.Id, {42, 42, 72.001f}};
	Input.Target = {Cell.Id, {42, 42.3f, 71.9995f}};
	Input.Sphere = {{0, 0, Radius}, Radius};
	const FSphereTransitionResult Landed = World.Sweep(Input);
	assert(Landed.bSucceeded && Landed.Position.CellId == Cell.Id);
	assert(Landed.bWalkable && Landed.Contact && Landed.Contact->CellId == Cell.Id);
	assert(std::abs(Landed.Position.Origin.Y - 42.1992416f) < 0.0001f);
	assert(std::abs(Landed.Position.Origin.Z - Cell.Position.Origin.Z) < 0.0001f);
}

static void CheckEtherealMover()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	constexpr uint32_t CellId = 0x11220001u;

	const auto MakeCylinder = [&](uint32_t ObjectId, float X, bool bStatic, bool bEthereal)
	{
		AcCore::FTransitionCollisionObject Object{};
		Object.ObjectId = ObjectId;
		Object.CellId = CellId;
		Object.Position = {{X, 5.0f, 0.0f}, 1.0f, 0.0f, 0.0f, 0.0f};
		Object.Cylinders.push_back({{0.0f, 0.0f, 0.0f}, 0.5f, 2.0f});
		Object.bStatic = bStatic;
		Object.bEthereal = bEthereal;
		return Object;
	};
	const auto MakeCreature = [&](uint32_t ObjectId, float X)
	{
		AcCore::FTransitionCollisionObject Creature{};
		Creature.ObjectId = ObjectId;
		Creature.CellId = CellId;
		Creature.Position = {{X, 5.0f, 0.0f}, 1.0f, 0.0f, 0.0f, 0.0f};
		Creature.Spheres.push_back({{0.0f, 0.0f, 0.5f}, 0.5f});
		Creature.bIsCreature = true;
		return Creature;
	};

	FSphereTransitionInput Input{};
	Input.Start = {CellId, {4.0f, 5.0f, 0.0f}};
	Input.Target = {CellId, {6.5f, 5.0f, 0.0f}};
	Input.Sphere = {{0.0f, 0.0f, 0.25f}, 0.25f};
	Input.Contact = FTransitionContact{CellId, {{0.0f, 0.0f, 1.0f}, 0.0f}};
	Input.MovingObjectId = 0x50000001u;

	// Closed door (non-Static): stops a normal mover, lets an ethereal mover straight through.
	World.SetCollisionObjects(CellId, {MakeCylinder(0x70000001u, 5.0f, false, false)});
	Input.bMovingEthereal = false;
	const FSphereTransitionResult DoorBlocked = World.Sweep(Input);
	assert(DoorBlocked.bSucceeded && DoorBlocked.Position.Origin.X < 4.5f);
	Input.bMovingEthereal = true;
	const FSphereTransitionResult DoorPassed = World.Sweep(Input);
	assert(DoorPassed.bSucceeded && std::abs(DoorPassed.Position.Origin.X - 6.5f) < 0.001f);

	// Placement inside a closed door succeeds for an ethereal mover, and OverlapsNonStaticObject reports the overlap.
	AcCore::FSpherePlacementInput Placement{};
	Placement.Destination = {CellId, {5.0f, 5.0f, 0.0f}};
	Placement.Sphere = Input.Sphere;
	Placement.MovingObjectId = Input.MovingObjectId;
	Placement.bMovingEthereal = true;
	const FSphereTransitionResult Placed = World.Place(Placement);
	assert(Placed.bSucceeded && std::abs(Placed.Position.Origin.X - 5.0f) < 0.001f);
	assert(World.OverlapsNonStaticObject({CellId, {5.0f, 5.0f, 0.0f}}, Input.Sphere, std::nullopt,
		Input.MovingObjectId, 0));
	assert(!World.OverlapsNonStaticObject({CellId, {7.0f, 5.0f, 0.0f}}, Input.Sphere, std::nullopt,
		Input.MovingObjectId, 0));

	// Creature (non-Static): stops a normal mover, lets an ethereal mover straight through.
	World.SetCollisionObjects(CellId, {MakeCreature(0x70000002u, 5.0f)});
	Input.bMovingEthereal = false;
	const FSphereTransitionResult CreatureBlocked = World.Sweep(Input);
	assert(CreatureBlocked.bSucceeded && CreatureBlocked.Position.Origin.X < 4.5f);
	Input.bMovingEthereal = true;
	const FSphereTransitionResult CreaturePassed = World.Sweep(Input);
	assert(CreaturePassed.bSucceeded && std::abs(CreaturePassed.Position.Origin.X - 6.5f) < 0.001f);
	assert(World.OverlapsNonStaticObject({CellId, {5.0f, 5.0f, 0.0f}}, Input.Sphere, std::nullopt,
		Input.MovingObjectId, 0));

	// Static solid and Static ethereal objects still stop an ethereal mover and never count as non-Static overlap.
	for (const bool bObjectEthereal : {false, true})
	{
		World.SetCollisionObjects(CellId, {MakeCylinder(0x70000003u, 5.0f, true, bObjectEthereal)});
		Input.bMovingEthereal = true;
		const FSphereTransitionResult StaticBlocked = World.Sweep(Input);
		assert(StaticBlocked.bSucceeded && StaticBlocked.Position.Origin.X < 4.5f);
		assert(!World.OverlapsNonStaticObject({CellId, {5.0f, 5.0f, 0.0f}}, Input.Sphere, std::nullopt,
			Input.MovingObjectId, 0));
	}

	// An interior wall (EnvCell BSP) still stops an ethereal mover.
	World.SetCollisionObjects(CellId, {});
	FDatEnvironment Environment{};
	FDatCellStruct& Shape = AddTestRoom(Environment);
	AddTestFace(Shape, 1, {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}}, true);
	AddTestFace(Shape, 2, {{5, 0, 0}, {5, 10, 0}, {5, 10, 4}, {5, 0, 4}}, true);
	const FDatEnvCell Room = TestRoom(Environment);
	World.AddEnvironment(std::move(Environment));
	World.AddInteriorCell(Room);
	FSphereTransitionInput WallInput{};
	WallInput.Start = {Room.Id, {4.0f, 5.0f, 0.0f}};
	WallInput.Target = {Room.Id, {6.5f, 5.0f, 0.0f}};
	WallInput.Sphere = {{0.0f, 0.0f, 0.25f}, 0.25f};
	WallInput.Contact = FTransitionContact{Room.Id, {{0.0f, 0.0f, 1.0f}, 0.0f}};
	WallInput.bMovingEthereal = true;
	const FSphereTransitionResult WallBlocked = World.Sweep(WallInput);
	assert(WallBlocked.bSucceeded && WallBlocked.Position.Origin.X < 5.0f);
}

int main()
{
	CheckDryLand();
	CheckBuilding();
	CheckTerrainSeamSupport();
	CheckUpperSphereAdmitsCell();
	CheckDeferredSlideRetainsContact();
	CheckTwoProbeStepDown();
	CheckShallowBspLanding();
	CheckEtherealMover();
}
