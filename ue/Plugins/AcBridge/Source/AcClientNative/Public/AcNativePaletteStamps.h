#pragma once

#include "HAL/Platform.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

/**
 * What the palette slots of one frame buffer hold (#10483). A palette gets a number when it is composed, and no other
 * composition ever gets that number, so two slots with the same number hold the same bytes; 0 says nothing about a slot.
 * Keep it beside the buffer it describes and hand it to whatever writes that buffer's palettes.
 */
struct FAcNativePaletteStamps
{
	/** True when Slot already holds the palette numbered Stamp; otherwise the caller writes the slot, and it is noted. */
	bool TakeSlot(uint32 Slot, uint64 Stamp)
	{
		const bool bHeld = Stamp && Slots[Slot] == Stamp;
		Slots[Slot] = Stamp;
		return bHeld;
	}

	uint64 Slots[AC_BRIDGE_MAX_PALETTES]{};
};
