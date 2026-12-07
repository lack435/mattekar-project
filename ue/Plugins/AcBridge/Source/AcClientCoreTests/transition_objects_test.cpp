#include "AcCore/AcSphereTransition.h"

#include <cassert>
#include <cmath>
#include <memory>
#include <utility>

using AcCore::FDatBspNode;
using AcCore::FDatGfxObj;
using AcCore::FDatLandBlock;
using AcCore::FDatSphere;
using AcCore::FDatVector;
using AcCore::FSphereTransitionInput;
using AcCore::FSphereTransitionResult;
using AcCore::FSphereTransitionWorld;
using AcCore::FTransitionCollisionObject;
using AcCore::FTransitionCollisionPart;

static constexpr uint32_t LandCell = 0x11220001;

static FSphereTransitionWorld FlatWorld()
{
	FSphereTransitionWorld World({});
	FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	return World;
}

static FSphereTransitionInput MovingSphere(FDatVector Start, FDatVector Target, float Radius)
{
	FSphereTransitionInput Input{};
	Input.Start = {LandCell, Start};
	Input.Target = {LandCell, Target};
	Input.Sphere = {{0, 0, Radius}, Radius};
	return Input;
}

static void CheckScaledBspPart()
{
	FSphereTransitionWorld World = FlatWorld();
	FDatGfxObj Wall{};
	Wall.Id = 0x01000001;
	Wall.PhysicsBsp = std::make_unique<FDatBspNode>();
	Wall.PhysicsBsp->Tag = 0x4C454146;
	Wall.PhysicsBsp->Sphere = FDatSphere{{0.3f, 0, 1}, 5};
	Wall.PhysicsBsp->PolygonIds.push_back(1);
	Wall.Vertices = {{1, {0.3f, -3, 0}}, {2, {0.3f, 3, 0}}, {3, {0.3f, 3, 2}}, {4, {0.3f, -3, 2}}};
	Wall.PhysicsPolygons[1].VertexIds = {1, 2, 3, 4};
	FTransitionCollisionPart Part{Wall.Id, LandCell, {{5, 2, 0}, 1}, 1};
	World.AddGfxObj(std::move(Wall));

	const FSphereTransitionInput Input = MovingSphere({6.15f, 2, 0.5f}, {5.85f, 2, 0.5f}, 0.4f);
	World.SetBuildingCollision(LandCell, Part);
	assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);
	Part.Scale = 2;
	World.SetBuildingCollision(LandCell, Part);
	const FSphereTransitionResult Blocked = World.Sweep(Input);
	assert(Blocked.bSucceeded && Blocked.Position.Origin.X == Input.Start.Origin.X);
}

static void CheckSetupPrimitives()
{
	FSphereTransitionWorld World = FlatWorld();
	FTransitionCollisionObject Object{};
	Object.CellId = LandCell;
	Object.ObjectId = 0x80000001;
	Object.Position = {{5, 2, 0}, 1};
	Object.Cylinders.push_back({{0, 0, 0}, 0.5f, 1});
	Object.Spheres.push_back({{0, 0, 1}, 0.5f});
	World.SetCollisionObjects(LandCell, {Object});

	const FSphereTransitionInput CylinderDrop = MovingSphere({5, 2, 1.25f}, {5, 2, 0.85f}, 0.5f);
	const FSphereTransitionResult Cylinder = World.Sweep(CylinderDrop);
	assert(Cylinder.bSucceeded && Cylinder.bWalkable && Cylinder.Contact);
	assert(std::abs(Cylinder.Position.Origin.Z - 1) < 0.00001f);
	assert(std::abs(Cylinder.Contact->Plane.Distance + 1) < 0.00001f);

	Object.Cylinders.clear();
	World.SetCollisionObjects(LandCell, {Object});
	const FSphereTransitionInput SphereDrop = MovingSphere({5, 2, 1.7f}, {5, 2, 1.3f}, 0.5f);
	const FSphereTransitionResult Sphere = World.Sweep(SphereDrop);
	assert(Sphere.bSucceeded && Sphere.bWalkable && Sphere.Contact);
	assert(std::abs(Sphere.Position.Origin.Z - 1.5f) < 0.00001f);

	FSphereTransitionInput SelfDrop = SphereDrop;
	SelfDrop.MovingObjectId = Object.ObjectId;
	const FSphereTransitionResult NoSelfCollision = World.Sweep(SelfDrop);
	assert(NoSelfCollision.bSucceeded && !NoSelfCollision.Contact);
	assert(NoSelfCollision.Position.Origin.Z == SphereDrop.Target.Origin.Z);

	World.SetCollisionObjects(LandCell, {});
	const FSphereTransitionResult Clear = World.Sweep(SphereDrop);
	assert(Clear.bSucceeded && !Clear.Contact && Clear.Position.Origin.Z == SphereDrop.Target.Origin.Z);
}

static void CheckSphereSupportPrecision()
{
	FSphereTransitionWorld World = FlatWorld();
	FTransitionCollisionObject Object{};
	Object.CellId = LandCell;
	Object.Position = {{8, 8, 41.666667938f}, 1};
	Object.Scale = 1.5f;
	Object.Spheres.push_back({{0, 0, 1}, 0.65f});
	World.SetCollisionObjects(LandCell, {Object});

	FSphereTransitionInput Input = MovingSphere({9.35198307f, 8.18272781f, 43.0639915f},
		{8.96314144f, 7.97619677f, 43.0460701f}, 0.300719261f);
	Input.StepUpHeight = 0.146515191f;
	Input.StepDownHeight = 0.732901692f;
	const FSphereTransitionResult Result = World.Sweep(Input);
	assert(Result.bSucceeded && Result.Contact && Result.Contact->bIsWater && !Result.bWalkable);
	assert(std::abs(Result.Contact->Plane.Distance + 15.8652172f) < 0.0001f);
}

static void CheckCreatureSphereSupport()
{
	FSphereTransitionWorld World = FlatWorld();
	FTransitionCollisionObject Actor{};
	Actor.CellId = LandCell;
	Actor.ObjectId = 0x80000001;
	Actor.Position = {{5, 2, 0}, 1};
	Actor.Spheres.push_back({{0, 0, 1}, 0.5f});

	const AcCore::FSpherePlacementInput Placement{{LandCell, {5, 2, 1.9f}}, {{0, 0, 0.5f}, 0.5f}, {}, 0.5f};
	World.SetCollisionObjects(LandCell, {Actor});
	const FSphereTransitionResult Solid = World.Place(Placement);
	assert(Solid.bSucceeded && Solid.bWalkable && std::abs(Solid.Position.Origin.Z - 1.5f) < 0.00001f);

	Actor.bIsCreature = true;
	World.SetCollisionObjects(LandCell, {Actor});
	const FSphereTransitionResult Clear = World.Place(Placement);
	assert(Clear.bSucceeded && !Clear.Contact && Clear.Position.Origin.Z == Placement.Destination.Origin.Z);

	const FSphereTransitionInput Drop = MovingSphere({5, 2, 1.7f}, {5, 2, 1.3f}, 0.5f);
	const FSphereTransitionResult Blocked = World.Sweep(Drop);
	assert(Blocked.bSucceeded && !Blocked.Contact && Blocked.Position.Origin.Z == Drop.Start.Origin.Z);
}

int main()
{
	CheckScaledBspPart();
	CheckSetupPrimitives();
	CheckSphereSupportPrecision();
	CheckCreatureSphereSupport();
}
