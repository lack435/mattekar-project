// item_shortcut_channel_test.cpp -- ADR 0017 P8 identity-generation policy.

#include <assert.h>
#include <string.h>

#include "AcItemShortcutPolicy.h"
#include "../src/item_shortcut.h"

namespace {
    AcItemShortcutSnapshot BaseSnapshot() {
        AcItemShortcutSnapshot snapshot{};
        snapshot.schema = AC_ITEM_SHORTCUT_SCHEMA;
        snapshot.byte_size = sizeof(snapshot);
        snapshot.flags =
            AC_ITEM_SHORTCUT_SNAPSHOT_VALID |
            AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE;
        snapshot.bridge_epoch = 1u;
        snapshot.player_epoch = 1u;
        snapshot.player_iid = 0x50000001u;
        snapshot.slot_count = AC_ITEM_SHORTCUT_SLOT_COUNT;
        snapshot.occupied_count = 2u;
        for (uint32_t i = 0u; i < AC_ITEM_SHORTCUT_SLOT_COUNT; ++i) {
            snapshot.slots[i].index = i;
        }
        // Slot 0 is retail's first shortcut (key 1): here a Pyreal coin stack.
        snapshot.slots[0].kind = AC_ITEM_SHORTCUT_ITEM;
        snapshot.slots[0].object_iid = 0x8000288Fu;
        snapshot.slots[0].flags =
            AC_ITEM_SHORTCUT_FLAG_OCCUPIED |
            AC_ITEM_SHORTCUT_FLAG_AVAILABLE;
        snapshot.slots[1].kind = AC_ITEM_SHORTCUT_ITEM;
        snapshot.slots[1].object_iid = 0x80000001u;
        snapshot.slots[1].flags =
            AC_ITEM_SHORTCUT_FLAG_OCCUPIED |
            AC_ITEM_SHORTCUT_FLAG_AVAILABLE;
        snapshot.slots[1].cooldown_id = 221u;
        return snapshot;
    }
}

