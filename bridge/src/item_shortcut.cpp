// item_shortcut.cpp -- ADR 0017 P8 client-authored shortcut capture and edits.

#include <windows.h>
#include "client_module.h"
#include <float.h>
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "item_shortcut.h"
#include "diag_log.h"

namespace {
    const uintptr_t PLAYER_SYSTEM_RVA = 0x47119Cu;
    const uintptr_t OBJECT_MAINT_RVA = 0x442ADCu;
    const uintptr_t UI_MANAGER_RVA = 0x43E03Cu;
    const uintptr_t CLIENT_TIME_RVA = 0x4379A8u;

    const uintptr_t PLAYER_SHORTCUT_MANAGER = 0x38u;
    const uintptr_t SHORTCUT_SLOTS = 0x04u;
    const uintptr_t SHORTCUT_INDEX = 0x04u;
    const uintptr_t SHORTCUT_OBJECT_IID = 0x08u;
    const uintptr_t SHORTCUT_SPELL_ID = 0x0Cu;

    const uintptr_t UI_MANAGER_ELEMENTS = 0x14u;
    const uintptr_t SMART_DATA = 0x00u;
    const uintptr_t SMART_NUM = 0x08u;
    const uintptr_t TOOLBAR_VTABLE_RVA = 0x3B5650u;
    const uint32_t MAX_UI_ELEMENTS = 65536u;

    const uintptr_t CREATE_SHORTCUT_TO_ITEM_RVA = 0x0BE750u;
    const uintptr_t REMOVE_SHORTCUT_RVA = 0x0BE180u;

    const uintptr_t OBJECT_WEENIE_TABLE = 180u;
    const uintptr_t HASH_MASK = 0x04u;
    const uintptr_t HASH_SHIFT = 0x08u;
    const uintptr_t HASH_BUCKETS = 0x0Cu;
    const uintptr_t HASH_NODE_NEXT = 0x04u;
    const uintptr_t HASH_NODE_IID = 0x08u;
    const uint32_t MAX_BUCKET_CHAIN = 4096u;

    const uintptr_t WEENIE_GHOSTED = 0x80u;
    const uintptr_t WEENIE_QUALITIES = 0x14Cu;
    const uintptr_t WEENIE_COOLDOWN_ID = 0x134u;
    const uintptr_t WEENIE_COOLDOWN_DURATION = 0x138u;
    const uintptr_t QUALITIES_ENCHANTS = 0x70u;
    const uintptr_t ENCHANT_COOLDOWNS = 0x0Cu;
    const uintptr_t LIST_HEAD = 0x04u;
    const uintptr_t LIST_TAIL = 0x08u;
    const uintptr_t LIST_COUNT = 0x0Cu;
    const uintptr_t ENCHANT_ID = 0x04u;
    const uintptr_t ENCHANT_START = 0x18u;
    const uintptr_t ENCHANT_DURATION = 0x20u;
    const uintptr_t ENCHANT_NODE_NEXT = 0x50u;

    typedef void (__thiscall *CreateShortcutToItemFn)(
        void* toolbar, uint32_t iid, uint32_t slot,
        bool allow_move, bool silent);
    typedef uint32_t (__thiscall *RemoveShortcutFn)(
        void* toolbar, uint32_t slot, bool persist);

    AcBridgeShared* g_shared = nullptr;
    HANDLE g_input_mutex = nullptr;
    AcItemShortcutSnapshot g_scratch{};
    AcItemShortcutSnapshot g_last{};
    // v135 (#2679): the player's running item cooldowns, gathered with the shortcuts.
    AcItemCooldowns g_cooldown_scratch{};
    AcItemCooldowns g_cooldown_last{};
    bool g_cooldowns_published = false;
    bool g_ever_published = false;
    uint64_t g_generation = 0u;

