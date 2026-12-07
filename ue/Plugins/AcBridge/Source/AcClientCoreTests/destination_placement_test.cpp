#include "AcCore/AcSphereTransition.h"
#include "AcCore/AcRemotePositionManager.h"

#include <cassert>
#include <cmath>
#include <utility>

using AcCore::FDatBspNode;
using AcCore::FDatCellStruct;
using AcCore::FDatEnvCell;
using AcCore::FDatEnvironment;
using AcCore::FDatLandBlock;
using AcCore::FDatSphere;
using AcCore::FSpherePlacementInput;
using AcCore::FSphereTransitionResult;
using AcCore::FSphereTransitionWorld;
using AcCore::FTransitionCollisionObject;

static constexpr uint32_t Outdoor = 0x11220001;
static constexpr uint32_t Entrance = 0x11220100;
static constexpr uint32_t Room = 0x11220101;

static void CheckOutdoor()
{
	std::array<float, 256> Heights{};
	Heights[1] = 40;
	FSphereTransitionWorld World(Heights);
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	FSpherePlacementInput Input{};
	Input.Destination = {Outdoor, {192.125f, 10, 0.1f}};
	Input.StepDownHeight = 0.15f;
	assert(!World.Place(Input).bSucceeded);

	Block.Id = 0x1222FFFF;
	for (size_t Index = 9; Index < Block.Heights.size(); ++Index)
	{
		Block.Heights[Index] = 1;
	}
	World.AddLandBlock(Block);
	const FSphereTransitionResult Result = World.Place(Input);
	assert(Result.bSucceeded && Result.Position.CellId == 0x12220001);
	assert(std::abs(Result.Position.Origin.X - 0.125f) < 0.0001f);
	assert(std::abs(Result.Position.Origin.Z - 40.0f * 0.125f / 24.0f) < 0.0001f);
	assert(Result.Contact && Result.Contact->CellId == Result.Position.CellId && !Result.bWalkable);

	Input.Destination = {Outdoor, {-0.0001f, 9, 0}};
	Input.bAllowStepDown = false;
	const FSphereTransitionResult AtZero = World.Place(Input);
	assert(AtZero.bSucceeded && AtZero.Position.CellId == Outdoor && AtZero.Position.Origin.X == 0);
	assert(AtZero.Contact && AtZero.bWalkable);
	Input.Destination.CellId = 0x11220041;
	assert(!World.Place(Input).bSucceeded);
}

