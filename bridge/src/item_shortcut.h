// item_shortcut.h -- ADR 0017 P8 retail item shortcut mirror.
#pragma once

#include <windows.h>

#include "ac_bridge_protocol.h"

static inline uint32_t AcBridge_ItemShortcutCooldownEnchantId(
        uint32_t cooldown_id) {
    return cooldown_id < 0x8000u ? (0x18000u | cooldown_id) : 0u;
}

// v135 (#2679): the item cooldown group a cooldown-list record runs, or 0 when the record
// is not an item group's (a spell's own cooldown, another namespace). The inverse of
// AcBridge_ItemShortcutCooldownEnchantId.
static inline uint32_t AcBridge_ItemCooldownIdForEnchant(uint32_t enchant_id) {
    return (enchant_id & ~0x7FFFu) == 0x18000u ? (enchant_id & 0x7FFFu) : 0u;
}

// Records one running item cooldown group in list (each group once: a repeat keeps the
// record with the most time left). False when the record is not a running item cooldown,
// or the list is full (TRUNCATED is set then).
static inline bool AcBridge_AddItemCooldown(
        AcItemCooldowns* list, uint32_t cooldown_id, float duration,
        float remaining) {
    if (!list || cooldown_id == 0u || cooldown_id >= 0x8000u ||
        !(duration > 0.0f) || !(remaining > 0.0f) || remaining > duration) {
        return false;
    }
    for (uint32_t i = 0u; i < list->count && i < AC_ITEM_COOLDOWN_MAX; ++i) {
        AcItemCooldown& entry = list->cooldowns[i];
        if (entry.cooldown_id != cooldown_id) continue;
        if (remaining > entry.remaining) {
            entry.duration = duration;
            entry.remaining = remaining;
        }
        return true;
    }
    if (list->count >= AC_ITEM_COOLDOWN_MAX) {
        list->flags |= AC_ITEM_COOLDOWNS_TRUNCATED;
        return false;
    }
    AcItemCooldown& entry = list->cooldowns[list->count++];
    entry.cooldown_id = cooldown_id;
    entry.duration = duration;
    entry.remaining = remaining;
    entry._reserved = 0u;
    return true;
}

static inline void AcBridge_InitializeEmptyItemShortcutSnapshot(
        AcItemShortcutSnapshot* snapshot, uint32_t bridge_epoch,
        uint32_t player_epoch, uint32_t player_iid) {
    *snapshot = AcItemShortcutSnapshot{};
    snapshot->schema = AC_ITEM_SHORTCUT_SCHEMA;
    snapshot->byte_size = sizeof(AcItemShortcutSnapshot);
    snapshot->flags = AC_ITEM_SHORTCUT_SNAPSHOT_VALID |
        AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE;
    snapshot->bridge_epoch = bridge_epoch;
    snapshot->player_epoch = player_epoch;
    snapshot->player_iid = player_iid;
    snapshot->slot_count = AC_ITEM_SHORTCUT_SLOT_COUNT;
    for (uint32_t i = 0u; i < AC_ITEM_SHORTCUT_SLOT_COUNT; ++i) {
        snapshot->slots[i].index = i;
    }
}

// The kind of an occupied retail ShortCutData entry. Every one of the 18 slots
// is an ordinary shortcut, slot 0 included (retail's key 1; #2585).
static inline uint32_t AcBridge_ItemShortcutKindFor(uint32_t spell_id) {
    return spell_id != 0u ? AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL
                          : AC_ITEM_SHORTCUT_ITEM;
}

// Whether an assign/remove may target slot_index of snapshot: any of the 18
// slots, never a spell shortcut, and a removal only of an item.
static inline bool AcBridge_ItemShortcutEditTargetValid(
        const AcItemShortcutSnapshot& snapshot, uint32_t slot_index,
        uint32_t action) {
    if (slot_index >= AC_ITEM_SHORTCUT_SLOT_COUNT ||
        (action != AC_ITEM_SHORTCUT_ACTION_ASSIGN &&
         action != AC_ITEM_SHORTCUT_ACTION_REMOVE)) {
        return false;
    }
    const uint32_t kind = snapshot.slots[slot_index].kind;
    if (kind == AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL) return false;
    return action != AC_ITEM_SHORTCUT_ACTION_REMOVE ||
        kind == AC_ITEM_SHORTCUT_ITEM;
}

static inline bool AcBridge_ItemShortcutIdentityChanged(
        const AcItemShortcutSnapshot& next,
        const AcItemShortcutSnapshot& previous) {
    if (next.schema != previous.schema ||
        next.byte_size != previous.byte_size ||
        next.flags != previous.flags ||
        next.bridge_epoch != previous.bridge_epoch ||
        next.player_epoch != previous.player_epoch ||
        next.player_iid != previous.player_iid ||
        next.slot_count != previous.slot_count ||
        next.occupied_count != previous.occupied_count) {
        return true;
    }
    for (uint32_t i = 0u; i < AC_ITEM_SHORTCUT_SLOT_COUNT; ++i) {
        const AcItemShortcutSlot& a = next.slots[i];
        const AcItemShortcutSlot& b = previous.slots[i];
        if (a.index != b.index || a.kind != b.kind ||
            a.object_iid != b.object_iid ||
            a.spell_id != b.spell_id) {
            return true;
        }
    }
    return false;
}

void AcBridge_ItemShortcutsInitialize(
    AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_ItemShortcutsShutdown();
void AcBridge_UpdateItemShortcuts(
    AcBridgeShared* shared, uint32_t player_iid);
void AcBridge_TickItemShortcutOperations(
    AcBridgeShared* shared, uint32_t player_iid);