    bool IsReadableRange(uintptr_t address, size_t bytes) {
        if (!address || !bytes || address + bytes < address) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(
                reinterpret_cast<const void*>(address), &mbi, sizeof(mbi))) {
            return false;
        }
        if (mbi.State != MEM_COMMIT ||
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
            return false;
        }
        const uintptr_t end =
            reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        return address + bytes <= end;
    }

    uint64_t Join64(uint32_t lo, uint32_t hi) {
        return static_cast<uint64_t>(lo) |
            (static_cast<uint64_t>(hi) << 32);
    }

    void Split64(uint64_t value, uint32_t* lo, uint32_t* hi) {
        *lo = static_cast<uint32_t>(value);
        *hi = static_cast<uint32_t>(value >> 32);
    }

    bool LockInput() {
        if (!g_input_mutex) return false;
        const DWORD wait = WaitForSingleObject(g_input_mutex, 0);
        return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    }

    void UnlockInput() {
        if (g_input_mutex) ReleaseMutex(g_input_mutex);
    }

    uintptr_t WeenieFor(uintptr_t object_maint, uint32_t iid) {
        if (!object_maint || !iid) return 0u;
        const uintptr_t table = object_maint + OBJECT_WEENIE_TABLE;
        if (!IsReadableRange(table, HASH_BUCKETS + sizeof(uintptr_t))) return 0u;
        const uint32_t mask = *reinterpret_cast<uint32_t*>(table + HASH_MASK);
        const uint32_t shift =
            *reinterpret_cast<uint32_t*>(table + HASH_SHIFT) & 31u;
        const uintptr_t buckets =
            *reinterpret_cast<uintptr_t*>(table + HASH_BUCKETS);
        if (!buckets || mask == 0u || mask >= 65536u ||
            ((mask + 1u) & mask) != 0u ||
            !IsReadableRange(
                buckets, static_cast<size_t>(mask + 1u) * sizeof(uintptr_t))) {
            return 0u;
        }
        const uint32_t bucket = ((iid >> shift) ^ iid) & mask;
        uintptr_t node =
            *reinterpret_cast<uintptr_t*>(
                buckets + bucket * sizeof(uintptr_t));
        for (uint32_t guard = 0u;
             node && guard < MAX_BUCKET_CHAIN; ++guard) {
            if (!IsReadableRange(node, HASH_NODE_IID + sizeof(uint32_t))) {
                return 0u;
            }
            if (*reinterpret_cast<uint32_t*>(node + HASH_NODE_IID) == iid) {
                return node;
            }
            node = *reinterpret_cast<uintptr_t*>(node + HASH_NODE_NEXT);
        }
        return 0u;
    }

    // Walks the player's cooldown list once: each running item group goes on cooldowns
    // (v135) and on every shortcut slot of that group.
    bool ApplyCooldowns(
            uintptr_t base, uintptr_t player_weenie,
            AcItemShortcutSnapshot* snapshot, AcItemCooldowns* cooldowns) {
        if (!player_weenie ||
            !IsReadableRange(
                player_weenie, WEENIE_QUALITIES + sizeof(uintptr_t))) {
            return false;
        }
        const uintptr_t qualities =
            *reinterpret_cast<uintptr_t*>(
                player_weenie + WEENIE_QUALITIES);
        if (!qualities ||
            !IsReadableRange(
                qualities, QUALITIES_ENCHANTS + sizeof(uintptr_t))) {
            return false;
        }
        const uintptr_t registry =
            *reinterpret_cast<uintptr_t*>(
                qualities + QUALITIES_ENCHANTS);
        if (!registry) return true;
        if (!IsReadableRange(
                registry, ENCHANT_COOLDOWNS + sizeof(uintptr_t))) {
            return false;
        }
        const uintptr_t list =
            *reinterpret_cast<uintptr_t*>(registry + ENCHANT_COOLDOWNS);
        if (!list) return true;
        if (!IsReadableRange(list, LIST_COUNT + sizeof(uint32_t))) return false;

        const uint32_t count =
            *reinterpret_cast<uint32_t*>(list + LIST_COUNT);
        const uintptr_t tail =
            *reinterpret_cast<uintptr_t*>(list + LIST_TAIL);
        uintptr_t node =
            *reinterpret_cast<uintptr_t*>(list + LIST_HEAD);
        if (count > 4096u || ((count == 0u) != (node == 0u)) ||
            ((count == 0u) != (tail == 0u))) {
            return false;
        }
        const double now = *reinterpret_cast<double*>(base + CLIENT_TIME_RVA);
        if (!_finite(now)) return false;

        uintptr_t last = 0u;
        for (uint32_t i = 0u; i < count; ++i) {
            if (!node ||
                !IsReadableRange(
                    node, ENCHANT_NODE_NEXT + sizeof(uintptr_t))) {
                return false;
            }
            const uint32_t enchant_id =
                *reinterpret_cast<uint32_t*>(node + ENCHANT_ID);
            const double start =
                *reinterpret_cast<double*>(node + ENCHANT_START);
            const double duration =
                *reinterpret_cast<double*>(node + ENCHANT_DURATION);
            if (!_finite(start) || !_finite(duration) ||
                duration < 0.0 || duration > FLT_MAX) {
                return false;
            }
            const double remaining = start + duration - now;
            if (!_finite(remaining)) return false;
            if (remaining > 0.0) {
                const double running =
                    remaining > duration ? duration : remaining;
                AcBridge_AddItemCooldown(
                    cooldowns, AcBridge_ItemCooldownIdForEnchant(enchant_id),
                    static_cast<float>(duration),
                    static_cast<float>(running));
                for (uint32_t slot_index = 0u;
                     slot_index < AC_ITEM_SHORTCUT_SLOT_COUNT; ++slot_index) {
                    AcItemShortcutSlot& slot =
                        snapshot->slots[slot_index];
                    if (slot.kind != AC_ITEM_SHORTCUT_ITEM ||
                        slot.cooldown_id == 0u ||
                        slot.cooldown_id >= 0x8000u) {
                        continue;
                    }
                    if (AcBridge_ItemShortcutCooldownEnchantId(
                            slot.cooldown_id) != enchant_id) {
                        continue;
                    }
                    const double clamped =
                        remaining > duration ? duration : remaining;
                    slot.cooldown_duration =
                        static_cast<float>(duration);
                    slot.cooldown_remaining =
                        static_cast<float>(clamped);
                    slot.flags |=
                        AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE;
                }
            }
            last = node;
            node =
                *reinterpret_cast<uintptr_t*>(node + ENCHANT_NODE_NEXT);
        }
        return !node && last == tail;
    }

    int Gather(
            AcBridgeShared* shared, uint32_t player_iid,
            AcItemShortcutSnapshot* out, AcItemCooldowns* cooldowns) {
        HMODULE module = AcClientModule();
        if (!module || !player_iid) return 0;
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        __try {
            const uintptr_t player_system =
                *reinterpret_cast<uintptr_t*>(base + PLAYER_SYSTEM_RVA);
            const uintptr_t object_maint =
                *reinterpret_cast<uintptr_t*>(base + OBJECT_MAINT_RVA);
            if (!player_system || !object_maint ||
                !IsReadableRange(
                    player_system,
                    PLAYER_SHORTCUT_MANAGER + sizeof(uintptr_t))) {
                return -1;
            }
            const uintptr_t manager =
                *reinterpret_cast<uintptr_t*>(
                    player_system + PLAYER_SHORTCUT_MANAGER);
            AcBridge_InitializeEmptyItemShortcutSnapshot(
                out,
                shared->inventory_extension.header.bridge_epoch,
                shared->inventory_extension.inventory.header.player_epoch,
                player_iid);

            // Retail allocates the shortcut manager lazily. A clean profile with no
            // shortcut assignments legitimately has no manager yet; publish that as a
            // complete all-empty snapshot so the normal first assignment can call the
            // toolbar's CreateShortcutToItem path, which allocates and persists it.
            if (!manager) {
                // No shortcuts, but items in the pack may still be cooling down (v135).
                if (ApplyCooldowns(
                        base, WeenieFor(object_maint, player_iid), out,
                        cooldowns)) {
                    cooldowns->flags |= AC_ITEM_COOLDOWNS_VALID;
                }
                return 1;
            }
            if (!IsReadableRange(
                    manager,
                    SHORTCUT_SLOTS +
                        AC_ITEM_SHORTCUT_SLOT_COUNT * sizeof(uintptr_t))) {
                return -1;
            }

            for (uint32_t i = 0u;
                 i < AC_ITEM_SHORTCUT_SLOT_COUNT; ++i) {
                AcItemShortcutSlot& slot = out->slots[i];
                slot.index = i;
                const uintptr_t shortcut =
                    *reinterpret_cast<uintptr_t*>(
                        manager + SHORTCUT_SLOTS + i * sizeof(uintptr_t));
                if (!shortcut) continue;
                if (!IsReadableRange(
                        shortcut, SHORTCUT_SPELL_ID + sizeof(uint32_t))) {
                    return -1;
                }
                if (*reinterpret_cast<uint32_t*>(
                        shortcut + SHORTCUT_INDEX) != i) {
                    return -1;
                }
                slot.object_iid =
                    *reinterpret_cast<uint32_t*>(
                        shortcut + SHORTCUT_OBJECT_IID);
                slot.spell_id =
                    *reinterpret_cast<uint32_t*>(
                        shortcut + SHORTCUT_SPELL_ID);
                slot.flags = AC_ITEM_SHORTCUT_FLAG_OCCUPIED;
                ++out->occupied_count;

                // v132 (#2585): slot 0 is retail's first shortcut (key 1), an
                // ordinary slot like the other 17 -- not an inventory alias.
                slot.kind = AcBridge_ItemShortcutKindFor(slot.spell_id);
                if (slot.kind != AC_ITEM_SHORTCUT_ITEM) continue;
                const uintptr_t weenie =
                    WeenieFor(object_maint, slot.object_iid);
                if (!weenie ||
                    !IsReadableRange(
                        weenie,
                        WEENIE_COOLDOWN_DURATION + sizeof(double))) {
                    continue;
                }
                if (*reinterpret_cast<uint8_t*>(
                        weenie + WEENIE_GHOSTED)) {
                    slot.flags |=
                        AC_ITEM_SHORTCUT_FLAG_CLIENT_GHOSTED;
                } else {
                    slot.flags |= AC_ITEM_SHORTCUT_FLAG_AVAILABLE;
                }
                slot.cooldown_id =
                    *reinterpret_cast<uint32_t*>(
                        weenie + WEENIE_COOLDOWN_ID);
            }
            const uintptr_t player_weenie =
                WeenieFor(object_maint, player_iid);
            if (!ApplyCooldowns(base, player_weenie, out, cooldowns)) {
                return -1;
            }
            cooldowns->flags |= AC_ITEM_COOLDOWNS_VALID;
            return 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1;
        }
    }

    void Publish(
            AcBridgeShared* shared, AcItemShortcutSnapshot* value) {
        value->generation_lo = 0u;
        value->generation_hi = 0u;
          value->observed_frame_lo = 0u;
          value->observed_frame_hi = 0u;
          if (g_ever_published &&
            memcmp(
                reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
                reinterpret_cast<const uint8_t*>(&g_last) + sizeof(uint32_t),
                  sizeof(*value) - sizeof(uint32_t)) == 0) {
              return;
          }
          if (!g_ever_published ||
              AcBridge_ItemShortcutIdentityChanged(*value, g_last)) {
              ++g_generation;
              if (!g_generation) ++g_generation;
          }
        Split64(
            g_generation,
            &value->generation_lo, &value->generation_hi);
        const uint32_t active = shared->control.active_index & 1u;
        const uint64_t frame =
            shared->buffers[active].header.frame_index;
        Split64(
            frame,
            &value->observed_frame_lo, &value->observed_frame_hi);

        AcItemShortcutSnapshot& destination =
            shared->item_shortcut_extension.snapshot;
        const uint32_t sequence = destination.seq;
        AcBridge_ItemShortcutSnapshotBegin(&destination);
        memcpy(
            reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_ItemShortcutSnapshotEnd(&destination);

        value->generation_lo = 0u;
        value->generation_hi = 0u;
        value->observed_frame_lo = 0u;
        value->observed_frame_hi = 0u;
        g_last = *value;
        g_ever_published = true;
    }

    // v135 (#2679): the item cooldowns under their own seqlock, only when they changed.
    void PublishItemCooldowns(
            AcBridgeShared* shared, const AcItemCooldowns* value) {
        if (g_cooldowns_published &&
            memcmp(
                reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
                reinterpret_cast<const uint8_t*>(&g_cooldown_last) +
                    sizeof(uint32_t),
                sizeof(*value) - sizeof(uint32_t)) == 0) {
            return;
        }
        AcItemCooldowns* out = &shared->item_cooldowns;
        _InterlockedIncrement(reinterpret_cast<long volatile*>(&out->seq));
        _ReadWriteBarrier();
        memcpy(
            reinterpret_cast<uint8_t*>(out) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        _ReadWriteBarrier();
        _InterlockedIncrement(reinterpret_cast<long volatile*>(&out->seq));
        g_cooldown_last = *value;
        g_cooldowns_published = true;
    }

    uintptr_t FindToolbar(uintptr_t base) {
        __try {
            const uintptr_t manager =
                *reinterpret_cast<uintptr_t*>(base + UI_MANAGER_RVA);
            if (!manager ||
                !IsReadableRange(
                    manager, UI_MANAGER_ELEMENTS + 12u)) {
                return 0u;
            }
            const uintptr_t elements = manager + UI_MANAGER_ELEMENTS;
            const uintptr_t data =
                *reinterpret_cast<uintptr_t*>(elements + SMART_DATA);
            const uint32_t count =
                *reinterpret_cast<uint32_t*>(elements + SMART_NUM);
            if (!data || count > MAX_UI_ELEMENTS ||
                !IsReadableRange(
                    data, static_cast<size_t>(count) * sizeof(uintptr_t))) {
                return 0u;
            }
            uintptr_t found = 0u;
            for (uint32_t i = 0u; i < count; ++i) {
                const uintptr_t element =
                    *reinterpret_cast<uintptr_t*>(
                        data + i * sizeof(uintptr_t));
                if (!element ||
                    !IsReadableRange(element, sizeof(uintptr_t))) {
                    continue;
                }
                if (*reinterpret_cast<uintptr_t*>(element) !=
                    base + TOOLBAR_VTABLE_RVA) {
                    continue;
                }
                if (found) return 0u;
                found = element;
            }
            return found;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0u;
        }
    }

      bool TrySlotObjectIid(uint32_t slot_index, uint32_t* out_iid) {
          if (!out_iid) return false;
          HMODULE module = AcClientModule();
          if (!module || slot_index >= AC_ITEM_SHORTCUT_SLOT_COUNT) return false;
          const uintptr_t base = reinterpret_cast<uintptr_t>(module);
          __try {
              const uintptr_t player_system =
                  *reinterpret_cast<uintptr_t*>(base + PLAYER_SYSTEM_RVA);
              if (!player_system ||
                  !IsReadableRange(
                      player_system,
                      PLAYER_SHORTCUT_MANAGER + sizeof(uintptr_t))) {
                  return false;
              }
              const uintptr_t manager =
                  *reinterpret_cast<uintptr_t*>(
                      player_system + PLAYER_SHORTCUT_MANAGER);
              if (!manager ||
                  !IsReadableRange(
                      manager,
                      SHORTCUT_SLOTS +
                          AC_ITEM_SHORTCUT_SLOT_COUNT * sizeof(uintptr_t))) {
                  return false;
              }
              const uintptr_t shortcut =
                  *reinterpret_cast<uintptr_t*>(
                      manager + SHORTCUT_SLOTS +
                      slot_index * sizeof(uintptr_t));
              if (!shortcut) {
                  *out_iid = 0u;
                  return true;
              }
              if (!IsReadableRange(
                      shortcut, SHORTCUT_SPELL_ID + sizeof(uint32_t)) ||
                  *reinterpret_cast<uint32_t*>(
                      shortcut + SHORTCUT_INDEX) != slot_index) {
                  return false;
              }
              *out_iid = *reinterpret_cast<uint32_t*>(
                  shortcut + SHORTCUT_OBJECT_IID);
              return true;
          } __except (EXCEPTION_EXECUTE_HANDLER) {
              return false;
          }
      }

    bool InventoryContains(
            const AcInventorySnapshot& inventory, uint32_t iid) {
        if (!(inventory.header.flags & AC_INVENTORY_SNAPSHOT_VALID) ||
            !(inventory.header.flags & AC_INVENTORY_SNAPSHOT_COMPLETE) ||
            inventory.header.node_count > AC_INVENTORY_MAX_NODES) {
            return false;
        }
        for (uint32_t i = 0u; i < inventory.header.node_count; ++i) {
            if (inventory.nodes[i].iid == iid) return true;
        }
        return false;
    }

    void ClearMailbox(
            AcItemShortcutMailbox* mailbox, uint32_t bridge_epoch) {
        const uint32_t accepted = mailbox->accepted_seq;
        const uint32_t ack = mailbox->terminal_ack_seq;
        memset(mailbox, 0, sizeof(*mailbox));
        mailbox->publish_seq = accepted;
        mailbox->accepted_seq = accepted;
        mailbox->terminal_ack_seq = ack;
        mailbox->schema = AC_ITEM_SHORTCUT_MAILBOX_SCHEMA;
        mailbox->bridge_epoch = bridge_epoch;
    }

    bool ResultSlotAvailable(
            const AcItemShortcutExtension& extension) {
        return extension.result_control.result_publish_seq == 0u ||
            extension.mailbox.terminal_ack_seq ==
                extension.result_control.result_publish_seq;
    }

    void PublishResult(
            AcItemShortcutExtension* extension,
            const AcItemShortcutMailbox& request,
            uint32_t request_seq, uint32_t before_iid,
            uint32_t after_iid, uint32_t terminal_state,
            uint32_t error_code) {
        AcItemShortcutResultControl& control =
            extension->result_control;
        const uint32_t result_seq =
            AcBridge_InventorySeqNext(control.result_publish_seq);
        AcItemShortcutResult next{};
        next.request_seq = request_seq;
        next.request_id_lo = request.request_id_lo;
        next.request_id_hi = request.request_id_hi;
        next.submitted_bridge_epoch = request.bridge_epoch;
        next.submitted_player_epoch = request.player_epoch;
        next.action = request.action;
        next.slot_index = request.slot_index;
        next.object_iid = request.object_iid;
        next.terminal_state = terminal_state;
        next.error_code = error_code;
        next.flags = AC_ITEM_SHORTCUT_RESULT_TERMINAL |
            AC_ITEM_SHORTCUT_RESULT_RECONCILED;
        next.before_object_iid = before_iid;
        next.after_object_iid = after_iid;
        next.observed_generation_lo =
            extension->snapshot.generation_lo;
        next.observed_generation_hi =
            extension->snapshot.generation_hi;

        AcBridge_ItemShortcutResultBegin(&control);
        control.schema = AC_ITEM_SHORTCUT_RESULT_SCHEMA;
        control.byte_size = sizeof(AcItemShortcutResult);
        control.bridge_epoch = extension->snapshot.bridge_epoch;
        control.flags = next.flags;
        extension->result = next;
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(
                &extension->result.published_seq),
            static_cast<long>(result_seq));
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(
                &control.result_publish_seq),
            static_cast<long>(result_seq));
        AcBridge_ItemShortcutResultEnd(&control);

        extension->mailbox.terminal_request_seq = request_seq;
        extension->mailbox.terminal_result_seq = result_seq;
        extension->mailbox.terminal_state = terminal_state;
        extension->mailbox.error_code = error_code;
        extension->mailbox.dispatch_state =
            AC_ITEM_SHORTCUT_DISPATCH_TERMINAL;
    }
}

