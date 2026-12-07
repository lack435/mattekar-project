#pragma once

#include "HAL/Platform.h"

#include <vector>

namespace AcCore
{
	class FShadowState;
	struct FInboundMessage;
}

struct FAcNativeSelectionVitalState
{
	uint32 ObjectId = 0;
	uint16 Instance = 0;
	bool bHealthValid = false;
	float HealthFraction = 0.0f;
	bool bManaValid = false;
	float ManaFraction = 0.0f;
};

class FAcNativeSelectionQueries final
{
public:
	bool Refresh(const AcCore::FShadowState& World, uint32 Selection);
	bool Observe(const AcCore::FInboundMessage& Message, uint32 PlayerId);
	std::vector<uint8> TakeAction(uint32 Sequence);
	const FAcNativeSelectionVitalState& GetState() const { return State; }

private:
	enum class EQueryKind : uint8 { None, Health, Mana };
	EQueryKind Classify(const AcCore::FShadowState& World, uint32 Selection) const;
	bool ApplyHealth(uint32 ObjectId, float Fraction);
	bool ApplyMana(uint32 ObjectId, float Fraction, bool bSucceeded);

	FAcNativeSelectionVitalState State;
	EQueryKind Desired = EQueryKind::None;
	uint32 HealthTarget = 0;
	uint16 HealthInstance = 0;
	uint32 ManaTarget = 0;
	uint16 ManaInstance = 0;
	bool bManaFailed = false;
	bool bHealthStopPending = false;
	bool bManaStopPending = false;
};
