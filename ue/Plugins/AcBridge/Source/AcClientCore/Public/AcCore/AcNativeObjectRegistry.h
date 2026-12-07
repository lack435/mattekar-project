#pragma once

#include "AcCore/AcRemotePositionManager.h"

#include <map>

namespace AcCore
{
	// Native physics instances and their received position corrections.
	class FNativeObjectRegistry final
	{
	public:
		// The collision world must outlive the registry.
		explicit FNativeObjectRegistry(const FSphereTransitionWorld& InWorld) : World(InWorld) {}

		// The caller has accepted the instance and supplies its initial physics state.
		void RegisterObject(uint32_t ObjectId, const FObjectUpdateState& State, FRemotePositionTimestamps Timestamps,
			const FObjectUpdateBody& Body, bool bForcePlacement = false);
		bool DeleteObject(const FDeleteObject& Message);
		const FObjectUpdateState* FindObject(uint32_t ObjectId) const;
		ERemotePositionUpdate ApplyPosition(const FUpdatePosition& Message, float PlayerDistance, bool bMovingTo,
			FObjectPositionConstraints* Constraints = nullptr);

		// Call after publishing a batch of newly resident collision data.
		void RetryLostPositions(double Now);

	private:
		struct FObject
		{
			FObjectUpdateState State;
			FRemotePositionManager Position;
		};

		const FSphereTransitionWorld& World;
		std::map<uint32_t, FObject> Objects;
	};
}
