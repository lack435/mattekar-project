#include "inventory_player_traits_policy.h"

static AcInventorySnapshotHeader ValidHeader()
{
    AcInventorySnapshotHeader header = {};
    header.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    return header;
}

static const uint32_t kTraitFlags =
    AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN | AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN;

int main()
{
    static_assert((AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN & 0x1Fu) == 0u
        && (AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN & 0x1Fu) == 0u,
        "the trait bits must not collide with the v41 snapshot flags");

    // Both found: both known, raw values kept.
    AcInventorySnapshotHeader header = ValidHeader();
    AcInventory_SetPlayerTraits(&header, true, 6u, true, 5u);
    if ((header.flags & kTraitFlags) != kTraitFlags) return 1;
    if (header.heritage_group != 6u || header.aetheria_bitfield != 5u) return 2;
    if ((header.flags & AC_INVENTORY_SNAPSHOT_COMPLETE) == 0u) return 3;

    // Aetheria missing once heritage is known: known, no sigil unlocked.
    header = ValidHeader();
    AcInventory_SetPlayerTraits(&header, true, 1u, false, 7u);
    if ((header.flags & kTraitFlags) != kTraitFlags) return 4;
    if (header.heritage_group != 1u || header.aetheria_bitfield != 0u) return 5;

    // Heritage missing: neither is known, even when aetheria was found.
    header = ValidHeader();
    AcInventory_SetPlayerTraits(&header, false, 0u, true, 7u);
    if ((header.flags & kTraitFlags) != 0u) return 6;
    if (header.heritage_group != 0u || header.aetheria_bitfield != 0u) return 7;

    // A zero heritage is no heritage.
    header = ValidHeader();
    AcInventory_SetPlayerTraits(&header, true, 0u, true, 3u);
    if ((header.flags & kTraitFlags) != 0u) return 8;
    if (header.aetheria_bitfield != 0u) return 9;

    // A non-VALID snapshot publishes nothing.
    header = {};
    AcInventory_SetPlayerTraits(&header, true, 2u, true, 3u);
    if (header.flags != 0u || header.heritage_group != 0u
            || header.aetheria_bitfield != 0u) return 10;

    // Raw bits outside the three sigils pass through unchanged.
    header = ValidHeader();
    AcInventory_SetPlayerTraits(&header, true, 13u, true, 0x0Fu);
    if (header.aetheria_bitfield != 0x0Fu || header.heritage_group != 13u) return 11;

    // Re-applying with nothing found clears the earlier values and bits.
    AcInventory_SetPlayerTraits(&header, false, 0u, false, 0u);
    if ((header.flags & kTraitFlags) != 0u) return 12;
    if (header.heritage_group != 0u || header.aetheria_bitfield != 0u) return 13;
    if ((header.flags & AC_INVENTORY_SNAPSHOT_VALID) == 0u) return 14;
    return 0;
}
