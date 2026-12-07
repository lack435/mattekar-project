#pragma once

#include "AcBridgeReaderTypes.h"

namespace AcCore
{
	class FEnchantmentRegistry;
}

/**
 * #7100: the native player's running item cooldown groups, read from the cooldown enchantments in its
 * registry the way the stock item tile asks (spell id 0x8000 + the item's cooldown id), at Now on the
 * native session's clock. Expired and malformed records are left out.
 */
FAcItemCooldownsState AcProjectNativeItemCooldowns(
	const AcCore::FEnchantmentRegistry& Registry, uint32 PlayerId, double Now);
