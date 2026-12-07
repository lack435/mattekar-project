#include "AcNativeApproachRange.h"

#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

/** Retail checks each watched object this often, the first time a check interval after the window opened. */
static constexpr double CheckIntervalSeconds = 1.0;

bool FAcNativeApproachRange::HasLeft(uint32 ObjectId, double Range, const AcCore::FShadowState& World,
	AcCore::FPlayerMovement& Player, const AcCore::FPlayerMovementSnapshot& Movement, double Now)
{
	if (ObjectId != WatchedId)
	{
		WatchedId = ObjectId;
		NextCheck = Now + CheckIntervalSeconds;
		bLeft = false;
		return false;
	}
	if (!WatchedId || bLeft || Now < NextCheck)
	{
		return false;
	}
	NextCheck = Now + CheckIntervalSeconds;
	// A missing object (or player) is out of range, as retail's check finds it.
	bLeft = !Player.IsWithinObjectRange(World, Movement, WatchedId, Range);
	return bLeft;
}

double AcNativeUseRadius(const AcCore::FShadowState& World, uint32 ObjectId)
{
	const auto Found = World.GetObjects().find(ObjectId);
	return Found != World.GetObjects().end() ? static_cast<double>(Found->second.Description.Weenie.UseRadius) : 0.0;
}
