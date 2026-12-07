#include "AcCore/AcSphereTransition.h"
#include "../AcClientCore/Private/AcCore/AcResidentObjectCollision.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

using AcCore::FDatBspNode;
using AcCore::FDatCellStruct;
using AcCore::FDatEnvCell;
using AcCore::FDatEnvironment;
using AcCore::FDatLandBlock;
using AcCore::FDatSphere;
using AcCore::FSphereTransitionInput;
using AcCore::FSphereTransitionResult;
using AcCore::FSphereTransitionWorld;

static constexpr uint32_t LandCell = 0x11220001;
static constexpr uint32_t EntranceCell = 0x11220100;
static constexpr uint32_t InnerCell = 0x11220101;
static constexpr uint32_t EnvironmentId = 0x0D000001;

static FDatLandBlock FlatLand()
{
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	return Block;
}

static FDatEnvCell Room(uint32_t Id, uint16_t Shape, float OriginX)
{
	FDatEnvCell Cell{};
	Cell.Id = Id;
	Cell.EnvironmentId = EnvironmentId;
	Cell.CellStructure = Shape;
	Cell.Position.Origin.X = OriginX;
	Cell.Position.W = 1;
	return Cell;
}

static void AddPortalFace(FDatCellStruct& Shape)
{
	Shape.Vertices = {{1, {0, 0, 0}}, {2, {0, 5, 0}}, {3, {0, 5, 5}}, {4, {0, 0, 5}}};
	Shape.Polygons[1].VertexIds = {1, 2, 3, 4};
}

static FSphereTransitionInput Crossing(uint32_t StartCell, float FromX, float ToX, float Radius)
{
	FSphereTransitionInput Input{};
	Input.Start = {StartCell, {FromX, 2, 1}};
	Input.Target = {StartCell, {ToX, 2, 1}};
	Input.Sphere = {{0, 0, Radius}, Radius};
	return Input;
}

static void CheckDestination(const FSphereTransitionWorld& World, const FSphereTransitionInput& Input,
	uint32_t ExpectedCellId, float ExpectedX)
{
	const FSphereTransitionResult Result = World.Sweep(Input);
	assert(Result.bSucceeded && Result.Position.CellId == ExpectedCellId);
	assert(std::abs(Result.Position.Origin.X - ExpectedX) < 0.00001f);
}

static void CheckResidentLinks()
{
	FSphereTransitionWorld World({});
	World.AddLandBlock(FlatLand());

	FDatEnvironment Environment{};
	Environment.Id = EnvironmentId;
	FDatCellStruct& EntranceShape = Environment.Cells[1];
	EntranceShape.CellBsp = std::make_unique<FDatBspNode>();
	EntranceShape.CellBsp->SplittingPlane = {{1, 0, 0}, 0};
	EntranceShape.CellBsp->Positive = std::make_unique<FDatBspNode>();
	EntranceShape.CellBsp->Positive->SplittingPlane = {{-1, 0, 0}, 1};
	AddPortalFace(EntranceShape);
	FDatCellStruct& InnerShape = Environment.Cells[2];
	InnerShape.CellBsp = std::make_unique<FDatBspNode>();
	InnerShape.CellBsp->SplittingPlane = {{-1, 0, 0}, 0};
	World.AddEnvironment(std::move(Environment));

	FDatEnvCell Entrance = Room(EntranceCell, 1, 5);
	Entrance.Portals = {{4, 1, 0, -1}, {0, 1, 0x0101, 0}};
	FDatEnvCell Inner = Room(InnerCell, 2, 6);
	Inner.Position.W = 0;
	Inner.Position.Z = 1;
	Inner.Portals = {{0, 1, 0x0100, 1}};
	constexpr uint32_t HouseMarker = 0x7900001E;
	Inner.RestrictionObjectId = HouseMarker;
	World.AddInteriorCell(Entrance);
	World.AddInteriorCell(Inner);

	const FSphereTransitionInput Enter = Crossing(LandCell, 4.8f, 5.2f, 0.5f);
	CheckDestination(World, Enter, LandCell, 5.2f);
	World.AddBuildingEntrance(LandCell, EntranceCell);

	// A visible humanoid can straddle the entrance while its root is still outside.
	AcCore::FDatSetup PlayerSetup{};
	PlayerSetup.SortingSphere = {{0, 0, 0.5f}, 0.5f};
	const auto PlayerCellsAt = [&](float X)
	{
		const AcCore::FDatFrame Pose{{X, 2, 1}, 1};
		return World.FindObjectCells(LandCell, AcCore::BuildPrimitiveShadowSpheres(PlayerSetup, Pose, false, true), {});
	};
	const std::vector<uint32_t> AtDoorway = PlayerCellsAt(4.8f);
	assert(std::find(AtDoorway.begin(), AtDoorway.end(), EntranceCell) != AtDoorway.end());
	const std::vector<uint32_t> ClearOfDoorway = PlayerCellsAt(3.0f);
	assert(std::find(ClearOfDoorway.begin(), ClearOfDoorway.end(), EntranceCell) == ClearOfDoorway.end());

	CheckDestination(World, Enter, EntranceCell, 5.2f);
	CheckDestination(World, Crossing(EntranceCell, 5.8f, 6.2f, 0.5f), InnerCell, 6.2f);
	CheckDestination(World, Crossing(InnerCell, 6.2f, 5.8f, 0.5f), EntranceCell, 5.8f);
	CheckDestination(World, Crossing(EntranceCell, 5.2f, 4.8f, 0.5f), LandCell, 4.8f);

	FSphereTransitionInput RestrictedEntry = Crossing(EntranceCell, 5.5f, 6.2f, 0.3f);
	const AcCore::FHouseEntryCheck CheckEntry = [HouseMarker](uint32_t Marker, AcCore::FDatVector)
	{
		assert(Marker == HouseMarker);
		return AcCore::EHouseEntryResult::Denied;
	};
	RestrictedEntry.CheckHouseEntry = &CheckEntry;
	const FSphereTransitionResult Denied = World.Sweep(RestrictedEntry);
	assert(Denied.Position.CellId == EntranceCell && Denied.Position.Origin.X < 6.0f);
	assert(!Denied.CollisionNormal || Denied.CollisionNormal->Z == 1.0f);

	const FSphereTransitionResult Viewer = World.SweepViewer(
		{LandCell, {4.75f, 2, 1.5f}}, {LandCell, {6.25f, 2, 1.5f}}, 0x50000001, 0);
	assert(Viewer.bSucceeded && Viewer.Position.CellId == InnerCell && !Viewer.CollisionNormal);
	assert(std::abs(Viewer.Position.Origin.X - 6.25f) < 0.00001f);
}

