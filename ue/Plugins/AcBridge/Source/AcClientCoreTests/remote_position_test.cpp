#include "AcCore/AcNativeObjectRegistry.h"
#include "AcCore/AcRemotePositionManager.h"
#include "AcCore/AcCreateObject.h"

#include <cassert>
#include <cmath>
#include <utility>

using AcCore::ERemotePositionUpdate;
using AcCore::FDatSphere;
using AcCore::FObjectLocation;
using AcCore::FObjectUpdateBody;
using AcCore::FObjectUpdateInput;
using AcCore::FObjectUpdateState;
using AcCore::FPositionPack;
using AcCore::FRemotePositionManager;
using AcCore::FSphereTransitionResult;
using AcCore::FSphereTransitionWorld;
using AcCore::FTransitionContact;

static constexpr uint32_t Cell = 0x11220001;

static FObjectUpdateState MakeObject()
{
	FObjectUpdateState State{};
	State.CellId = Cell;
	State.Frame.Origin = {10, 10, 0};
	State.Contact = FTransitionContact{Cell, {{0, 0, 1}, 0}};
	State.bWalkable = true;
	State.bActive = true;
	State.bCellResolved = true;
	State.bHasMovementManager = true;
	return State;
}

static FPositionPack MakePack(float X, uint16_t PositionStamp, uint16_t TeleportStamp = 4)
{
	FPositionPack Pack{};
	Pack.CellId = Cell;
	Pack.Origin = {X, 10, 0};
	Pack.Rotation.W = 1;
	Pack.bHasContact = true;
	Pack.bHasWireVelocity = true;
	Pack.WireVelocity = {8, 9, 10};
	Pack.InstanceTimestamp = 3;
	Pack.PositionTimestamp = PositionStamp;
	Pack.TeleportTimestamp = TeleportStamp;
	return Pack;
}

static FSphereTransitionResult Resolve(const FObjectLocation& Target)
{
	return {{Target.CellId, Target.Frame.Origin}, FTransitionContact{Target.CellId, {{0, 0, 1}, 0}}, true, true};
}

static void CheckStampsAndPlacement()
{
	FObjectUpdateState State = MakeObject();
	State.bParented = true;
	State.Velocity = {1, 2, 3};
	FRemotePositionManager Manager({3, 65535, 4, 13}, Resolve);
	FPositionPack Pack = MakePack(20, 0);
	Pack.InstanceTimestamp = 2;
	assert(Manager.ApplyPosition(State, Pack, 1, false) == ERemotePositionUpdate::Stale);
	assert(State.bParented);
	Pack.InstanceTimestamp = 3;
	Pack.bHasContact = false;
	assert(Manager.ApplyPosition(State, Pack, 1, false) == ERemotePositionUpdate::NoCorrection);
	assert(!State.bParented && !Manager.IsInterpolating() && State.Frame.Origin.X == 10);
	assert(Manager.ApplyPosition(State, Pack, 1, false) == ERemotePositionUpdate::Stale);

	Pack = MakePack(20, 1, 3);
	assert(Manager.ApplyPosition(State, Pack, 1, false) == ERemotePositionUpdate::Stale);
	Pack.TeleportTimestamp = 4;
	assert(Manager.ApplyPosition(State, Pack, 96, false) == ERemotePositionUpdate::Placed);
	assert(State.Frame.Origin.X == 20 && State.Velocity.X == 1);
	Pack = MakePack(30, 2, 5);
	Pack.bHasContact = false;
	assert(Manager.ApplyPosition(State, Pack, 1, true) == ERemotePositionUpdate::Teleported);
	assert(State.Frame.Origin.X == 30 && State.Velocity.X == 1);

	AcCore::FVectorUpdate Vector{};
	Vector.InstanceTimestamp = 3;
	Vector.VectorTimestamp = 14;
	Vector.Velocity.X = 150.0f;
	Vector.AngularVelocity.Y = 0.5f;
	State.bActive = false;
	assert(Manager.ApplyVector(State, Vector, 1.5));
	assert(State.Velocity.X == 50 && State.Omega.Y == 0.5f && State.bActive && State.UpdateTime == 1.5);
	Vector.Velocity.X = 0;
	assert(!Manager.ApplyVector(State, Vector, 2.0) && State.Velocity.X == 50);
}

