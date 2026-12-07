#include "AcCore/AcSphereTransition.h"

#include <cassert>
#include <cmath>
#include <utility>

using AcCore::FDatBspNode;
using AcCore::FDatCellStruct;
using AcCore::FDatEnvCell;
using AcCore::FDatEnvironment;
using AcCore::FDatLandBlock;
using AcCore::FDatVector;
using AcCore::FSphereTransitionResult;
using AcCore::FSphereTransitionWorld;
using AcCore::FTransitionCollisionObject;
using AcCore::FTransitionPosition;

static constexpr uint32_t StartCell = 0x01010039;
static constexpr uint32_t OutsideCell = 0x02010001;
static constexpr uint32_t RoomCell = 0x02010100;
static constexpr uint32_t PlayerId = 0x50000001;

static void CheckOutdoorViewer()
{
	FSphereTransitionWorld World({});
	const FTransitionPosition Pivot{StartCell, {191.5f, 12, 1.5f}};
	const FTransitionPosition Sought{OutsideCell, {4, 12, 1.5f}};
	assert(!World.SweepViewer(Pivot, Sought, PlayerId, 0).bSucceeded);

	FDatLandBlock Block{};
	Block.Id = 0x0101FFFF;
	World.AddLandBlock(Block);
	Block.Id = 0x0201FFFF;
	World.AddLandBlock(Block);
	FTransitionCollisionObject Visual{};
	Visual.CellId = OutsideCell;
	Visual.Position = {{2, 12, 1.5f}, 1};
	Visual.bStatic = true;
	FTransitionCollisionObject Player{};
	Player.CellId = StartCell;
	Player.Position = {{191.5f, 12, 0}, 1};
	Player.ObjectId = PlayerId;
	Player.Cylinders.push_back({{}, 0.4f, 2});
	World.SetCollisionObjects(StartCell, {Player});
	World.SetCollisionObjects(OutsideCell, {Visual});
	FSphereTransitionResult Viewer = World.SweepViewer(Pivot, Sought, PlayerId, 0);
	assert(Viewer.bSucceeded && Viewer.Position.CellId == OutsideCell && !Viewer.CollisionNormal);
	assert(std::abs(Viewer.Position.Origin.X - 4) < 0.0001f);

	FTransitionCollisionObject Solid = Visual;
	Solid.Spheres.push_back({{}, 0.4f});
	World.SetCollisionObjects(OutsideCell, {Solid});
	Viewer = World.SweepViewer(Pivot, Sought, PlayerId, 0);
	assert(Viewer.bSucceeded && Viewer.Position.CellId == OutsideCell && Viewer.CollisionNormal);
	assert(std::abs(Viewer.Position.Origin.X - 1.3f) < 0.0001f);
}

static void CheckBspViewer()
{
	FSphereTransitionWorld World({});
	FDatEnvCell Room{};
	Room.Id = RoomCell;
	Room.EnvironmentId = 0x0D000001;
	Room.CellStructure = 1;
	Room.Position.W = 1;
	World.AddInteriorCell(Room);
	FDatEnvironment Environment{};
	Environment.Id = Room.EnvironmentId;
	FDatCellStruct& Shape = Environment.Cells[Room.CellStructure];
	Shape.CellBsp = std::make_unique<FDatBspNode>();
	Shape.CellBsp->SplittingPlane = {{1, 0, 0}, 0};
	Shape.PhysicsBsp = std::make_unique<FDatBspNode>();
	Shape.PhysicsBsp->Tag = 0x4C454146;
	Shape.PhysicsBsp->PolygonIds.push_back(1);
	Shape.Vertices = {{1, {11, 10, 0}}, {2, {11, 10, 3}}, {3, {11, 14, 3}}, {4, {11, 14, 0}}};
	Shape.PhysicsPolygons[1].VertexIds = {1, 2, 3, 4};
	World.AddEnvironment(std::move(Environment));

	const FSphereTransitionResult Viewer = World.SweepViewer(
		{RoomCell, {10, 12, 1.5f}}, {RoomCell, {13, 12, 1.5f}}, PlayerId, 0);
	assert(Viewer.bSucceeded && Viewer.Position.CellId == RoomCell && Viewer.CollisionNormal);
	assert(Viewer.CollisionNormal->X < -0.99f);
	assert(std::abs(Viewer.Position.Origin.X - 10.7f) < 0.01f);

	const FTransitionPosition ClearOfWall{RoomCell, {10.699f, 11, 1.5f}};
	const FDatVector Parallel{10.699f, 13, 1.5f};
	const FSphereTransitionResult Clear = World.SweepViewer(ClearOfWall, {RoomCell, Parallel}, PlayerId, 0);
	assert(Clear.bSucceeded && Clear.Position.CellId == RoomCell && !Clear.CollisionNormal);
	assert(std::abs(Clear.Position.Origin.X - Parallel.X) < 0.0001f);
	assert(std::abs(Clear.Position.Origin.Y - Parallel.Y) < 0.0001f);

	// An actual overlap enters perfect clip in stock, including parallel and outward travel.
	const FTransitionPosition OverlappingWall{RoomCell, {10.8f, 11, 1.5f}};
	const FDatVector Destinations[] = {{10.8f, 13, 1.5f}, {10.4f, 13, 1.5f}};
	for (const FDatVector Destination : Destinations)
	{
		const FSphereTransitionResult Overlap = World.SweepViewer(OverlappingWall, {RoomCell, Destination}, PlayerId, 0);
		assert(Overlap.bSucceeded && Overlap.Position.CellId == RoomCell && Overlap.CollisionNormal);
		assert(Overlap.CollisionNormal->X < -0.99f);
		assert(Overlap.Position.Origin.Y <= 11.31f);
	}
}

int main()
{
	CheckOutdoorViewer();
	CheckBspViewer();
}
