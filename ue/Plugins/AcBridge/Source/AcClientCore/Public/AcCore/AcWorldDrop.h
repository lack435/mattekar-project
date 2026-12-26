#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <string>

namespace AcCore
{
	class FShadowState;

	/** Where an inventory item released over the world goes. */
	enum class EWorldDropRoute : uint8_t
	{
		/** Nowhere: the item stays, and Notice (when there is one) says why. */
		Refused,
		Ground,
		/** Onto the player: into the packs, the main one first. */
		OwnPack,
		Give,
		/** Into the open world container. */
		Store,
		/** Onto the vendor's sell list, opening the vendor first when it is not. */
		Sell,
		/** Into a secure trade with the player, opening it first when there is none. */
		Trade
	};

	struct FWorldDropQuery
	{
		uint32_t ItemId = 0;
		/** The object under the pointer; 0 for the bare ground. */
		uint32_t TargetId = 0;
		/** How much of the stack the drag carries. */
		uint32_t Quantity = 0;
		/** The world container the player has open; 0 for none. */
		uint32_t OpenContainerId = 0;
		/** "Drag item on player opens secure trade" is on. */
		bool bTradeOnPlayer = false;
		bool bPlayerAirborne = false;
	};

	struct FWorldDropDecision
	{
		EWorldDropRoute Route = EWorldDropRoute::Refused;
		std::string Notice;
	};

	/** Retail's order (re/wire/native-inventory-actions.md, "Dragging an item onto the world"). Never sends anything. */
	AC_CORE_API FWorldDropDecision PlanWorldDrop(const FShadowState& World, const FWorldDropQuery& Query);
}
