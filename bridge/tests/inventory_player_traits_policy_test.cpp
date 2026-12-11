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

    // v199 identity: each value is known on its own, behind its own bit.
    const uint32_t kIdentityFlags = AC_INVENTORY_SNAPSHOT_GENDER_KNOWN
        | AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN;
    static_assert(((AC_INVENTORY_SNAPSHOT_GENDER_KNOWN
        | AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN) & 0x7Fu) == 0u,
        "the identity bits must not collide with the v102 snapshot flags");
    header = ValidHeader();
    AcInventory_SetPlayerTraits(&header, true, 11u, false, 0u);
    AcInventory_SetPlayerIdentity(&header, true, 1u, AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER);
    if ((header.flags & kIdentityFlags) != kIdentityFlags) return 15;
    if (header.gender != 1u
            || header.player_killer_status != AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER) return 16;
    if ((header.flags & kTraitFlags) != kTraitFlags || header.heritage_group != 11u) return 17;

    // Gender missing or zero: only the PK status is known.
    AcInventory_SetPlayerIdentity(&header, false, 2u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER);
    if ((header.flags & kIdentityFlags) != AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN) return 18;
    if (header.gender != 0u || header.player_killer_status != AC_PLAYER_KILLER_STATUS_PLAYER_KILLER) return 19;
    AcInventory_SetPlayerIdentity(&header, true, 0u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER);
    if ((header.flags & AC_INVENTORY_SNAPSHOT_GENDER_KNOWN) != 0u) return 20;

    // An unknown or out-of-range PK status is not published; the gender still is.
    AcInventory_SetPlayerIdentity(&header, true, 2u, AC_PLAYER_KILLER_STATUS_UNKNOWN);
    if ((header.flags & kIdentityFlags) != AC_INVENTORY_SNAPSHOT_GENDER_KNOWN) return 21;
    if (header.gender != 2u || header.player_killer_status != 0u) return 22;
    AcInventory_SetPlayerIdentity(&header, true, 2u, 4u);
    if ((header.flags & AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN) != 0u) return 23;

    // A non-VALID snapshot publishes nothing.
    header = {};
    AcInventory_SetPlayerIdentity(&header, true, 1u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER);
    if (header.flags != 0u || header.gender != 0u || header.player_killer_status != 0u) return 24;

    // Re-applying with nothing found clears the earlier values and bits only.
    header = ValidHeader();
    AcInventory_SetPlayerIdentity(&header, true, 1u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE);
    AcInventory_SetPlayerIdentity(&header, false, 0u, AC_PLAYER_KILLER_STATUS_UNKNOWN);
    if ((header.flags & kIdentityFlags) != 0u) return 25;
    if (header.gender != 0u || header.player_killer_status != 0u) return 26;
    if ((header.flags & AC_INVENTORY_SNAPSHOT_COMPLETE) == 0u) return 27;

    // The status as retail's IsPK / IsPKLite and ACE's PlayerKillerStatus read it.
    if (AcInventory_PlayerKillerStatusFromBitfield(0u) != AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER) return 28;
    if (AcInventory_PlayerKillerStatusFromBitfield(0x20u | 0x8u) != AC_PLAYER_KILLER_STATUS_PLAYER_KILLER) return 29;
    if (AcInventory_PlayerKillerStatusFromBitfield(0x2000000u) != AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE) return 30;
    if (AcInventory_PlayerKillerStatusFromBitfield(1u << 21) != AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER) return 31;
    if (AcInventory_PlayerKillerStatusFromQuality(2) != AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER) return 32;
    if (AcInventory_PlayerKillerStatusFromQuality(4) != AC_PLAYER_KILLER_STATUS_PLAYER_KILLER) return 33;
    if (AcInventory_PlayerKillerStatusFromQuality(64) != AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE) return 34;
    return 0;
}
