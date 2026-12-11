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

constexpr uint32_t AcInventoryGenderProperty = 113u;
constexpr uint32_t AcInventoryPlayerKillerStatusProperty = 134u;

// v199: retail's own PK test reads two PublicWeenieDesc._bitfield bits
// (ACCWeenieObject::IsPK 0x58D6E0 bit 5, IsPKLite 0x58D6D0 bit 25); the
// character panels name a weenie with neither a Non-Player Killer.
inline uint32_t AcInventory_PlayerKillerStatusFromBitfield(uint32_t bitfield) {
    if ((bitfield & (1u << 5)) != 0u) return AC_PLAYER_KILLER_STATUS_PLAYER_KILLER;
    if ((bitfield & (1u << 25)) != 0u) return AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE;
    return AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER;
}

// v199: the same status from STypeInt 134 PlayerKillerStatus (ACE: 4 PK, 64 PK
// Lite), which retail turns into those two bits when it changes; any other
// value is a Non-Player Killer.
inline uint32_t AcInventory_PlayerKillerStatusFromQuality(int32_t status) {
    if (status == 4) return AC_PLAYER_KILLER_STATUS_PLAYER_KILLER;
    if (status == 64) return AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE;
    return AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER;
}

// v199: publish the player's Gender (STypeInt 113) and PK status (an
// AcPlayerKillerStatus) in the player inventory snapshot header. Each is known
// only on a valid snapshot with a non-zero value; zero never means "none".
inline void AcInventory_SetPlayerIdentity(AcInventorySnapshotHeader* header,
        bool genderFound, uint32_t gender, uint32_t playerKillerStatus) {
    header->flags &= ~(uint32_t)(AC_INVENTORY_SNAPSHOT_GENDER_KNOWN
        | AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN);
    header->gender = 0u;
    header->player_killer_status = 0u;
    if ((header->flags & AC_INVENTORY_SNAPSHOT_VALID) == 0u) {
        return;
    }
    if (genderFound && gender != 0u) {
        header->gender = gender;
        header->flags |= AC_INVENTORY_SNAPSHOT_GENDER_KNOWN;
    }
    if (playerKillerStatus >= AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER
            && playerKillerStatus <= AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE) {
        header->player_killer_status = playerKillerStatus;
        header->flags |= AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN;
    }
}
