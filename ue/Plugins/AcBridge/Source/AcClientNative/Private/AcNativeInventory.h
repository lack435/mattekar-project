#pragma once

#include "AcCore/AcInventoryGameplay.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

namespace AcCore
{
	class FShadowState;
	struct FInboundMessage;
	struct FInventoryEvent;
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
/** The codes that no sentence is printed for: retail's server explains them in a line of their own. */
bool AcIsInventoryFailureExplained(uint32 Code);
bool AcChangesNativeInventory(const AcCore::FInboundMessage& Message);
/** The message's inventory event if it is about this player, else null. */
const AcCore::FInventoryEvent* AcFindNativeInventoryResponse(const AcCore::FInboundMessage& Message, uint32 PlayerId);
FAcNativeInventoryCompletion AcMatchNativeInventoryResponse(const AcCore::FInboundMessage& Message,
	uint32 PlayerId, uint32 ItemId, const AcCore::FInventoryDecision& Pending, bool bClosingExternal);

/** How many the item's stack holds: 1 for an item that does not stack, 0 for an unknown one. */
uint32 AcNativeStackCount(const AcCore::FShadowState& World, uint32 ItemId);
