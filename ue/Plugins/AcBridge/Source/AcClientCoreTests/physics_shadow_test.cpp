#include "AcCore/AcPhysicsShadow.h"
#include "AcCore/AcObjectUpdate.h"
#include "../AcClientCore/Private/AcCore/AcPhysicsShadowClock.h"

#include <cassert>
#include <limits>

using AcCore::ComparePhysicsShadowPoses;
using AcCore::EPhysicsShadowDifference;
using AcCore::FPhysicsShadowPose;

static uint32_t Difference(EPhysicsShadowDifference Value)
{
	return static_cast<uint32_t>(Value);
}

static void CheckWorldPhysicsClock()
{
	AcCore::FPhysicsShadowClock Clock;
	// Bridge publications 474318 through 474321 bracket the first walk step.
	constexpr double First = 310097053.830003679;
	assert(Clock.ShouldAdvance(First));
	assert(!Clock.ShouldAdvance(310097053.839812100));
	assert(!Clock.ShouldAdvance(310097053.854423285));
	assert(Clock.ShouldAdvance(310097053.869502366));
	assert(!Clock.ShouldAdvance(310097053.884543657));

	assert(!Clock.ShouldAdvance(0.0));
	assert(!Clock.ShouldAdvance(std::numeric_limits<double>::quiet_NaN()));
	assert(Clock.ShouldAdvance(1.0 / 30.0));
}

static void CheckMovementAfterEachPhysicsSubstep()
{
	AcCore::FSphereTransitionWorld World({});
	AcCore::FObjectUpdateState State{};
	State.bActive = true;
	State.bCellResolved = true;
	AcCore::FObjectUpdateInput Input{};
	uint32_t Steps = 0;
	Input.AdvanceMovement = [&]()
	{
		++Steps;
		assert(State.UpdateTime == Steps * 0.2);
	};
	const AcCore::FObjectUpdateResult Result = AcCore::AdvanceObject(State, {}, World, 0.41, Input);
	assert(Result.Substeps == 2 && Steps == 2);
	State.bCellResolved = false;
	assert(AcCore::AdvanceObject(State, {}, World, 0.46, Input).Substeps == 0 && Steps == 2);
}

int main()
{
	CheckWorldPhysicsClock();
	CheckMovementAfterEachPhysicsSubstep();
	FPhysicsShadowPose Retail{};
	Retail.CellId = 0x06020029;
	Retail.Origin.Z = 367.22845458984375f;
	FPhysicsShadowPose Native = Retail;
	Native.Origin.Z -= 0.000152587890625f;
	assert(ComparePhysicsShadowPoses(Native, Retail) == Difference(EPhysicsShadowDifference::Position));
	assert(!ComparePhysicsShadowPoses(Native, Retail, 5));
	Native.Origin.Z -= 0.000152587890625f;
	assert(ComparePhysicsShadowPoses(Native, Retail, 100) == Difference(EPhysicsShadowDifference::Position));

	Native = Retail;
	Native.CellId = 0x07020001;
	Native.Origin.X -= 192.0f;
	assert(ComparePhysicsShadowPoses(Native, Retail) == Difference(EPhysicsShadowDifference::Cell));
	Native.Origin.X = std::numeric_limits<float>::infinity();
	assert(ComparePhysicsShadowPoses(Native, Retail) ==
		(Difference(EPhysicsShadowDifference::Cell) | Difference(EPhysicsShadowDifference::Position)));

	Retail.Contact = AcCore::FDatPlane{{0, 0, 1}, -1};
	Retail.ContactCellId = Retail.CellId;
	Retail.AnimationId = 0x03000001;
	Retail.AnimationFrame = 7.999999;
	Native = Retail;
	Native.Contact->Distance = -1.00009f;
	assert(!ComparePhysicsShadowPoses(Native, Retail));
	Native.Contact->Distance = -1.00011f;
	Native.AnimationFrame = 8.0;
	Native.bWalkable = true;
	assert(ComparePhysicsShadowPoses(Native, Retail) == (Difference(EPhysicsShadowDifference::ContactPlane) |
		Difference(EPhysicsShadowDifference::AnimationFrame) | Difference(EPhysicsShadowDifference::Walkability)));
}
