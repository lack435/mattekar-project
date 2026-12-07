// inventory_operation_dispatch.cpp -- dispatching one validated inventory request to the client's native
// attempt functions (move, wield, merge, split, give, drop, use).
// Split from inventory_operation.cpp; the client layout, operation records and
// cross-unit entry points it uses are in inventory_operation_internal.h.

#include <windows.h>
#include "external_container_capture.h"
#include "vendor_capture.h"
#include "ui_events_hook.h"
#include <string.h>
#include "inventory_operation_internal.h"
#include "input_apply.h"

namespace InventoryOperationPrivate {
    // Read the source stack as its weenie holds it right now (empty if absent or the read faults).
    AcInventoryWorldStack ReadWorldStack(uintptr_t base, uint32_t iid) {
        AcInventoryWorldStack stack{};
        __try {
            const uintptr_t weenie = reinterpret_cast<uintptr_t>(
                reinterpret_cast<GetWeenieFn>(base + GET_WEENIE_RVA)(iid));
            if (!weenie) return stack;
            stack.wcid = *reinterpret_cast<const uint32_t*>(weenie + WEENIE_WCID_OFFSET);
            stack.container_iid = *reinterpret_cast<const uint32_t*>(weenie + WEENIE_CONTAINER_OFFSET);
            stack.wielder_iid = *reinterpret_cast<const uint32_t*>(weenie + WEENIE_WIELDER_OFFSET);
            stack.stack_size = *reinterpret_cast<const uint32_t*>(weenie + WEENIE_STACK_SIZE_OFFSET);
            stack.max_stack_size =
                *reinterpret_cast<const uint32_t*>(weenie + WEENIE_MAX_STACK_SIZE_OFFSET);
            stack.item_type = *reinterpret_cast<const uint32_t*>(weenie + WEENIE_ITEM_TYPE_OFFSET);
            stack.items_capacity =
                *reinterpret_cast<const uint32_t*>(weenie + WEENIE_ITEMS_CAPACITY_OFFSET);
            stack.bitfield = *reinterpret_cast<const uint32_t*>(weenie + WEENIE_BITFIELD_OFFSET);
            stack.iid = iid;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            stack = AcInventoryWorldStack{};
        }
        return stack;
    }

    // PlaceInBackpack moving the whole stack (#2322). Retail's own selection leaves the split globals
    // at the selected stack's count; a Take or a Stow does not select its source, so the globals hold
    // whatever was selected last (1 with nothing selected), and the auto-merge then picked any
    // same-kind stack with room for that, then merged as much as fitted. The previous values come
    // back after the call, which reads them synchronously, so the toolbar's slider is untouched.
    bool PlaceWholeStackInBackpack(uintptr_t base, const void* source, uint32_t iid, bool automatic) {
        void* playerSystem = *reinterpret_cast<void**>(base + PLAYER_SYSTEM_RVA);
        if (!playerSystem) return false;
        volatile uint32_t* quantity = reinterpret_cast<volatile uint32_t*>(base + SPLIT_QUANTITY_RVA);
        volatile uint32_t* stack = reinterpret_cast<volatile uint32_t*>(base + SPLIT_STACK_RVA);
        const uint32_t savedQuantity = *quantity;
        const uint32_t savedStack = *stack;
        const uint32_t whole = AcInventoryOperationWholeStackQuantity(*reinterpret_cast<const uint32_t*>(
            static_cast<const uint8_t*>(source) + WEENIE_STACK_SIZE_OFFSET));
        *quantity = whole;
        *stack = whole;
        bool placed = false;
        // The dispatch's own handler reports a fault in the call; the old values come back either way.
        __try {
            placed = reinterpret_cast<PlaceInBackpackFn>(base + PLACE_IN_BACKPACK_RVA)(
                playerSystem, iid, automatic);
        } __finally {
            *quantity = savedQuantity;
            *stack = savedStack;
        }
        return placed;
    }