static void CheckInterior()
{
	FSphereTransitionWorld World({});
	FDatEnvironment Environment{};
	Environment.Id = 0x0D000001;
	FDatCellStruct& EntranceShape = Environment.Cells[1];
	EntranceShape.CellBsp = std::make_unique<FDatBspNode>();
	EntranceShape.CellBsp->SplittingPlane = {{-1, 0, 0}, 2};
	FDatCellStruct& RoomShape = Environment.Cells[2];
	RoomShape.CellBsp = std::make_unique<FDatBspNode>();
	RoomShape.CellBsp->SplittingPlane = {{1, 0, 0}, -2};
	RoomShape.PhysicsBsp = std::make_unique<FDatBspNode>();
	RoomShape.PhysicsBsp->Tag = 0x4C454146;
	RoomShape.PhysicsBsp->Sphere = FDatSphere{{4, 4, 0}, 10};
	RoomShape.PhysicsBsp->PolygonIds.push_back(1);
	RoomShape.Vertices = {{1, {2, 0, 0}}, {2, {6, 0, 0}}, {3, {6, 6, 0}}, {4, {2, 6, 0}}};
	RoomShape.PhysicsPolygons[1].VertexIds = {1, 2, 3, 4};
	FDatEnvCell Cell{};
	Cell.Id = Entrance;
	Cell.EnvironmentId = Environment.Id;
	Cell.CellStructure = 1;
	Cell.Position.W = 1;
	Cell.VisibleCells.push_back(static_cast<uint16_t>(Room));
	World.AddInteriorCell(Cell);
	World.AddEnvironment(std::move(Environment));

	FSpherePlacementInput Input{};
	Input.Destination = {Entrance, {4, 3, 0.1f}};
	Input.StepDownHeight = 0.15f;
	assert(!World.Place(Input).bSucceeded);
	Cell.Id = Room;
	Cell.CellStructure = 2;
	Cell.VisibleCells.clear();
	World.AddInteriorCell(Cell);
	const FSphereTransitionResult Landing = World.Place(Input);
	assert(Landing.bSucceeded && Landing.Position.CellId == Room);
	assert(std::abs(Landing.Position.Origin.Z) < 0.0001f && Landing.bWalkable);
	assert(Landing.Contact && Landing.Contact->CellId == Room && Landing.Contact->Plane.Normal.Z == 1);

	Input.Destination.Origin.Z = 0.5f;
	Input.StepDownHeight = 1.0f;
	const FSphereTransitionResult Airborne = World.Place(Input);
	assert(Airborne.bSucceeded && Airborne.Position.Origin.Z == 0.5f && !Airborne.Contact);

	AcCore::FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{0, 0, 0.55f}, 0.55f};
	Body.SecondarySphere = FDatSphere{{0, 0, 1.65f}, 0.55f};
	Body.StepDownHeight = 2.075f;
	const AcCore::FObjectLocation Spawn{Room, {{4, 3, 0.009f}, 1}};
	for (float Scale : {1.0f, 0.9f})
	{
		Body.Scale = Scale;
		const FSphereTransitionResult Placed = AcCore::ResolveObjectPlacement(World, Spawn, Body, 0x400u, false);
		assert(Placed.bSucceeded && Placed.Position.CellId == Room && Placed.bWalkable);
		assert(Placed.Contact && Placed.Contact->CellId == Room && Placed.Contact->Plane.Normal.Z == 1);
		assert(std::abs(Placed.Position.Origin.Z) < 0.0001f);
	}

	Body = {};
	Body.Sphere = FDatSphere{{0, -0.2f, 0.1f}, 0.1f};
	AcCore::FRemotePositionManager Manager({}, World, Body, true);
	AcCore::FObjectUpdateState State{};
	State.CellId = Entrance;
	State.bCellResolved = true;
	AcCore::FPositionPack Pack{};
	Pack.CellId = Entrance;
	Pack.Origin = {1.95f, 3, 0.1f};
	Pack.Rotation.W = Pack.Rotation.Z = std::sqrt(0.5f);
	Pack.PositionTimestamp = 1;
	Pack.TeleportTimestamp = 1;
	assert(Manager.ApplyPosition(State, Pack, 0, false) == AcCore::ERemotePositionUpdate::Teleported);
	// The oriented sphere selects the child across X=2 while the origin remains on the source side.
	assert(State.CellId == Room && State.Frame.Origin.X == 1.95f && State.Frame.Origin.Z == 0.1f);
	assert(!State.Contact && !State.bWalkable);
}

static void CheckClearanceSearch()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	FTransitionCollisionObject Obstacle{};
	Obstacle.CellId = Outdoor;
	Obstacle.ObjectId = 0x80000001;
	Obstacle.Position = {{10, 10, 0}, 1};
	Obstacle.Spheres.push_back({{0, 0, 0.4f}, 0.15f});
	World.SetCollisionObjects(Outdoor, {Obstacle});

	FSpherePlacementInput Input{};
	Input.Destination = {Outdoor, {10, 10, 0}};
	Input.Sphere = {{0, 0, 0.4f}, 0.4f};
	Input.bAllowStepDown = false;
	const FSphereTransitionResult Result = World.Place(Input);
	assert(Result.bSucceeded && Result.Position.CellId == Outdoor);
	// The entire first ring overlaps the object. The first point on the second ring is clear.
	assert(Result.Position.Origin.X == 10);
	assert(std::abs(Result.Position.Origin.Y - (10 + 8.0f / 9.0f)) < 0.0001f);
	assert(Result.bWalkable && Result.Contact);

	Input.MovingObjectId = Obstacle.ObjectId;
	const FSphereTransitionResult NoSelfCollision = World.Place(Input);
	assert(NoSelfCollision.bSucceeded && NoSelfCollision.Position.CellId == Outdoor);
	assert(NoSelfCollision.Position.Origin.X == 10 && NoSelfCollision.Position.Origin.Y == 10);
	assert(NoSelfCollision.bWalkable && NoSelfCollision.Contact);

	Input.MovingObjectId = 0x80000002;
	Obstacle.Spheres.front().Radius = 5;
	World.SetCollisionObjects(Outdoor, {Obstacle});
	assert(!World.Place(Input).bSucceeded);
}

int main()
{
	CheckOutdoor();
	CheckInterior();
	CheckClearanceSearch();
}
