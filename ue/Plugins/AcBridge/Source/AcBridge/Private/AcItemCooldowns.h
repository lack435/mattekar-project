#pragma once

#include "AcBridgeReaderTypes.h"
#include "Kit/AcUiItemSlot.h"

/**
 * #2679: how an item tile shows its item's cooldown, from the one source every surface reads
 * (UAcInventoryDomain::GetItemCooldowns, the bridge's v135 active item cooldowns). Retail's
 * UIElement_UIItem::UpdateCooldownDisplay asks the player's enchantment registry by the item's own
 * cooldown group, on every item element; this is that question, so the shortcut bar, the Inventory's grid
 * and paper doll, the loot window, Salvage and Housing agree, and every item of a group cools down together.
 */
namespace AcItemCooldownTiles
{
	/** CooldownId's share left (0 to 1; 0 when it is not running) and its seconds left. */
	inline float RatioLeft(const FAcItemCooldownsState& Cooldowns, int64 CooldownId, float& OutRemainingSeconds)
	{
		OutRemainingSeconds = 0.0f;
		const FAcItemCooldownEntry* Entry = CooldownId > 0 && CooldownId < 0x8000
			? Cooldowns.Find(static_cast<uint32>(CooldownId)) : nullptr;
		if (!Entry || Entry->Duration <= 0.0f || Entry->Remaining <= 0.0f)
		{
			return 0.0f;
		}
		OutRemainingSeconds = Entry->Remaining;
		return FMath::Clamp(Entry->Remaining / Entry->Duration, 0.0f, 1.0f);
	}

	/** Paint CooldownId's running cooldown on Tile (the kit's scrim from the bottom and the seconds), or none. */
	inline void ApplyToSlot(UAcUiItemSlot& Tile, const FAcItemCooldownsState& Cooldowns, int64 CooldownId)
	{
		float RemainingSeconds = 0.0f;
		const float Ratio = RatioLeft(Cooldowns, CooldownId, RemainingSeconds);
		Tile.SetCooldown(Ratio, RemainingSeconds);
	}
}