void AcBridge_ItemShortcutsInitialize(
        AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = nullptr;
    g_input_mutex = input_mutex;
    g_scratch = AcItemShortcutSnapshot{};
    g_last = AcItemShortcutSnapshot{};
    g_ever_published = false;
    g_generation = 0u;
    g_cooldown_scratch = AcItemCooldowns{};
    g_cooldown_last = AcItemCooldowns{};
    g_cooldowns_published = false;
    if (!shared || !input_mutex) return;

    const DWORD wait = WaitForSingleObject(input_mutex, 2000u);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        AcBridge_DiagLog(
                         "item shortcuts disabled: input mutex unavailable");
        g_input_mutex = nullptr;
        return;
    }

    AcItemShortcutExtension& extension =
        shared->item_shortcut_extension;
    const bool current =
        extension.snapshot.schema == AC_ITEM_SHORTCUT_SCHEMA &&
        extension.snapshot.byte_size == sizeof(AcItemShortcutSnapshot);
    uint32_t bridge_epoch =
        current ? extension.snapshot.bridge_epoch + 1u : 1u;
    if (!bridge_epoch) bridge_epoch = 1u;

    const bool retained_terminal =
        current &&
        extension.mailbox.schema ==
            AC_ITEM_SHORTCUT_MAILBOX_SCHEMA &&
        extension.result_control.schema ==
            AC_ITEM_SHORTCUT_RESULT_SCHEMA &&
        extension.mailbox.dispatch_state ==
            AC_ITEM_SHORTCUT_DISPATCH_TERMINAL &&
        extension.mailbox.terminal_result_seq != 0u &&
        extension.mailbox.terminal_result_seq ==
            extension.result_control.result_publish_seq &&
        extension.result.published_seq ==
            extension.result_control.result_publish_seq &&
        extension.mailbox.terminal_ack_seq !=
            extension.result_control.result_publish_seq;

    AcItemShortcutMailbox retained_mailbox{};
    AcItemShortcutResultControl retained_control{};
    AcItemShortcutResult retained_result{};
    if (retained_terminal) {
        retained_mailbox = extension.mailbox;
        retained_control = extension.result_control;
        retained_result = extension.result;
    }
    memset(&extension, 0, sizeof(extension));
    extension.snapshot.schema = AC_ITEM_SHORTCUT_SCHEMA;
    extension.snapshot.byte_size = sizeof(AcItemShortcutSnapshot);
    extension.snapshot.bridge_epoch = bridge_epoch;
    extension.mailbox.schema = AC_ITEM_SHORTCUT_MAILBOX_SCHEMA;
    extension.mailbox.bridge_epoch = bridge_epoch;
    extension.result_control.schema =
        AC_ITEM_SHORTCUT_RESULT_SCHEMA;
    extension.result_control.byte_size =
        sizeof(AcItemShortcutResult);
    extension.result_control.bridge_epoch = bridge_epoch;
    if (retained_terminal) {
        extension.mailbox = retained_mailbox;
        extension.result_control = retained_control;
        extension.result = retained_result;
    }
    g_shared = shared;
    ReleaseMutex(input_mutex);
}