    bool ReadNativeReady(uintptr_t base) {
        __try {
            return reinterpret_cast<IsInventoryReadyFn>(base + IS_READY_RVA)(1) != 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool DispatchRequest(uintptr_t base, const AcInventoryExtension& ext,
                         const AcInventoryOperationMailbox& mailbox,
                         uint32_t* outError) {
        *outError = AC_INVENTORY_ERROR_NONE;
        if (mailbox.action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL)
            return AcBridge_CloseExternalContainer(mailbox.source_iid);
        if (mailbox.action == AC_INVENTORY_ACTION_VENDOR_COMMIT) {
            *outError = AcBridge_DispatchVendorTransaction(
                mailbox.source_iid, mailbox.vendor_currency_wcid,
                (mailbox.flags & AC_INVENTORY_REQUEST_VENDOR_BUY) != 0u,
                mailbox.vendor_lines, mailbox.vendor_line_count, mailbox.vendor_total);
            return *outError == AC_INVENTORY_ERROR_NONE;
        }
        if (mailbox.action == AC_INVENTORY_ACTION_VENDOR_CLOSE) {
            *outError = AcBridge_CloseVendorSession(
                mailbox.source_iid, mailbox.vendor_session_generation);
            return *outError == AC_INVENTORY_ERROR_NONE;
        }
        void* source = reinterpret_cast<GetWeenieFn>(base + GET_WEENIE_RVA)(mailbox.source_iid);
        if (!source) return false;
        switch (mailbox.action) {
        case AC_INVENTORY_ACTION_USE:
            reinterpret_cast<UseObjectFn>(base + USE_OBJECT_RVA)(mailbox.source_iid, 0u, 0u);
            return true;
        case AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET: {
            if (!g_targetedUsageConfirmationTarget || !g_craftConfirmationNoticeTarget) {
                *outError = AC_INVENTORY_ERROR_CONFIRMATION_UNAVAILABLE;
                return false;
            }
              void* target = reinterpret_cast<GetWeenieFn>(base + GET_WEENIE_RVA)(
                  mailbox.target_iid);
              void* ui = reinterpret_cast<GetUiSystemFn>(base + GET_UI_SYSTEM_RVA)();
              if (!target || !ui) return false;
              // Ask the same client-owned predicate TargetAcquired will run before
              // entering target mode. A false result is a proved local rejection,
              // not an ambiguous operation that should wait for the ordinary timeout.
              // F6b: this pre-check and the target-mode entry below replay steps the
              // player already took in Mattekar's own target mode, and each prints a
              // line ("Using the X on Y", "Choose a target for the X"); only
              // TargetAcquired's own line is the game's answer to this pick.
              AcBridge_BeginQuietSystemText();
              bool compatible = false;
              __try {
                  compatible = reinterpret_cast<TargetCompatibleFn>(
                      base + TARGET_COMPATIBLE_RVA)(mailbox.target_iid,
                          mailbox.source_iid, 0u, 1u);
                  if (compatible) {
                      reinterpret_cast<UiUseObjectFn>(base + UI_USE_OBJECT_RVA)(
                          ui, mailbox.source_iid);
                  }
              } __finally {
                  AcBridge_EndQuietSystemText();
              }
              if (!compatible) {
                  *outError = AC_INVENTORY_ERROR_NATIVE_REJECTED;
                  return false;
              }
            __try {
                reinterpret_cast<TargetAcquiredFn>(base + TARGET_ACQUIRED_RVA)(
                    mailbox.target_iid);
            } __finally {
                // The retail local-warning callback normally leaves targeted-use
                // mode. We suppress that hidden dialog, so complete the same
                // cleanup explicitly even if the target path raises.
                BestEffortClearTargetMode(base, ui);
            }
            return true;
        }
        case AC_INVENTORY_ACTION_EQUIP_EXACT:
            reinterpret_cast<AttemptWieldFn>(base + ATTEMPT_WIELD_RVA)(
                source, mailbox.ordinal_or_wield_location);
            return true;
        case AC_INVENTORY_ACTION_EQUIP_AUTOMATIC: {
            const AcInventoryNode* node = AcInventoryOperationFindNode(
                ext.inventory, mailbox.source_iid);
            if (!node || !node->valid_wield_locations) return false;
            reinterpret_cast<AttemptWieldFn>(base + ATTEMPT_WIELD_RVA)(
                source, node->valid_wield_locations);
            return true;
        }
        case AC_INVENTORY_ACTION_EQUIP_SLOT: {
            // gmPaperDollUI::AcceptDragObject (0x4A3E80): a wear slot goes through AutoWear, which
            // refuses an overlapping piece and names it; any other slot through AutoWield(id, side,
            // 0, unblock=1, 0, 0), which moves an occupied slot's item to the main pack and wields
            // this one once the server confirms that move (RecvNotice_ServerSaysMoveItem retries).
            void* playerSystem = *reinterpret_cast<void**>(base + PLAYER_SYSTEM_RVA);
            if (!playerSystem) return false;
            const uint32_t slot = mailbox.ordinal_or_wield_location;
            if (AcInventoryOperationEquipSlotWears(slot)) {
                int alreadyWorn = 0;
                return reinterpret_cast<AutoWearFn>(base + AUTO_WEAR_RVA)(
                    playerSystem, mailbox.source_iid, &alreadyWorn, 0);
            }
            return reinterpret_cast<AutoWieldFn>(base + AUTO_WIELD_RVA)(
                playerSystem, mailbox.source_iid, AcInventoryOperationEquipSlotSide(slot),
                0, 1, 0, 0);
        }
        case AC_INVENTORY_ACTION_STOW:
            return PlaceWholeStackInBackpack(base, source, mailbox.source_iid, true);
        case AC_INVENTORY_ACTION_PLACE_HOOK_EXACT: {
            void* hook = reinterpret_cast<GetWeenieFn>(base + GET_WEENIE_RVA)(
                mailbox.destination_iid);
            if (!hook) return false;
            uint32_t reason = 0u;
            if (reinterpret_cast<CheckHookStatusFn>(base + CHECK_HOOK_STATUS_RVA)(
                    source, hook, &reason) == 0) {
                *outError = AC_INVENTORY_ERROR_HOOK_INCOMPATIBLE;
                return false;
            }
            reinterpret_cast<AttemptPutFn>(base + ATTEMPT_PUT_RVA)(
                source, mailbox.destination_iid,
                static_cast<int>(mailbox.ordinal_or_wield_location));
            return true;
        }
        case AC_INVENTORY_ACTION_MOVE_EXACT:
        case AC_INVENTORY_ACTION_STORE_EXACT:
            reinterpret_cast<AttemptPutFn>(base + ATTEMPT_PUT_RVA)(
                source, mailbox.destination_iid,
                static_cast<int>(mailbox.ordinal_or_wield_location));
            return true;
        case AC_INVENTORY_ACTION_MERGE:
            reinterpret_cast<AttemptMergeFn>(base + ATTEMPT_MERGE_RVA)(
                source, mailbox.target_iid, static_cast<int>(mailbox.quantity));
            if (AcInventoryOperationIsGroundMerge(mailbox)) {
                // Retail's ItemHolder::AttemptMerge selects the carried stack after issuing the merge.
                AcBridge_SelectObject(base, mailbox.target_iid);
            }
            return true;
        case AC_INVENTORY_ACTION_SPLIT_FROM_WORLD: {
            // v141 (#2942): ItemHolder::AttemptToPlaceInContainer splits only below the dragged stack's
            // count; at it, the drag puts the stack, as here (the count validated this frame). #3491: a
            // single object reads a count of 0 (a pack) or 1, and is put whole.
            const uint32_t count = *reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(source) + WEENIE_STACK_SIZE_OFFSET);
            if (mailbox.quantity == (count ? count : 1u)) {
                reinterpret_cast<AttemptPutFn>(base + ATTEMPT_PUT_RVA)(
                    source, mailbox.destination_iid,
                    static_cast<int>(mailbox.ordinal_or_wield_location));
                return true;
            }
        }
            [[fallthrough]];
        case AC_INVENTORY_ACTION_SPLIT:
            if (!PrologueMatches(base + ATTEMPT_SPLIT_RVA, ATTEMPT_SPLIT_PROLOGUE,
                    sizeof(ATTEMPT_SPLIT_PROLOGUE))) {
                return false;
            }
            reinterpret_cast<AttemptSplitFn>(base + ATTEMPT_SPLIT_RVA)(
                source, mailbox.destination_iid,
                static_cast<int>(mailbox.ordinal_or_wield_location),
                static_cast<int>(mailbox.quantity));
            return true;
        case AC_INVENTORY_ACTION_TAKE_PREFERRED:
            return PlaceWholeStackInBackpack(base, source, mailbox.source_iid, false);
        case AC_INVENTORY_ACTION_TAKE_EXACT:
            reinterpret_cast<AttemptPutFn>(base + ATTEMPT_PUT_RVA)(
                source, mailbox.destination_iid,
                static_cast<int>(mailbox.ordinal_or_wield_location));
            return true;
        case AC_INVENTORY_ACTION_GIVE:
            reinterpret_cast<AttemptGiveFn>(base + ATTEMPT_GIVE_RVA)(
                source, mailbox.target_iid, mailbox.quantity);
            return true;
        case AC_INVENTORY_ACTION_DROP: {
            const AcInventoryNode* node = AcInventoryOperationFindNode(
                ext.inventory, mailbox.source_iid);
            const uint32_t stack = node && node->stack_size ? node->stack_size : 1u;
            if (mailbox.quantity == stack) {
                reinterpret_cast<AttemptDropFn>(base + ATTEMPT_DROP_RVA)(source);
            } else {
                reinterpret_cast<AttemptSplitDropFn>(
                    base + ATTEMPT_SPLIT_DROP_RVA)(
                        source, static_cast<int>(mailbox.quantity));
            }
            return true;
        }
        default:
            return false;
        }
    }
}
