#include "AcCore/AcNativeObjectRegistry.h"

namespace AcCore
{
	void FNativeObjectRegistry::RegisterObject(uint32_t ObjectId, const FObjectUpdateState& State,
		FRemotePositionTimestamps Timestamps, const FObjectUpdateBody& Body, bool bForcePlacement)
	{
		FObjectUpdateBody ObjectBody = Body;
		ObjectBody.ObjectId = ObjectId;
		Objects.insert_or_assign(ObjectId,
			FObject{State, FRemotePositionManager(Timestamps, World, ObjectBody, bForcePlacement)});
	}

	bool FNativeObjectRegistry::DeleteObject(const FDeleteObject& Message)
	{
		const auto Object = Objects.find(Message.ObjectId);
		if (Object == Objects.end() || Object->second.Position.Timestamps.Instance != Message.InstanceSequence)
		{
			return false;
		}
		Objects.erase(Object);
		return true;
	}

	const FObjectUpdateState* FNativeObjectRegistry::FindObject(uint32_t ObjectId) const
	{
		const auto Object = Objects.find(ObjectId);
		return Object == Objects.end() ? nullptr : &Object->second.State;
	}

	ERemotePositionUpdate FNativeObjectRegistry::ApplyPosition(const FUpdatePosition& Message,
		float PlayerDistance, bool bMovingTo, FObjectPositionConstraints* Constraints)
	{
		const auto Object = Objects.find(Message.ObjectId);
		if (Object == Objects.end())
		{
			return ERemotePositionUpdate::Stale;
		}
		return Object->second.Position.ApplyPosition(Object->second.State, Message.Position, PlayerDistance,
			bMovingTo, Constraints);
	}

	void FNativeObjectRegistry::RetryLostPositions(double Now)
	{
		for (auto& Object : Objects)
		{
			Object.second.Position.RetryLostPosition(Object.second.State, Now);
		}
	}
}