int main() {
    AcItemShortcutSnapshot empty{};
    AcBridge_InitializeEmptyItemShortcutSnapshot(
        &empty, 7u, 11u, 0x50000001u);
    assert(empty.schema == AC_ITEM_SHORTCUT_SCHEMA);
    assert(empty.byte_size == sizeof(AcItemShortcutSnapshot));
    assert((empty.flags & AC_ITEM_SHORTCUT_SNAPSHOT_VALID) != 0u);
    assert((empty.flags & AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE) != 0u);
    assert(empty.bridge_epoch == 7u);
    assert(empty.player_epoch == 11u);
    assert(empty.player_iid == 0x50000001u);
    assert(empty.slot_count == AC_ITEM_SHORTCUT_SLOT_COUNT);
    assert(empty.occupied_count == 0u);
    for (uint32_t i = 0u; i < AC_ITEM_SHORTCUT_SLOT_COUNT; ++i) {
        assert(empty.slots[i].index == i);
        assert(empty.slots[i].kind == AC_ITEM_SHORTCUT_EMPTY);
        assert(empty.slots[i].object_iid == 0u);
    }

    // #2585: every one of the 18 slots, slot 0 included, is an ordinary
    // shortcut that can hold an item and be edited.
    assert(AcBridge_ItemShortcutKindFor(0u) == AC_ITEM_SHORTCUT_ITEM);
    assert(AcBridge_ItemShortcutKindFor(1234u) ==
        AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL);
    {
        AcItemShortcutSnapshot edits = BaseSnapshot();
        edits.slots[2].kind = AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL;
        edits.slots[2].spell_id = 1234u;
        assert(AcBridge_ItemShortcutEditTargetValid(
            edits, 0u, AC_ITEM_SHORTCUT_ACTION_REMOVE));
        assert(AcBridge_ItemShortcutEditTargetValid(
            edits, 0u, AC_ITEM_SHORTCUT_ACTION_ASSIGN));
        assert(AcBridge_ItemShortcutEditTargetValid(
            edits, 17u, AC_ITEM_SHORTCUT_ACTION_ASSIGN));
        assert(!AcBridge_ItemShortcutEditTargetValid(
            edits, 18u, AC_ITEM_SHORTCUT_ACTION_ASSIGN));
        assert(!AcBridge_ItemShortcutEditTargetValid(
            edits, 3u, AC_ITEM_SHORTCUT_ACTION_REMOVE));
        assert(!AcBridge_ItemShortcutEditTargetValid(
            edits, 2u, AC_ITEM_SHORTCUT_ACTION_ASSIGN));
        assert(!AcBridge_ItemShortcutEditTargetValid(
            edits, 0u, AC_ITEM_SHORTCUT_ACTION_NONE));
    }

    assert(AcBridge_ItemShortcutCooldownEnchantId(3u) == 0x18003u);
    assert(AcBridge_ItemShortcutCooldownEnchantId(221u) == 0x180DDu);
    assert(AcBridge_ItemShortcutCooldownEnchantId(0x8000u) == 0u);
    assert(!AcItemShortcutContextEpochChanged(
        0u, 0u, 4u, 0x50000001u));
    assert(AcItemShortcutContextEpochChanged(
        4u, 0x50000001u, 5u, 0x50000001u));
    assert(AcItemShortcutContextEpochChanged(
        4u, 0x50000001u, 4u, 0x50000002u));
    assert(!AcItemShortcutDeadlineExpired(3.0, 3.0));
    assert(AcItemShortcutDeadlineExpired(3.1, 3.0));
    assert(!AcItemShortcutRetryExhausted(2u));
    assert(AcItemShortcutRetryExhausted(3u));
    assert(AcItemShortcutRetryDelaySeconds(2u) == 0.5);

    FAcItemShortcutPendingPolicyState pending{false, false, 1u};
    pending = AcItemShortcutReducePendingRequest(
        pending, EAcItemShortcutPendingEvent::Published);
    assert(pending.owns_request);
    assert(!pending.reconciling);
    assert(pending.workflow_stage == 1u);

    pending = AcItemShortcutReducePendingRequest(
        pending, EAcItemShortcutPendingEvent::DeadlineExpired);
    assert(pending.owns_request);
    assert(pending.reconciling);
    assert(pending.workflow_stage == 1u);

    // A deadline never proves that the bridge cannot execute the request.
    pending = AcItemShortcutReducePendingRequest(
        pending, EAcItemShortcutPendingEvent::DeadlineExpired);
    assert(pending.owns_request);
    assert(pending.reconciling);
    assert(pending.workflow_stage == 1u);

    assert(!AcItemShortcutResultMatchesPending(41u, 42u));
    assert(AcItemShortcutResultMatchesPending(41u, 41u));
    pending = AcItemShortcutReducePendingRequest(
        pending, EAcItemShortcutPendingEvent::MatchingTerminalResult);
    assert(!pending.owns_request);
    assert(!pending.reconciling);
    assert(pending.workflow_stage == 1u);

    // A context epoch change is the other event that proves the old request
    // can no longer execute in the current bridge/player context.
    for (uint32_t move_stage = 1u; move_stage <= 7u; ++move_stage) {
        pending = {false, false, static_cast<uint8_t>(move_stage)};
        pending = AcItemShortcutReducePendingRequest(
            pending, EAcItemShortcutPendingEvent::Published);
        pending = AcItemShortcutReducePendingRequest(
            pending, EAcItemShortcutPendingEvent::DeadlineExpired);
        assert(pending.owns_request);
        assert(pending.reconciling);
        assert(pending.workflow_stage == move_stage);
        pending = AcItemShortcutReducePendingRequest(
            pending, EAcItemShortcutPendingEvent::ContextEpochChanged);
        assert(!pending.owns_request);
        assert(!pending.reconciling);
        assert(pending.workflow_stage == 0u);
    }

    const AcItemShortcutSnapshot baseline = BaseSnapshot();

    AcItemShortcutSnapshot cooldown = baseline;
    cooldown.slots[1].flags |= AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE;
    cooldown.slots[1].cooldown_duration = 30.0f;
    cooldown.slots[1].cooldown_remaining = 12.5f;
    assert(!AcBridge_ItemShortcutIdentityChanged(cooldown, baseline));

    cooldown.slots[1].cooldown_remaining = 12.0f;
    assert(!AcBridge_ItemShortcutIdentityChanged(cooldown, baseline));

    AcItemShortcutSnapshot ghosted = baseline;
    ghosted.slots[1].flags =
        AC_ITEM_SHORTCUT_FLAG_OCCUPIED |
        AC_ITEM_SHORTCUT_FLAG_CLIENT_GHOSTED;
    assert(!AcBridge_ItemShortcutIdentityChanged(ghosted, baseline));

    AcItemShortcutSnapshot replaced = baseline;
    replaced.slots[1].object_iid = 0x80000002u;
    assert(AcBridge_ItemShortcutIdentityChanged(replaced, baseline));

    AcItemShortcutSnapshot spell = baseline;
    spell.slots[1].kind = AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL;
    spell.slots[1].object_iid = 0u;
    spell.slots[1].spell_id = 1234u;
    assert(AcBridge_ItemShortcutIdentityChanged(spell, baseline));

    AcItemShortcutSnapshot relog = baseline;
    ++relog.player_epoch;
    assert(AcBridge_ItemShortcutIdentityChanged(relog, baseline));

    // v135 (#2679): a cooldown-list record names an item group only in the
    // 0x18000 namespace, the inverse of the shortcut's enchant id.
    assert(AcBridge_ItemCooldownIdForEnchant(
        AcBridge_ItemShortcutCooldownEnchantId(221u)) == 221u);
    assert(AcBridge_ItemCooldownIdForEnchant(0x18000u | 0x7FFFu) == 0x7FFFu);
    assert(AcBridge_ItemCooldownIdForEnchant(0x10000u | 221u) == 0u);
    assert(AcBridge_ItemCooldownIdForEnchant(221u) == 0u);
    assert(AcBridge_ItemCooldownIdForEnchant(0x28000u | 221u) == 0u);
    {
        AcItemCooldowns list{};
        assert(AcBridge_AddItemCooldown(&list, 221u, 120.0f, 30.0f));
        // A second record of the same group keeps the one with more time left.
        assert(AcBridge_AddItemCooldown(&list, 221u, 120.0f, 90.0f));
        assert(AcBridge_AddItemCooldown(&list, 221u, 120.0f, 10.0f));
        assert(list.count == 1u);
        assert(list.cooldowns[0].remaining == 90.0f);
        // Not a running item cooldown: nothing recorded.
        assert(!AcBridge_AddItemCooldown(&list, 0u, 120.0f, 30.0f));
        assert(!AcBridge_AddItemCooldown(&list, 0x8000u, 120.0f, 30.0f));
        assert(!AcBridge_AddItemCooldown(&list, 5u, 0.0f, 0.0f));
        assert(!AcBridge_AddItemCooldown(&list, 5u, 10.0f, 11.0f));
        assert(list.count == 1u);
        for (uint32_t id = 1000u; list.count < AC_ITEM_COOLDOWN_MAX; ++id) {
            assert(AcBridge_AddItemCooldown(&list, id, 5.0f, 1.0f));
        }
        assert((list.flags & AC_ITEM_COOLDOWNS_TRUNCATED) == 0u);
        assert(!AcBridge_AddItemCooldown(&list, 7u, 5.0f, 1.0f));
        assert((list.flags & AC_ITEM_COOLDOWNS_TRUNCATED) != 0u);
        assert(list.count == AC_ITEM_COOLDOWN_MAX);
    }

    return 0;
}