static void CheckOutdoorPortalReach()
{
	FSphereTransitionWorld World({});
	World.AddLandBlock(FlatLand());

	FDatEnvironment Environment{};
	Environment.Id = EnvironmentId;
	FDatCellStruct& Shape = Environment.Cells[1];
	Shape.CellBsp = std::make_unique<FDatBspNode>();
	Shape.CellBsp->SplittingPlane = {{-1, 0, 0}, 0};
	AddPortalFace(Shape);
	World.AddEnvironment(std::move(Environment));
	FDatEnvCell Cell = Room(EntranceCell, 1, 0);
	Cell.Portals = {{4, 1, 0, -1}};
	World.AddInteriorCell(Cell);

	const float Reach = 0.5f + 0.0002f;
	const float JustInside = std::nextafter(Reach, 0.0f);
	// The initial centre lies on the inside tolerance edge of its EnvCell.
	CheckDestination(World, Crossing(EntranceCell, 0.0002f, JustInside, 0.5f), LandCell, JustInside);
	// No cell contains this centre. Retail retains its cell id and commits the pose.
	CheckDestination(World, Crossing(EntranceCell, 0.0002f, Reach, 0.5f), EntranceCell, Reach);
}

static void CheckAirborneRecoveryWithoutContainingCell()
{
	FSphereTransitionWorld World({});
	FDatEnvironment Environment{};
	Environment.Id = EnvironmentId;
	FDatCellStruct& Shape = Environment.Cells[1];
	Shape.CellBsp = std::make_unique<FDatBspNode>();
	Shape.CellBsp->SplittingPlane = {{0, 0, -1}, 1.28f};
	Shape.PhysicsBsp = std::make_unique<FDatBspNode>();
	Shape.PhysicsBsp->Tag = 0x4C454146;
	Shape.PhysicsBsp->Sphere = FDatSphere{{2, 2, 0.9f}, 5};
	Shape.PhysicsBsp->PolygonIds.push_back(1);
	Shape.Vertices = {{1, {0, 0, 0.9f}}, {2, {5, 0, 0.9f}}, {3, {5, 5, 0.9f}}, {4, {0, 5, 0.9f}}};
	Shape.PhysicsPolygons[1].VertexIds = {1, 2, 3, 4};
	FDatCellStruct& Wall = Environment.Cells[2];
	Wall.CellBsp = std::make_unique<FDatBspNode>();
	Wall.CellBsp->SplittingPlane = {{-1, 0, 0}, 2.15f};
	Wall.PhysicsBsp = std::make_unique<FDatBspNode>();
	Wall.PhysicsBsp->Tag = 0x4C454146;
	Wall.PhysicsBsp->Sphere = FDatSphere{{2.2f, 2, 1.5f}, 5};
	Wall.PhysicsBsp->PolygonIds.push_back(1);
	Wall.Vertices = {{1, {2.2f, 0, 0}}, {2, {2.2f, 0, 3}}, {3, {2.2f, 5, 3}}, {4, {2.2f, 5, 0}}};
	Wall.PhysicsPolygons[1].VertexIds = {1, 2, 3, 4};
	World.AddEnvironment(std::move(Environment));
	World.AddInteriorCell(Room(EntranceCell, 1, 0));
	World.AddInteriorCell(Room(InnerCell, 2, 0));

	FSphereTransitionInput Input = Crossing(EntranceCell, 2, 2, 0.4f);
	Input.Start.Origin.Z = 0.85f;
	Input.Target.Origin.Z = 0.55f;
	for (const bool bTwoSpheres : {false, true})
	{
		Input.SecondarySphere = bTwoSpheres ? std::optional<FDatSphere>{{{0, 0, 1.2f}, 0.3f}} : std::nullopt;
		const FSphereTransitionResult Result = World.Sweep(Input);
		assert(Result.bSucceeded && Result.Position.CellId == EntranceCell);
		assert(std::abs(Result.Position.Origin.Z - 0.9f) < 0.00001f);
		assert(Result.Contact && Result.bWalkable);
	}
	// The first substep leaves the cell. Later substeps advance without another floor query.
	Input.SecondarySphere.reset();
	Input.Target.Origin = {2.7f, 2, 0.55f};
	const FSphereTransitionResult Advanced = World.Sweep(Input);
	assert(Advanced.bSucceeded && Advanced.Position.CellId == EntranceCell);
	// Recovery follows the first displacement back to the floor, then adds the second X step.
	assert(std::abs(Advanced.Position.Origin.X - 2.2333333f) < 0.00001f);
	assert(std::abs(Advanced.Position.Origin.Z - 0.9f) < 0.00001f);
	assert(!Advanced.Contact && !Advanced.bWalkable);
	// A wall overlap has no recovered support. Both substeps must roll back.
	CheckDestination(World, Crossing(InnerCell, 2, 2.8f, 0.4f), InnerCell, 2);
}

