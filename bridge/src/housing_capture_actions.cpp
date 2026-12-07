// housing_capture_actions.cpp -- the purchase / rent / maintenance action mailbox (ADR 0038):
// dispatching a staged payment to the client and settling its result.
// Split from housing_capture.cpp; the client layout, shared capture state and
// cross-unit entry points it uses are in housing_capture_internal.h.

#include <windows.h>
#include "client_module.h"
#include <string.h>
#include "housing_capture_internal.h"

namespace HousingCapturePrivate {
    PendingOperation g_pending{};
    uint32_t g_result_publish_seq = 0u;

    void PublishActionResult(AcHousingActionMailbox& mailbox,
            uint32_t request_seq, uint32_t action, uint32_t marker_iid,
            uint32_t request_id_lo, uint32_t request_id_hi,
            uint32_t state, uint32_t error, uint32_t flags,
            uint64_t generation) {
        AcHousingActionResult value{};
        value.published_seq = NextNonzero(g_result_publish_seq);
        g_result_publish_seq = value.published_seq;
        value.request_seq = request_seq;
        value.request_id_lo = request_id_lo;
        value.request_id_hi = request_id_hi;
        value.bridge_epoch = g_bridge_epoch;
        value.player_epoch = g_player_epoch;
        value.action = action;
        value.state = state;
        value.error_code = error;
        value.flags = flags | AC_HOUSING_ACTION_RESULT_TERMINAL;
        value.marker_iid = marker_iid;
        Split64(generation, &value.observed_profile_generation_lo,
            &value.observed_profile_generation_hi);
        AcHousingActionResult& destination = g_shared->housing_extension.result;
        AcBridge_HousingActionResultBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(&value) + sizeof(uint32_t),
            sizeof(value) - sizeof(uint32_t));
        AcBridge_HousingActionResultEnd(&destination);
        mailbox.dispatch_state = AC_HOUSING_ACTION_STATE_SUCCEEDED == state
            ? AC_HOUSING_ACTION_STATE_SUCCEEDED : state;
        mailbox.terminal_request_seq = request_seq;
        mailbox.terminal_result_seq = value.published_seq;
        mailbox.terminal_state = state;
    }

    void FinishPending(AcHousingActionMailbox& mailbox, uint32_t state,
            uint32_t error, uint32_t flags, uint64_t generation) {
        PublishActionResult(mailbox, g_pending.request_seq, g_pending.action,
            g_pending.marker_iid, g_pending.request_id_lo,
            g_pending.request_id_hi, state, error, flags, generation);
        g_pending = PendingOperation{};
    }

    bool InvokeHouseAction(uint32_t action, uint32_t marker_iid,
            const uint32_t* item_iids, uint32_t item_count,
            uint32_t* out_error) {
        HMODULE module = AcClientModule();
        if (!module) {
            *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED;
            return false;
        }
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        typedef uint32_t (__thiscall* InsertTailFn)(void*, uint32_t*);
        typedef void (__thiscall* FlushFn)(void*);
        typedef bool (__cdecl* PaymentFn)(uint32_t, void*);
        typedef void* (__cdecl* GetWeenieFn)(uint32_t);
        InsertTailFn insert_tail = reinterpret_cast<InsertTailFn>(
            base + PACKABLE_LIST_INSERT_TAIL_RVA);
        FlushFn flush = reinterpret_cast<FlushFn>(base + PACKABLE_LIST_FLUSH_RVA);
        PaymentFn invoke = reinterpret_cast<PaymentFn>(base +
            (action == AC_HOUSING_ACTION_BUY ? BUY_HOUSE_RVA : RENT_HOUSE_RVA));
        GetWeenieFn get_weenie = reinterpret_cast<GetWeenieFn>(base + GET_WEENIE_OBJECT_RVA);
        struct NativeList { void* vtable; void* head; void* tail; uint32_t count; } list{};
        list.vtable = reinterpret_cast<void*>(base + PACKABLE_LIST_VTABLE_RVA);
        bool sent = false;
        __try {
            for (uint32_t i = 0u; i < item_count; ++i) {
                if (!get_weenie(item_iids[i])) {
                    *out_error = AC_HOUSING_ACTION_ERROR_ITEM_NOT_FOUND;
                    flush(&list);
                    return false;
                }
                uint32_t iid = item_iids[i];
                insert_tail(&list, &iid);
            }
            sent = invoke(marker_iid, &list);
            flush(&list);
          } __except (EXCEPTION_EXECUTE_HANDLER) {
              *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_EXCEPTION;
              __try { flush(&list); }
              __except (EXCEPTION_EXECUTE_HANDLER) {}
              return false;
        }
        if (!sent) {
            *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED;
            return false;
        }
        return true;
    }

    void TickActions(uint32_t player_iid) {
        if (!g_shared || !LockInput()) return;
        AcHousingExtension& extension = g_shared->housing_extension;
        AcHousingActionMailbox& mailbox = extension.mailbox;
        if (mailbox.terminal_result_seq != 0u &&
                mailbox.terminal_ack_seq == mailbox.terminal_result_seq) {
            const uint32_t publish_seq = mailbox.publish_seq;
            memset(&mailbox, 0, sizeof(mailbox));
            mailbox.publish_seq = publish_seq;
            mailbox.accepted_seq = publish_seq;
            mailbox.schema = AC_HOUSING_ACTION_SCHEMA;
            mailbox.bridge_epoch = g_bridge_epoch;
            AcHousingActionResult& result = extension.result;
            AcBridge_HousingActionResultBegin(&result);
            memset(reinterpret_cast<uint8_t*>(&result) + sizeof(uint32_t), 0,
                sizeof(result) - sizeof(uint32_t));
            AcBridge_HousingActionResultEnd(&result);
        }
          const uint64_t generation = g_profile_generation;
          if (g_pending.active) {
              if (g_pending.native_error != AC_HOUSING_ACTION_ERROR_NONE) {
                  FinishPending(mailbox, AC_HOUSING_ACTION_STATE_FAILED,
                      g_pending.native_error, 0u, generation);
                  UnlockInput();
                  return;
              }
              bool reconciled = false;
            if (generation > g_pending.expected_generation &&
                    (g_last_profile.flags & (AC_HOUSING_PROFILE_VALID |
                        AC_HOUSING_PROFILE_COMPLETE)) ==
                    (AC_HOUSING_PROFILE_VALID | AC_HOUSING_PROFILE_COMPLETE) &&
                    g_last_profile.marker_iid == g_pending.marker_iid) {
                if (g_pending.action == AC_HOUSING_ACTION_BUY) {
                    reconciled = g_last_profile.owner_iid == player_iid;
                } else {
                    for (uint32_t i = 0u; i < g_last_profile.maintenance_count; ++i) {
                        for (uint32_t j = 0u; j < g_pending.initial_count; ++j) {
                            if (g_last_profile.maintenance[i].wcid ==
                                    g_pending.initial_wcid[j] &&
                                g_last_profile.maintenance[i].paid >
                                    g_pending.initial_paid[j]) reconciled = true;
                        }
                    }
                }
            }
            if (reconciled) {
                FinishPending(mailbox, AC_HOUSING_ACTION_STATE_SUCCEEDED,
                    AC_HOUSING_ACTION_ERROR_NONE,
                    AC_HOUSING_ACTION_RESULT_RECONCILED, generation);
            // The retail notice hook does not identify an action. Any notice emitted
            // during this request's pending window is therefore treated fail-safe as
            // belonging to the request, even if an unrelated house action caused it.
            } else if (InterlockedCompareExchange(&g_native_failure_serial, 0, 0) !=
                    g_pending.initial_failure_serial) {
                FinishPending(mailbox, AC_HOUSING_ACTION_STATE_FAILED,
                    AC_HOUSING_ACTION_ERROR_NATIVE_FAILED, 0u, generation);
            } else if (GetTickCount64() >= g_pending.deadline_ms) {
                FinishPending(mailbox, AC_HOUSING_ACTION_STATE_INDETERMINATE,
                    AC_HOUSING_ACTION_ERROR_TIMEOUT, 0u, generation);
            }
            UnlockInput();
            return;
        }
          if (mailbox.publish_seq == 0u ||
                  mailbox.publish_seq != AcBridge_InventorySeqNext(mailbox.accepted_seq) ||
                mailbox.dispatch_state != AC_HOUSING_ACTION_STATE_NONE) {
            UnlockInput();
            return;
        }
        const uint32_t request_seq = mailbox.publish_seq;
        mailbox.accepted_seq = request_seq;
        mailbox.dispatch_state = AC_HOUSING_ACTION_STATE_ACCEPTED;
        uint32_t error = AC_HOUSING_ACTION_ERROR_NONE;
        if (mailbox.schema != AC_HOUSING_ACTION_SCHEMA ||
                (mailbox.action != AC_HOUSING_ACTION_BUY &&
                 mailbox.action != AC_HOUSING_ACTION_MAINTENANCE) ||
                !mailbox.marker_iid || mailbox.item_count == 0u ||
                mailbox.item_count > AC_HOUSING_MAX_STAGED_ITEMS) {
            error = AC_HOUSING_ACTION_ERROR_INVALID_REQUEST;
        } else if (mailbox.bridge_epoch != g_bridge_epoch ||
                mailbox.player_epoch != g_player_epoch) {
            error = AC_HOUSING_ACTION_ERROR_STALE_EPOCH;
        } else if (Join64(mailbox.expected_profile_generation_lo,
                mailbox.expected_profile_generation_hi) != generation) {
            error = AC_HOUSING_ACTION_ERROR_STALE_PROFILE;
        } else if ((g_last_profile.flags & (AC_HOUSING_PROFILE_VALID |
                    AC_HOUSING_PROFILE_COMPLETE | AC_HOUSING_PROFILE_ACTIVE)) !=
                (AC_HOUSING_PROFILE_VALID | AC_HOUSING_PROFILE_COMPLETE |
                    AC_HOUSING_PROFILE_ACTIVE) ||
                g_last_profile.marker_iid != mailbox.marker_iid) {
            error = AC_HOUSING_ACTION_ERROR_PROFILE_UNAVAILABLE;
        } else if (mailbox.action == AC_HOUSING_ACTION_BUY &&
                (g_last_profile.owner_iid != 0u ||
                 (g_last_profile.house_type != 4u &&
                  !(mailbox.flags & AC_HOUSING_ACTION_REQUEST_CONFIRMED)))) {
            error = AC_HOUSING_ACTION_ERROR_INVALID_REQUEST;
        } else if (mailbox.action == AC_HOUSING_ACTION_MAINTENANCE &&
                (g_last_profile.owner_iid == 0u ||
                 // Anyone may pay an owned house's maintenance (retail's proxy payment), but
                 // another player's house needs the payer's confirmation, as Buy's warning does.
                 (g_last_profile.owner_iid != player_iid &&
                  !(mailbox.flags & AC_HOUSING_ACTION_REQUEST_CONFIRMED)))) {
            error = AC_HOUSING_ACTION_ERROR_INVALID_REQUEST;
        }
        if (error != AC_HOUSING_ACTION_ERROR_NONE) {
            PublishActionResult(mailbox, request_seq, mailbox.action,
                mailbox.marker_iid, mailbox.request_id_lo, mailbox.request_id_hi,
                AC_HOUSING_ACTION_STATE_FAILED, error, 0u, generation);
            UnlockInput();
            return;
        }
        g_pending.active = true;
        g_pending.request_seq = request_seq;
        g_pending.action = mailbox.action;
        g_pending.marker_iid = mailbox.marker_iid;
        g_pending.request_id_lo = mailbox.request_id_lo;
        g_pending.request_id_hi = mailbox.request_id_hi;
        g_pending.expected_generation = generation;
        g_pending.initial_count = g_last_profile.maintenance_count;
          for (uint32_t i = 0u; i < g_pending.initial_count; ++i) {
              g_pending.initial_wcid[i] = g_last_profile.maintenance[i].wcid;
              g_pending.initial_paid[i] = g_last_profile.maintenance[i].paid;
        }
        g_pending.initial_failure_serial =
            InterlockedCompareExchange(&g_native_failure_serial, 0, 0);
        g_pending.deadline_ms = GetTickCount64() + 15000u;
        const uint32_t action = mailbox.action;
        const uint32_t marker_iid = mailbox.marker_iid;
        const uint32_t item_count = mailbox.item_count;
        uint32_t items[AC_HOUSING_MAX_STAGED_ITEMS]{};
        memcpy(items, mailbox.item_iids, item_count * sizeof(uint32_t));
        mailbox.dispatch_state = AC_HOUSING_ACTION_STATE_PENDING;
        UnlockInput();

          uint32_t native_error = AC_HOUSING_ACTION_ERROR_NONE;
          if (!InvokeHouseAction(action, marker_iid, items, item_count,
                  &native_error)) {
              g_pending.native_error = native_error;
          }
    }
}
