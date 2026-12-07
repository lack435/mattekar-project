#pragma once

#include "AcCore/AcInventoryGameplay.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

namespace AcCore
{
	class FShadowState;
	struct FInboundMessage;
}

struct FAcNativeInventoryCompletion
{
	bool bComplete = false;
	uint32 Error = 0;
	bool bFailed = false;

	bool HasFailed() const { return bFailed || Error != 0; }
};

FString AcNativeInventoryRefusalText(const AcCore::FInventoryDecision& Decision, const AcCore::FShadowState& World,
	uint32 ItemId);
bool AcChangesNativeInventory(const AcCore::FInboundMessage& Message);
FAcNativeInventoryCompletion AcMatchNativeInventoryResponse(const AcCore::FInboundMessage& Message,
	uint32 PlayerId, uint32 ItemId, const AcCore::FInventoryDecision& Pending, bool bClosingExternal);