static void CheckNormalCorrection(const FSphereTransitionWorld& World)
{
	FObjectUpdateState State = MakeObject();
	FRemotePositionManager Manager({3, 0, 4, 0}, Resolve);
	FPositionPack Pack = MakePack(12, 1);
	Pack.Rotation.W = std::sqrt(0.5f);
	Pack.Rotation.Z = -Pack.Rotation.W;
	assert(Manager.ApplyPosition(State, Pack, 1, false) == ERemotePositionUpdate::Queued);
	FObjectUpdateInput Input;
	Input.RemotePosition = &Manager;
	Input.MaxMotionSpeed = 2.0f;
	FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{0, 0, 0.4f}, 0.4f};
	AcCore::AdvanceObject(State, Body, World, 0.1, Input);
	assert(std::abs(State.Frame.Origin.X - 10.4f) < 0.0001f && State.Contact);
	assert(std::abs(State.Frame.Z - Pack.Rotation.Z) < 0.0001f);

	Pack = MakePack(State.Frame.Origin.X, 2);
	assert(Manager.ApplyPosition(State, Pack, 10, true) == ERemotePositionUpdate::NoCorrection);
	assert(!Manager.IsInterpolating() && State.Frame.Z != 0);
	Pack.PositionTimestamp = 3;
	assert(Manager.ApplyPosition(State, Pack, 10, false) == ERemotePositionUpdate::Heading);
	assert(!Manager.IsInterpolating() && std::abs(State.Frame.Z) < 0.0001f);
}

static void CheckSnapAndRetry(const FSphereTransitionWorld& World)
{
	FObjectUpdateState State = MakeObject();
	bool bDestinationReady = false;
	FRemotePositionManager Manager({3, 0, 4, 0}, [&](const FObjectLocation& Target)
	{
		return bDestinationReady ? Resolve(Target) : FSphereTransitionResult{};
	});
	FObjectUpdateInput Input;
	Input.RemotePosition = &Manager;
	assert(Manager.ApplyPosition(State, MakePack(111, 1), 10, false) == ERemotePositionUpdate::Queued);
	AcCore::AdvanceObject(State, {}, World, 0.1, Input);
	assert(Manager.IsInterpolating() && State.Frame.Origin.X == 10);
	bDestinationReady = true;
	AcCore::AdvanceObject(State, {}, World, 0.2, Input);
	assert(!Manager.IsInterpolating() && State.Frame.Origin.X == 111);

	assert(Manager.ApplyPosition(State, MakePack(120, 2), 10, false) == ERemotePositionUpdate::Queued);
	// No sphere prevents translational progress. The first five steps set the baseline.
	for (int Step = 1; Step <= 9; ++Step)
	{
		AcCore::AdvanceObject(State, {}, World, 0.2 + 0.05 * Step, Input);
		assert(Manager.IsInterpolating() && State.Frame.Origin.X == 111);
	}
	AcCore::AdvanceObject(State, {}, World, 0.7, Input);
	assert(!Manager.IsInterpolating() && State.Frame.Origin.X == 120);
}

static void CheckCombatCorrectionUsesPhysicsStep()
{
	// Blood Shreth frame 491113, anchored to the preceding retail pose.
	constexpr uint32_t CaveCell = 0x016201DB;
	FObjectUpdateState State = MakeObject();
	State.CellId = CaveCell;
	State.Frame.Origin = {61.932701f, -41.014301f, 11.985001f};
	State.Contact->CellId = CaveCell;
	FRemotePositionManager Manager({3, 0, 4, 0}, Resolve);
	FPositionPack Pack = MakePack(61.681332f, 1);
	Pack.CellId = CaveCell;
	Pack.Origin.Y = -39.733044f;
	Pack.Origin.Z = 11.985001f;
	Pack.Rotation.W = -0.995312f;
	Pack.Rotation.Z = -0.0967125f;
	assert(Manager.ApplyPosition(State, Pack, 10, true) == ERemotePositionUpdate::Queued);

	// Recover the duration from the retail turn cursor's 30 fps advance.
	constexpr float Seconds = static_cast<float>((18.882068395614624 - 17.83417046070099) / 30.0);
	constexpr float MaxSpeed = 4 * 1.7857144f;
	AcCore::FDatFrame Offset{{}, 1.0f};
	Manager.AdjustOffset(State, Seconds, MaxSpeed, false, Offset);
	assert(std::abs(State.Frame.Origin.X + Offset.Origin.X - 61.836636f) < 0.0001f);
	assert(std::abs(State.Frame.Origin.Y + Offset.Origin.Y + 40.524635f) < 0.0001f);
	assert(std::abs(Offset.Z) < 0.0001f);
}

