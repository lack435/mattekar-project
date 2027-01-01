#include "AcCore/AcSphereTransition.h"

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
using AcCore::FDatVector;
using AcCore::FSphereTransitionInput;
using AcCore::FSphereTransitionResult;
using AcCore::FSphereTransitionWorld;
using AcCore::FTransitionContact;

static constexpr uint32_t LandCell = 0x11220001;
static constexpr uint32_t EastCell = 0x11220009;
static constexpr uint32_t InteriorCell = 0x11220100;

static FSphereTransitionInput Transition(uint32_t CellId, FDatVector Start, FDatVector Target)
{
	FSphereTransitionInput Input{};
	Input.Start = {CellId, Start};
	Input.Target = {CellId, Target};
	Input.Sphere = {{0, 0, 0.5f}, 0.5f};
	Input.StepDownHeight = 0.4f;
	return Input;
}

static void CheckWater()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	Block.Terrain[9] = 16u << 2;
	World.AddLandBlock(Block);
	const FSphereTransitionInput West = Transition(LandCell, {11.8f, 5, -0.55f}, {12, 5, -0.55f});
	const FSphereTransitionInput East = Transition(LandCell, {12.2f, 5, -0.55f}, {12.4f, 5, -0.55f});
	const FSphereTransitionResult Shallow = World.Sweep(West);
	const FSphereTransitionResult Deep = World.Sweep(East);
	assert(Shallow.bSucceeded && Shallow.bWalkable && Shallow.Contact && Shallow.Contact->bIsWater);
	assert(Deep.bSucceeded && Deep.bWalkable && Deep.Contact && Deep.Contact->bIsWater);
	assert(std::abs(Shallow.Position.Origin.Z + 0.1f) < 0.00001f);
	assert(std::abs(Deep.Position.Origin.Z + 0.45f) < 0.00001f);
	assert(Deep.Contact->Plane.Distance == 0);

	Block.Terrain.fill(20u << 2);
	World.AddLandBlock(Block);
	FSphereTransitionInput InWater = Transition(LandCell, {6, 5, -1.1f}, {6.2f, 5, -1.1f});
	const FSphereTransitionResult Refused = World.Sweep(InWater);
	assert(Refused.bSucceeded && Refused.Position.Origin.X == InWater.Start.Origin.X);
	InWater.bAllowEntireWater = true;
	const FSphereTransitionResult Allowed = World.Sweep(InWater);
	assert(Allowed.bSucceeded && Allowed.Contact && Allowed.Contact->bIsWater);
	assert(Allowed.Position.Origin.X == InWater.Target.Origin.X);
	assert(std::abs(Allowed.Position.Origin.Z + 0.9f) < 0.00001f);
}

static void CheckSteepEdge()
{
	std::array<float, 256> Heights{};
	Heights[1] = -40;
	FSphereTransitionWorld World(Heights);
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	Block.Heights[18] = 1;
	Block.Heights[19] = 1;
	World.AddLandBlock(Block);

	FSphereTransitionInput Input = Transition(LandCell, {23.9f, 7, 0}, {24.1f, 7.2f, 0});
	Input.Contact = FTransitionContact{LandCell, {{0, 0, 1}, 0}};
	const FSphereTransitionResult Left = World.Sweep(Input);
	assert(Left.bSucceeded && Left.Position.CellId == EastCell && !Left.Contact);

	Input.bAvoidCliffs = true;
	const FSphereTransitionResult Slid = World.Sweep(Input);
	assert(Slid.bSucceeded && Slid.Position.CellId == LandCell && Slid.bWalkable);
	assert(std::abs(Slid.Position.Origin.X - Input.Start.Origin.X) < 0.00001f);
	assert(std::abs(Slid.Position.Origin.Y - Input.Target.Origin.Y) < 0.00001f);
}

static void CheckPrecipice()
{
	FSphereTransitionWorld World({});
	FDatEnvironment Environment{};
	Environment.Id = 0x0D000001;
	FDatCellStruct& Shape = Environment.Cells[1];
	Shape.CellBsp = std::make_unique<FDatBspNode>();
	Shape.CellBsp->SplittingPlane = {{1, 0, 0}, 0};
	Shape.PhysicsBsp = std::make_unique<FDatBspNode>();
	Shape.PhysicsBsp->Tag = 0x4C454146;
	Shape.PhysicsBsp->Sphere = FDatSphere{{2.5f, 2.5f, 0}, 10};
	Shape.PhysicsBsp->PolygonIds.push_back(1);
	Shape.Vertices = {{1, {0, 0, 0}}, {2, {5, 0, 0}}, {3, {5, 5, 0}}, {4, {0, 5, 0}}};
	Shape.PhysicsPolygons[1].VertexIds = {1, 2, 3, 4};
	World.AddEnvironment(std::move(Environment));
	FDatEnvCell Cell{};
	Cell.Id = InteriorCell;
	Cell.CellStructure = 1;
	Cell.EnvironmentId = 0x0D000001;
	Cell.Position.W = 1;
	World.AddInteriorCell(Cell);

	FSphereTransitionInput Input = Transition(InteriorCell, {4.86f, 2, 0}, {5.31f, 2.15f, 0});
	Input.Contact = FTransitionContact{InteriorCell, {{0, 0, 1}, 0}};
	assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);
	Input.bAvoidCliffs = true;
	const FSphereTransitionResult Slid = World.Sweep(Input);
	assert(Slid.bSucceeded && Slid.Position.CellId == InteriorCell && Slid.bWalkable);
	assert(std::abs(Slid.Position.Origin.X - Input.Start.Origin.X) < 0.00001f);
	assert(std::abs(Slid.Position.Origin.Y - Input.Target.Origin.Y) < 0.00001f);
}

// #10641: a selected object's log line says how far it stands off the land.
static void CheckTerrainHeight()
{
	std::array<float, 256> Heights{};
	Heights[1] = 24;
	FSphereTransitionWorld World(Heights);
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	// The two eastern corners of the first cell: a slope rising one metre for each metre east.
	Block.Heights[9] = 1;
	Block.Heights[10] = 1;
	World.AddLandBlock(Block);
	for (const FDatVector Point : {FDatVector{6, 3, 100}, FDatVector{6, 20, -100}, FDatVector{18, 3, 0}})
	{
		const std::optional<float> Height = World.FindTerrainHeight({LandCell, Point});
		assert(Height && std::abs(*Height - Point.X) < 0.001f);
	}
	assert(!World.FindTerrainHeight({InteriorCell, {6, 3, 0}}));
	assert(!World.FindTerrainHeight({0x33440001, {6, 3, 0}}));
	assert(!World.FindTerrainHeight({0, {}}));
}

int main()
{
	CheckTerrainHeight();
	CheckWater();
	CheckSteepEdge();
	CheckPrecipice();
}
