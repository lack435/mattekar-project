#include "AcCore/AcNativeObjectRegistry.h"
#include "AcCore/AcObjectPositionConstraints.h"

#include <cassert>

using AcCore::ERemotePositionUpdate;
using AcCore::FDatLandBlock;
using AcCore::FNativeObjectRegistry;
using AcCore::FObjectUpdateState;
using AcCore::FSphereTransitionWorld;
using AcCore::FUpdatePosition;

static constexpr uint32_t ObjectId = 0x80000001;
static constexpr uint32_t SourceCell = 0x11220001;
static constexpr uint32_t DestinationCell = 0x12220001;
static constexpr uint32_t OtherCell = 0x13220001;
static constexpr uint16_t Instance = 3;

static void LoadBlock(FSphereTransitionWorld& World, uint32_t CellId)
{
	FDatLandBlock Block{};
	Block.Id = (CellId & 0xffff0000) | 0xffff;
	World.AddLandBlock(Block);
}

static void Register(FNativeObjectRegistry& Objects, uint16_t InstanceStamp = Instance, bool bForcePlacement = false)
{
	FObjectUpdateState State{};
	State.CellId = SourceCell;
	State.Frame.Origin = {10, 10, 0};
	State.bCellResolved = true;
	State.bActive = true;
	State.UpdateTime = 1;
	State.Velocity.X = 2;
	Objects.RegisterObject(ObjectId, State, {InstanceStamp, 5, 7, 0}, {}, bForcePlacement);
}

static FUpdatePosition MakeUpdate(uint32_t CellId, float X, uint16_t PositionStamp, uint16_t TeleportStamp)
{
	FUpdatePosition Message{};
	Message.ObjectId = ObjectId;
	Message.Position.CellId = CellId;
	Message.Position.Origin = {X, 10, 0};
	Message.Position.Rotation.Z = 1;
	Message.Position.InstanceTimestamp = Instance;
	Message.Position.PositionTimestamp = PositionStamp;
	Message.Position.TeleportTimestamp = TeleportStamp;
	return Message;
}

static void CheckLateLandBlock(bool bForcePlacement)
{
	FSphereTransitionWorld World({});
	LoadBlock(World, SourceCell);
	FNativeObjectRegistry Objects(World);
	Register(Objects, Instance, bForcePlacement);
	AcCore::FObjectPositionConstraints Constraints;
	Constraints.ConstrainTo(*Objects.FindObject(ObjectId), {SourceCell, {70, 10, 0}});
	assert(Constraints.IsFullyConstrained());

	const FUpdatePosition Teleport = MakeUpdate(SourceCell, 202, 6, 8);
	assert(Objects.ApplyPosition(Teleport, 0, false, &Constraints) == ERemotePositionUpdate::AwaitingCell);
	assert(!Constraints.IsFullyConstrained());
	const FObjectUpdateState* State = Objects.FindObject(ObjectId);
	assert(State && !State->bCellResolved && !State->bActive);
	assert(State->CellId == DestinationCell && State->Frame.Origin.X == 10 && State->Frame.Z == 1);
	LoadBlock(World, OtherCell);
	Objects.RetryLostPositions(2);
	assert(!State->bCellResolved && State->UpdateTime == 1);

	LoadBlock(World, DestinationCell);
	Objects.RetryLostPositions(3);
	assert(State->bCellResolved && State->bActive && State->UpdateTime == 3);
	assert(State->CellId == DestinationCell && State->Frame.Origin.X == 10 && State->Frame.Z == 1);
	if (bForcePlacement)
	{
		assert(!State->Contact && !State->bWalkable);
	}
	else
	{
		assert(State->Contact && State->Contact->CellId == DestinationCell && State->bWalkable);
	}
	assert(State->Velocity.X == 2);
	Objects.RetryLostPositions(4);
	assert(State->UpdateTime == 3);
	assert(Objects.ApplyPosition(Teleport, 0, false) == ERemotePositionUpdate::Stale);
}

