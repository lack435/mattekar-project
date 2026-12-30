#pragma once

#include "AcCore/AcInventoryEvents.h"
#include "AcCore/AcInventoryGameplay.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"

namespace AcCore
{
	class FShadowState;
	struct FInboundMessage;
}

/**
 * #10280: a use that the server ends as if it had worked, though nothing came of it. Classic GDL puts what a recipe
 * leaves over (a dye's empty pot) in the main pack first. Without room there it stops, refuses an item that the client
 * never saw, and gives no reason. It says nothing at all of two items that it has no recipe for.
 */
class FAcNativeCraftUse final
{
public:
	/** An item was used on a target. */
	void Begin(const AcCore::FUseWithTarget& Use, const AcCore::FShadowState& World);
	/** A message while a use waits for its end. */
	void Observe(const AcCore::FInboundMessage& Message, uint32 PlayerId, const AcCore::FShadowState& World);
	/** Why nothing came of a use that has just ended without an error, or None when it may have worked. */
	AcCore::EInventoryRefusal FindUnsaidRefusal(const AcCore::FShadowState& World, bool bServerExplains) const;

private:
	/** Set for a cooking item, as a dye pot is: whatever a recipe makes of one, it uses up that item or its target. */
	TOptional<AcCore::FUseWithTarget> Sent;
	uint32 ToolCount = 0;
	uint32 TargetCount = 0;
	bool bNewItemRefused = false;
	bool bServerSpoke = false;
};