static void CheckResidentPlacement()
{
	FSphereTransitionWorld World({});
	AcCore::FDatLandBlock Source{};
	Source.Id = 0x1122FFFF;
	World.AddLandBlock(Source);
	FObjectUpdateState State = MakeObject();
	FRemotePositionManager Manager({3, 0, 4, 0}, World, {});
	FPositionPack Pack = MakePack(20, 1);
	Pack.CellId = 0x13220001;
	assert(Manager.ApplyPosition(State, Pack, 10, false) == ERemotePositionUpdate::Queued);
	FObjectUpdateInput Update{};
	Update.RemotePosition = &Manager;
	AcCore::AdvanceObject(State, {}, World, 0.1, Update);
	assert(Manager.IsInterpolating() && State.CellId == Cell);
	AcCore::FDatLandBlock Destination{};
	Destination.Id = 0x1322FFFF;
	World.AddLandBlock(Destination);
	AcCore::AdvanceObject(State, {}, World, 0.2, Update);
	assert(!Manager.IsInterpolating() && State.CellId == Pack.CellId && State.Frame.Origin.X == 20);
	assert(State.Contact && State.Contact->CellId == Pack.CellId && State.bWalkable);

	Pack.PositionTimestamp = 2;
	Pack.Origin.Z = 2;
	assert(Manager.ApplyPosition(State, Pack, 96, false) == ERemotePositionUpdate::Placed);
	assert(State.Frame.Origin.Z == 2 && !State.Contact && !State.bWalkable);

	AcCore::FDatEnvironment Environment{};
	Environment.Id = 0x0D000001;
	Environment.Cells[1].CellBsp = std::make_unique<AcCore::FDatBspNode>();
	AcCore::FDatEnvCell Room{};
	Room.Id = 0x13220100;
	Room.EnvironmentId = Environment.Id;
	Room.CellStructure = 1;
	Room.Position.W = 1;
	World.AddEnvironment(std::move(Environment));
	World.AddInteriorCell(Room);
	Pack.CellId = Room.Id;
	Pack.PositionTimestamp = 3;
	Pack.TeleportTimestamp = 5;
	Pack.bHasContact = false;
	assert(Manager.ApplyPosition(State, Pack, 1, false) == ERemotePositionUpdate::Teleported);
	assert(State.CellId == Room.Id && State.Frame.Origin.Z == 2 && !State.Contact);
}

static void CheckForcePlacementClassification()
{
	AcCore::FPublicWeenieDesc Description{};
	constexpr uint32_t StorageClassId = 700;
	Description.ItemType = 0x200; // Container.
	assert(!AcCore::ShouldForceObjectPlacement(Description, StorageClassId));
	assert(!AcCore::ShouldForceObjectPlacement(Description, 0));
	Description.HookType = 1;
	assert(!AcCore::ShouldForceObjectPlacement(Description, StorageClassId));
	Description.HookItemTypes = 1;
	assert(AcCore::ShouldForceObjectPlacement(Description, StorageClassId));
	Description.HookType = 0;
	assert(!AcCore::ShouldForceObjectPlacement(Description, StorageClassId));
	Description.WeenieClassId = StorageClassId;
	assert(AcCore::ShouldForceObjectPlacement(Description, StorageClassId));
	assert(!AcCore::ShouldForceObjectPlacement(Description, 0));
	Description.WeenieClassId = StorageClassId + 1;
	Description.DescriptionFlags = 0x2000;
	assert(AcCore::ShouldForceObjectPlacement(Description, StorageClassId));
}

