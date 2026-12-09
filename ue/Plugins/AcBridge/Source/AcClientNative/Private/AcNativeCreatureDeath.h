#pragma once

#include "AcCore/AcRemoteMovement.h"
#include "AcNativeOriginalViewFrame.h"

namespace AcCore
{
	class FShadowState;
	struct FInboundMessage;
}

AcObject AcProjectNativeDyingCreature(const AcCore::FCreateObject& Object,
	const AcCore::FRemoteMovementSnapshot& Motion);

// Owned by the session's presentation publication, independent of authoritative object lifetime.
class FAcNativeCreatureDeath final
{
public:
	void Observe(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message,
		std::optional<AcCore::FRemoteCreatureDeathSnapshot> DeletedMotion, double Now);
	void ForgetObject(uint32 ObjectId)
	{
		Bodies.Remove(ObjectId);
		Corpses.Remove(ObjectId);
	}
	void Publish(const AcCore::FShadowState& World,
		const std::vector<AcCore::FRemoteMovementSnapshot>& Movement, double Now, FAcNativeOriginalViewFrame& Out);

private:
	struct FBody
	{
		AcObject Object{};
		FAcNativeOriginalViewAppearance Appearance;
		std::vector<AcCore::FObjectPosition> FramePoses;
		double StartTime = 0.0;
		double ClipStartTime = 0.0;
		double EndTime = 0.0;
		bool bPublished = false;
		bool bPublishedTerminalFrame = false;
	};

	struct FCorpse
	{
		uint16 Instance = 0;
		double Time = 0.0;
	};

	TMap<uint32, FBody> Bodies;
	TMap<uint32, FCorpse> Corpses;
};
