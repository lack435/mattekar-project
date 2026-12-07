#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

constexpr uint32_t AcInventoryHeritageProperty = 188u;
constexpr uint32_t AcInventoryAetheriaProperty = 322u;

// v102: publish the player's HeritageGroup (STypeInt 188) and AetheriaBitfield
// (STypeInt 322) in the player inventory snapshot header. Heritage is known only
// when the client holds a non-zero value on a valid snapshot (every player has
// one, so finding it proves the player description ints are loaded). Aetheria is
// known exactly when heritage is: a missing property then reads as 0, no sigil
// unlocked, as retail's gmPaperDollUI::UpdateAetheria reads it.
inline void AcInventory_SetPlayerTraits(AcInventorySnapshotHeader* header,
        bool heritageFound, uint32_t heritage,
        bool aetheriaFound, uint32_t aetheria) {
    header->flags &= ~(uint32_t)(AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN
        | AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN);
    header->heritage_group = 0u;
    header->aetheria_bitfield = 0u;
    if ((header->flags & AC_INVENTORY_SNAPSHOT_VALID) == 0u
            || !heritageFound || heritage == 0u) {
        return;
    }
    header->heritage_group = heritage;
    header->aetheria_bitfield = aetheriaFound ? aetheria : 0u;
    header->flags |= AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN
        | AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN;
}