static void CheckSupersededSnap()
{
	FSphereTransitionWorld World({});
	LoadBlock(World, SourceCell);
	FNativeObjectRegistry Objects(World);
	Register(Objects);

	FUpdatePosition Snap = MakeUpdate(DestinationCell, 11, 6, 7);
	Snap.Position.bHasContact = true;
	assert(Objects.ApplyPosition(Snap, 96, false) == ERemotePositionUpdate::AwaitingCell);
	const FUpdatePosition Latest = MakeUpdate(OtherCell, 12, 7, 7);
	assert(Objects.ApplyPosition(Latest, 0, false) == ERemotePositionUpdate::AwaitingCell);
	assert(Objects.ApplyPosition(Snap, 96, false) == ERemotePositionUpdate::Stale);
	Snap.Position.PositionTimestamp = 8;
	Snap.Position.InstanceTimestamp = Instance - 1;
	assert(Objects.ApplyPosition(Snap, 96, false) == ERemotePositionUpdate::Stale);
	Snap.Position.InstanceTimestamp = Instance;
	Snap.Position.TeleportTimestamp = 6;
	assert(Objects.ApplyPosition(Snap, 96, false) == ERemotePositionUpdate::Stale);
	const FObjectUpdateState* State = Objects.FindObject(ObjectId);
	assert(State && !State->bCellResolved && State->CellId == OtherCell);

	LoadBlock(World, DestinationCell);
	Objects.RetryLostPositions(2);
	assert(!State->bCellResolved && State->CellId == OtherCell);
	LoadBlock(World, OtherCell);
	Objects.RetryLostPositions(3);
	assert(State->bCellResolved && State->CellId == OtherCell && State->Frame.Origin.X == 12);
	assert(State->Contact && State->Contact->CellId == OtherCell);
}

static void CheckDeletedInstance()
{
	FSphereTransitionWorld World({});
	LoadBlock(World, SourceCell);
	FNativeObjectRegistry Objects(World);
	Register(Objects);
	const FUpdatePosition Teleport = MakeUpdate(DestinationCell, 11, 6, 8);
	assert(Objects.ApplyPosition(Teleport, 0, false) == ERemotePositionUpdate::AwaitingCell);
	assert(!Objects.DeleteObject({ObjectId, Instance - 1}));
	assert(Objects.DeleteObject({ObjectId, Instance}));
	assert(!Objects.FindObject(ObjectId));
	assert(Objects.ApplyPosition(Teleport, 0, false) == ERemotePositionUpdate::Stale);

	Register(Objects, Instance + 1);
	LoadBlock(World, DestinationCell);
	Objects.RetryLostPositions(2);
	const FObjectUpdateState* State = Objects.FindObject(ObjectId);
	assert(State && State->bCellResolved && State->CellId == SourceCell && State->UpdateTime == 1);
}

static void CheckBlockedPlacement(bool bInitiallyResident)
{
	FSphereTransitionWorld World({});
	LoadBlock(World, SourceCell);
	FNativeObjectRegistry Objects(World);
	Register(Objects);
	if (bInitiallyResident)
	{
		LoadBlock(World, DestinationCell);
	}
	AcCore::FTransitionCollisionObject Obstacle{};
	Obstacle.CellId = DestinationCell;
	Obstacle.Position = {{11, 10, 0}, 1};
	Obstacle.Spheres.push_back({{0, 0, 0.4f}, 5});
	World.SetCollisionObjects(DestinationCell, {Obstacle});

	const FUpdatePosition Teleport = MakeUpdate(DestinationCell, 11, 6, 8);
	const auto Expected = bInitiallyResident ? ERemotePositionUpdate::PlacementFailed : ERemotePositionUpdate::AwaitingCell;
	assert(Objects.ApplyPosition(Teleport, 0, false) == Expected);
	const FObjectUpdateState* State = Objects.FindObject(ObjectId);
	assert(State && State->bCellResolved == bInitiallyResident);
	if (!bInitiallyResident)
	{
		LoadBlock(World, DestinationCell);
		Objects.RetryLostPositions(2);
		assert(!State->bCellResolved);
	}
	World.SetCollisionObjects(DestinationCell, {});
	Objects.RetryLostPositions(3);
	assert(State->bCellResolved == bInitiallyResident);
	assert(State->CellId == (bInitiallyResident ? SourceCell : DestinationCell));
}

int main()
{
	CheckLateLandBlock(false);
	CheckLateLandBlock(true);
	CheckSupersededSnap();
	CheckDeletedInstance();
	CheckBlockedPlacement(true);
	CheckBlockedPlacement(false);
}
