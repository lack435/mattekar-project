#include "AcCore/AcSphereTransition.h"

#include <cassert>
#include <cmath>
#include <utility>

int main()
{
	using namespace AcCore;

	constexpr uint32_t StartCell = 0x01010039;
	constexpr uint32_t OutdoorCell = 0x02010001;
	constexpr uint32_t RoomCell = 0x02010100;
	constexpr uint32_t DynamicId = 0x80001001;
	FSphereTransitionWorld World({});
	FPhysicsSegment Across{{StartCell, {185, 12, 1}}, {205, 12, 1}};
	assert(World.TracePhysicsCell(OutdoorCell, Across, {}).State == EPhysicsSegmentState::Unavailable);

	FDatLandBlock Block{};
	Block.Id = 0x0201FFFF;
	World.AddLandBlock(std::move(Block));
	assert(World.TracePhysicsCell(OutdoorCell, Across, {}).State == EPhysicsSegmentState::Clear);
	FTransitionCollisionObject Sphere{};
	Sphere.CellId = OutdoorCell;
	Sphere.Position.W = 1;
	Sphere.bStatic = true;
	Sphere.Spheres.push_back({{4, 12, 1}, 1});
	FTransitionCollisionObject Cylinder{};
	Cylinder.CellId = OutdoorCell;
	Cylinder.Position = {{8, 12, 0}, 1};
	Cylinder.ObjectId = DynamicId;
	Cylinder.Cylinders.push_back({{}, 1, 2});
	World.SetCollisionObjects(OutdoorCell, {Cylinder, Sphere});

	const FPhysicsSegmentResult Nearest = World.TracePhysicsCell(OutdoorCell, Across, {});
	assert(Nearest.State == EPhysicsSegmentState::Hit && Nearest.Source == EPhysicsHitSource::StaticPlacement);
	assert(Nearest.PlacementIndex == 1 && Nearest.Normal.X == -1 && Nearest.Fraction == 0.5);
	const FPhysicsSegmentResult Filtered = World.TracePhysicsCell(OutdoorCell, Across,
		[](const FTransitionCollisionObject& Object) { return !Object.bStatic; });
	assert(Filtered.State == EPhysicsSegmentState::Hit && Filtered.ObjectId == DynamicId);
	assert(Filtered.Source == EPhysicsHitSource::DynamicObject && std::abs(Filtered.Fraction - 0.7) < 0.00001);
	Across.FirstFraction = 0.61;
	assert(World.TracePhysicsCell(OutdoorCell, Across, {}).ObjectId == DynamicId);
	const FPhysicsSegmentResult Cap = World.TracePhysicsCell(OutdoorCell,
		{{OutdoorCell, {8, 12, 4}}, {8, 12, -4}}, {});
	assert(Cap.State == EPhysicsSegmentState::Hit && Cap.ObjectId == DynamicId && Cap.Normal.Z == 1);
	assert(Cap.Fraction == 0.25);
	const FPhysicsSegmentResult Ground = World.TracePhysicsCell(OutdoorCell,
		{{OutdoorCell, {12, 12, 4}}, {12, 12, -4}}, {});
	assert(Ground.State == EPhysicsSegmentState::Hit && Ground.Source == EPhysicsHitSource::Terrain);
	assert(Ground.Fraction == 0.5 && Ground.Normal.Z == 1);

	Cylinder.Position = {{22, 12, 1}, 0.70710678f, 0, 0.70710678f, 0};
	Cylinder.Scale = 2;
	World.SetCollisionObjects(OutdoorCell, {Cylinder});
	const FPhysicsSegmentResult RotatedCap = World.TracePhysicsCell(OutdoorCell,
		{{OutdoorCell, {20, 12, 1}}, {28, 12, 1}}, {});
	assert(RotatedCap.ObjectId == DynamicId && RotatedCap.Normal.X < -0.99f);
	assert(std::abs(RotatedCap.Fraction - 0.25) < 0.00001);

	FDatEnvCell Room{};
	Room.Id = RoomCell;
	Room.EnvironmentId = 0x0D000001;
	Room.CellStructure = 1;
	Room.Position = {{8, 12, 0}, 0.70710678f, 0, 0, 0.70710678f};
	World.AddInteriorCell(Room);
	const FPhysicsSegment ThroughWall{{RoomCell, {8, 10, 1}}, {8, 14, 1}};
	assert(World.TracePhysicsCell(RoomCell, ThroughWall, {}).State == EPhysicsSegmentState::Unavailable);
	FDatCellStruct Shape{};
	Shape.Vertices.emplace(uint16_t{0}, FDatVector{0, -1, 0});
	Shape.Vertices.emplace(uint16_t{1}, FDatVector{0, 1, 0});
	Shape.Vertices.emplace(uint16_t{2}, FDatVector{0, 1, 2});
	Shape.Vertices.emplace(uint16_t{3}, FDatVector{0, -1, 2});
	Shape.PhysicsPolygons[7].VertexIds = {0, 1, 2, 3};
	Shape.PhysicsBsp = std::make_unique<FDatBspNode>();
	Shape.PhysicsBsp->PolygonIds.push_back(7);
	FDatEnvironment Environment{};
	Environment.Id = Room.EnvironmentId;
	Environment.Cells.emplace(Room.CellStructure, std::move(Shape));
	World.AddEnvironment(std::move(Environment));
	const FPhysicsSegmentResult Wall = World.TracePhysicsCell(RoomCell, ThroughWall, {});
	assert(Wall.State == EPhysicsSegmentState::Hit && Wall.Source == EPhysicsHitSource::Room);
	assert(Wall.CellId == RoomCell && Wall.ModelId == Room.EnvironmentId);
	assert(Wall.Normal.Y < -0.99f && std::abs(Wall.Fraction - 0.5) < 0.00001);
}