static void CheckInteriorCollisionPrecedesOutdoorTerrain()
{
	std::array<float, 256> Heights{};
	Heights[1] = 0.5f;
	FSphereTransitionWorld World(Heights);
	FDatLandBlock Block = FlatLand();
	Block.Heights.fill(1);
	World.AddLandBlock(Block);

	FDatEnvironment Environment{};
	Environment.Id = EnvironmentId;
	FDatCellStruct& EntranceShape = Environment.Cells[1];
	EntranceShape.CellBsp = std::make_unique<FDatBspNode>();
	EntranceShape.CellBsp->SplittingPlane = {{-1, 0, 0}, 0};
	AddPortalFace(EntranceShape);
	FDatCellStruct& InnerShape = Environment.Cells[2];
	InnerShape.CellBsp = std::make_unique<FDatBspNode>();
	InnerShape.CellBsp->SplittingPlane = {{1, 0, 0}, 0};
	InnerShape.PhysicsBsp = std::make_unique<FDatBspNode>();
	InnerShape.PhysicsBsp->Tag = 0x4C454146;
	InnerShape.PhysicsBsp->Sphere = FDatSphere{{0, 2, 1.5f}, 5};
	InnerShape.PhysicsBsp->PolygonIds.push_back(1);
	InnerShape.Vertices = {{1, {0, 0, 1.4f}}, {2, {0, 5, 1.4f}}, {3, {0, 5, 1.6f}}, {4, {0, 0, 1.6f}}};
	InnerShape.PhysicsPolygons[1].VertexIds = {1, 2, 3, 4};
	World.AddEnvironment(std::move(Environment));

	FDatEnvCell Entrance = Room(EntranceCell, 1, 5);
	Entrance.Portals = {{4, 1, 0, -1}, {0, 1, 0x0101, 0}};
	World.AddInteriorCell(Entrance);
	World.AddInteriorCell(Room(InnerCell, 2, 5));

	FSphereTransitionInput Input = Crossing(EntranceCell, 4.96f, 5.04f, 0.1f);
	Input.Start.Origin.Z = 0.25f;
	Input.Target.Origin.Z = Input.Start.Origin.Z;
	Input.SecondarySphere = FDatSphere{{0, 0, 1.25f}, 0.1f};
	// The upper sphere hits the inner wall before the terrain can lift it clear.
	CheckDestination(World, Input, EntranceCell, Input.Start.Origin.X);
	Input.SecondarySphere.reset();
	const FSphereTransitionResult Lifted = World.Sweep(Input);
	assert(Lifted.bSucceeded && Lifted.Position.CellId == InnerCell);
	assert(Lifted.Contact && Lifted.Contact->CellId == LandCell);
	assert(std::abs(Lifted.Position.Origin.Z - 0.5f) < 0.00001f);
}

int main()
{
	CheckResidentLinks();
	CheckOutdoorPortalReach();
	CheckInteriorCollisionPrecedesOutdoorTerrain();
	CheckAirborneRecoveryWithoutContainingCell();
}