void AcBridge_ItemShortcutsShutdown() {
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_UpdateItemShortcuts(
        AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared) return;
    memset(&g_scratch, 0, sizeof(g_scratch));
    memset(&g_cooldown_scratch, 0, sizeof(g_cooldown_scratch));
    g_cooldown_scratch.player_iid = player_iid;
    const int gathered =
        Gather(shared, player_iid, &g_scratch, &g_cooldown_scratch);
    if (gathered < 0) return;
    // A full registry read publishes; no player (0) publishes an invalid, empty list, so a
    // reader stops showing the last cooldowns. A failed read (the no-manager path's) keeps
    // the last list rather than clearing every tile on a transient fault.
    if (gathered == 0 ||
        (g_cooldown_scratch.flags & AC_ITEM_COOLDOWNS_VALID) != 0u) {
        PublishItemCooldowns(shared, &g_cooldown_scratch);
    }
    if (gathered == 0) {
        g_scratch.schema = AC_ITEM_SHORTCUT_SCHEMA;
        g_scratch.byte_size = sizeof(AcItemShortcutSnapshot);
        g_scratch.bridge_epoch =
            shared->item_shortcut_extension.snapshot.bridge_epoch;
    }
    Publish(shared, &g_scratch);
}

void AcBridge_TickItemShortcutOperations(
        AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared || !player_iid) return;
    AcItemShortcutExtension& extension =
        shared->item_shortcut_extension;
    if (!LockInput()) return;

    if (extension.mailbox.terminal_result_seq != 0u &&
        extension.mailbox.terminal_ack_seq ==
            extension.mailbox.terminal_result_seq) {
        ClearMailbox(
            &extension.mailbox, extension.snapshot.bridge_epoch);
    }
    if (!ResultSlotAvailable(extension) ||
        extension.mailbox.dispatch_state !=
            AC_ITEM_SHORTCUT_DISPATCH_NONE ||
        extension.mailbox.publish_seq !=
            AcBridge_InventorySeqNext(
                extension.mailbox.accepted_seq)) {
        UnlockInput();
        return;
    }

    const AcItemShortcutMailbox request = extension.mailbox;
    const uint32_t request_seq = request.publish_seq;
    extension.mailbox.accepted_seq = request_seq;
    extension.mailbox.dispatch_state =
        AC_ITEM_SHORTCUT_DISPATCH_ACCEPTED;

    uint32_t terminal_state =
        AC_ITEM_SHORTCUT_TERMINAL_REJECTED;
    uint32_t error_code =
        AC_ITEM_SHORTCUT_ERROR_INVALID_REQUEST;
    const uint32_t before_iid =
        request.slot_index < AC_ITEM_SHORTCUT_SLOT_COUNT
            ? extension.snapshot.slots[
                  request.slot_index].object_iid
            : 0u;
    uint32_t after_iid = before_iid;

    const uint64_t expected_generation =
        Join64(
            request.expected_generation_lo,
            request.expected_generation_hi);
    const uint64_t observed_generation =
        Join64(
            extension.snapshot.generation_lo,
            extension.snapshot.generation_hi);
    if (request.schema != AC_ITEM_SHORTCUT_MAILBOX_SCHEMA ||
        request.bridge_epoch != extension.snapshot.bridge_epoch ||
        request.player_epoch != extension.snapshot.player_epoch) {
        error_code = AC_ITEM_SHORTCUT_ERROR_STALE_EPOCH;
    } else if (expected_generation != observed_generation) {
        error_code = AC_ITEM_SHORTCUT_ERROR_STALE_GENERATION;
    } else if (!AcBridge_ItemShortcutEditTargetValid(
                   extension.snapshot, request.slot_index,
                   request.action)) {
        error_code = AC_ITEM_SHORTCUT_ERROR_INVALID_REQUEST;
      } else if (request.action == AC_ITEM_SHORTCUT_ACTION_ASSIGN &&
               (request.object_iid == 0u ||
                !InventoryContains(
                    shared->inventory_extension.inventory,
                    request.object_iid))) {
        error_code = AC_ITEM_SHORTCUT_ERROR_SOURCE_NOT_FOUND;
    } else {
        HMODULE module = AcClientModule();
        const uintptr_t base =
            reinterpret_cast<uintptr_t>(module);
        const uintptr_t toolbar =
            module ? FindToolbar(base) : 0u;
        if (!toolbar) {
            terminal_state =
                AC_ITEM_SHORTCUT_TERMINAL_UNAVAILABLE;
            error_code =
                AC_ITEM_SHORTCUT_ERROR_NATIVE_NOT_READY;
        } else {
            bool exception = false;
            __try {
                if (request.action ==
                    AC_ITEM_SHORTCUT_ACTION_ASSIGN) {
                    CreateShortcutToItemFn create =
                        reinterpret_cast<CreateShortcutToItemFn>(
                            base + CREATE_SHORTCUT_TO_ITEM_RVA);
                    create(
                        reinterpret_cast<void*>(toolbar),
                        request.object_iid, request.slot_index,
                        true, false);
                } else {
                    RemoveShortcutFn remove =
                        reinterpret_cast<RemoveShortcutFn>(
                            base + REMOVE_SHORTCUT_RVA);
                    remove(
                        reinterpret_cast<void*>(toolbar),
                        request.slot_index, true);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                exception = true;
            }
              uint32_t observed_iid = 0u;
              const bool after_readable =
                  TrySlotObjectIid(
                      request.slot_index, &observed_iid);
              if (after_readable) after_iid = observed_iid;
              const bool reconciled =
                  after_readable &&
                  (request.action == AC_ITEM_SHORTCUT_ACTION_ASSIGN
                      ? after_iid == request.object_iid
                      : after_iid == 0u);
            if (exception) {
                terminal_state =
                    AC_ITEM_SHORTCUT_TERMINAL_INDETERMINATE;
                error_code =
                    AC_ITEM_SHORTCUT_ERROR_NATIVE_EXCEPTION;
            } else if (reconciled) {
                terminal_state =
                    AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED;
                error_code = AC_ITEM_SHORTCUT_ERROR_NONE;
            } else {
                error_code =
                    AC_ITEM_SHORTCUT_ERROR_NATIVE_REJECTED;
            }
        }
    }

    PublishResult(
        &extension, request, request_seq,
        before_iid, after_iid, terminal_state, error_code);
    UnlockInput();
}