static void CheckForcePlacement()
{
	FSphereTransitionWorld World({});
	AcCore::FDatLandBlock Block{};
	Block.Id = Cell | 0xFFFF;
	World.AddLandBlock(Block);

	AcCore::FTransitionCollisionObject Obstacle{};
	Obstacle.CellId = Cell;
	Obstacle.Position = {{14, 10, 0}, 1};
	Obstacle.Spheres.push_back({{0, 0, 0.4f}, 5});
	World.SetCollisionObjects(Cell, {Obstacle});

	FObjectUpdateBody Body{};
	Body.Sphere = FDatSphere{{0, 0, 0.4f}, 0.4f};
	FObjectUpdateState State = MakeObject();
	State.Contact = FTransitionContact{Cell, {{0, 0, 1}, -1}, true};
	State.SlidingNormal = AcCore::FDatVector{1, 0, 0};
	State.StationaryFallFrames = 2;
	State.Velocity = {1, 2, 3};
	State.CachedVelocity = {4, 5, 6};
	State.Omega = {0, 1, 0};

	FPositionPack Pack = MakePack(14, 1);
	Pack.Origin.Z = -0.25f;
	Pack.Rotation.W = Pack.Rotation.Z = std::sqrt(0.5f);
	FRemotePositionManager Ordinary({3, 0, 4, 0}, World, Body);
	assert(Ordinary.ApplyPosition(State, Pack, 96, false) == ERemotePositionUpdate::PlacementFailed);
	assert(State.Frame.Origin.X == 10);

	FRemotePositionManager Forced({3, 0, 4, 0}, World, Body, true);
	assert(Forced.ApplyPosition(State, Pack, 96, false) == ERemotePositionUpdate::Placed);
	assert(State.Frame.Origin.X == 14 && State.Frame.Origin.Z == -0.25f && State.Frame.Z == Pack.Rotation.Z);

	constexpr uint32_t ObjectId = 0x80000001;
	AcCore::FNativeObjectRegistry Objects(World);
	Objects.RegisterObject(ObjectId, State, {3, 1, 4, 0}, Body, true);
	Pack.Origin.X = 192.125f;
	Pack.PositionTimestamp = 2;
	Pack.TeleportTimestamp = 5;
	Pack.bHasContact = false;
	assert(Objects.ApplyPosition({ObjectId, Pack}, 1, false) == ERemotePositionUpdate::AwaitingCell);
	const FObjectUpdateState* Placed = Objects.FindObject(ObjectId);
	assert(Placed && !Placed->bCellResolved && Placed->CellId == 0x12220001 && Placed->Frame.Origin.X == 0.125f);

	Block.Id = 0x1222FFFF;
	World.AddLandBlock(Block);
	Objects.RetryLostPositions(3);
	State = *Placed;
	assert(State.bCellResolved && State.UpdateTime == 3);
	assert(State.CellId == 0x12220001 && State.Frame.Origin.X == 0.125f && State.Frame.Origin.Z == -0.25f);
	assert(State.Contact && State.Contact->CellId == Cell && State.Contact->bIsWater && State.bWalkable);
	assert(State.Contact->Plane.Distance == -1 && State.Contact->Plane.Normal.Z == 1);
	assert(State.SlidingNormal && State.SlidingNormal->X == 1 && State.StationaryFallFrames == 2);
	assert(State.Velocity.Z == 3 && State.CachedVelocity.Z == 6 && State.Omega.Y == 1);
}

int main()
{
	FSphereTransitionWorld World({});
	AcCore::FDatLandBlock Block{};
	Block.Id = 0x1122FFFF;
	World.AddLandBlock(Block);
	CheckStampsAndPlacement();
	CheckNormalCorrection(World);
	CheckCombatCorrectionUsesPhysicsStep();
	CheckSnapAndRetry(World);
	CheckResidentPlacement();
	CheckForcePlacementClassification();
	CheckForcePlacement();
}
