// housing_capture_management.cpp -- the house management mailbox (ADR 0038): guests, storage,
// allegiance access, hooks visibility, boots, recall and abandon, reconciled
// against the access and house snapshots.
// Split from housing_capture.cpp; the client layout, shared capture state and
// cross-unit entry points it uses are in housing_capture_internal.h.

#include <windows.h>
#include "client_module.h"
#include <string.h>
#include "legacy_pstring.h"
#include "housing_capture_internal.h"

namespace HousingCapturePrivate {
    PendingManagementOperation g_management_pending{};
    uint32_t g_management_result_publish_seq = 0u;

    bool InvokeManagementAction(const AcHousingManagementMailbox& request,
            uint32_t* out_error) {
        HMODULE module = AcClientModule();
        if (!module) {
            *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED;
            return false;
        }
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        typedef bool (__cdecl* NoArgFn)();
        typedef bool (__cdecl* BoolFn)(int);
        typedef bool (__cdecl* NameFn)(void*);
        typedef bool (__cdecl* NameBoolFn)(void*, int);
        typedef void (__thiscall* PStringCtorFn)(void*, const char*);
        typedef void (__thiscall* PStringDtorFn)(void*);
        bool accepted = false;
        uint32_t pstring = 0u;
        bool constructed = false;
        __try {
            switch (request.action) {
            case AC_HOUSING_ACTION_SET_OPEN:
                accepted = reinterpret_cast<BoolFn>(base + SET_OPEN_RVA)(
                    request.value != 0u ? 1 : 0);
                break;
            case AC_HOUSING_ACTION_ADD_GUEST:
            case AC_HOUSING_ACTION_REMOVE_GUEST:
            case AC_HOUSING_ACTION_SET_GUEST_STORAGE:
            case AC_HOUSING_ACTION_BOOT_PLAYER:
                reinterpret_cast<PStringCtorFn>(
                    base + AcBridgeLegacyPString::CTOR_RVA)(&pstring, request.name);
                constructed = true;
                if (request.action == AC_HOUSING_ACTION_SET_GUEST_STORAGE) {
                    accepted = reinterpret_cast<NameBoolFn>(
                        base + SET_GUEST_STORAGE_RVA)(
                            &pstring, request.value != 0u ? 1 : 0);
                } else if (request.action == AC_HOUSING_ACTION_BOOT_PLAYER) {
                    accepted = reinterpret_cast<NameFn>(base + BOOT_PLAYER_RVA)(&pstring);
                } else {
                    accepted = reinterpret_cast<NameFn>(base +
                        (request.action == AC_HOUSING_ACTION_ADD_GUEST
                            ? ADD_GUEST_RVA : REMOVE_GUEST_RVA))(&pstring);
                }
                break;
            case AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST:
                accepted = reinterpret_cast<BoolFn>(
                    base + SET_ALLEGIANCE_GUEST_RVA)(request.value != 0u ? 1 : 0);
                break;
            case AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE:
                accepted = reinterpret_cast<BoolFn>(
                    base + SET_ALLEGIANCE_STORAGE_RVA)(request.value != 0u ? 1 : 0);
                break;
            case AC_HOUSING_ACTION_RECALL_HOUSE:
                accepted = reinterpret_cast<NoArgFn>(base + RECALL_HOUSE_RVA)();
                break;
            case AC_HOUSING_ACTION_RECALL_MANSION:
                accepted = reinterpret_cast<NoArgFn>(base + RECALL_MANSION_RVA)();
                break;
            case AC_HOUSING_ACTION_REMOVE_ALL_GUESTS:
                accepted = reinterpret_cast<NoArgFn>(base + REMOVE_ALL_GUESTS_RVA)();
                break;
            case AC_HOUSING_ACTION_REMOVE_ALL_STORAGE:
                accepted = reinterpret_cast<NoArgFn>(base + REMOVE_ALL_STORAGE_RVA)();
                break;
            case AC_HOUSING_ACTION_ABANDON:
                accepted = reinterpret_cast<NoArgFn>(base + ABANDON_HOUSE_RVA)();
                break;
            case AC_HOUSING_ACTION_SET_HOOKS_VISIBLE:
                accepted = reinterpret_cast<BoolFn>(
                    base + SET_HOOKS_VISIBILITY_RVA)(request.value != 0u ? 1 : 0);
                break;
            case AC_HOUSING_ACTION_BOOT_ALL:
                accepted = reinterpret_cast<NoArgFn>(base + BOOT_ALL_RVA)();
                break;
            default:
                *out_error = AC_HOUSING_ACTION_ERROR_INVALID_REQUEST;
                break;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_EXCEPTION;
            accepted = false;
        }
        // Release the name exactly once, with the legacy destructor that matches the
        // legacy constructor (#2147); a second release after a fault would drop a
        // reference the string no longer holds.
        if (constructed) {
            __try {
                reinterpret_cast<PStringDtorFn>(
                    base + AcBridgeLegacyPString::DTOR_RVA)(&pstring);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_EXCEPTION;
                accepted = false;
            }
        }
        if (*out_error == AC_HOUSING_ACTION_ERROR_NATIVE_EXCEPTION)
            return false;
        if (!accepted && *out_error == AC_HOUSING_ACTION_ERROR_NONE)
            *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED;
        return accepted;
    }

    int FindAccessGuest(const AcHousingAccessSnapshot& access, const char* name) {
        if (!name || !name[0]) return -1;
        for (uint32_t i = 0u; i < access.guest_count; ++i) {
            if (lstrcmpiA(access.guests[i].name, name) == 0)
                return static_cast<int>(i);
        }
        return -1;
    }

    bool ManagementReconciled(const PendingManagementOperation& pending,
            const AcHousingAccessSnapshot& access) {
        switch (pending.action) {
        case AC_HOUSING_ACTION_SET_OPEN:
            return ((access.access_bitmask & AC_HOUSING_HAR_OPEN) != 0u) ==
                (pending.value != 0u);
        case AC_HOUSING_ACTION_ADD_GUEST:
            return FindAccessGuest(access, pending.name) >= 0;
        case AC_HOUSING_ACTION_REMOVE_GUEST:
            return FindAccessGuest(access, pending.name) < 0;
        case AC_HOUSING_ACTION_SET_GUEST_STORAGE: {
            const int index = FindAccessGuest(access, pending.name);
            return index >= 0 &&
                ((access.guests[index].flags & AC_HOUSING_GUEST_STORAGE) != 0u) ==
                    (pending.value != 0u);
        }

        case AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST:
            return ((access.access_bitmask &
                AC_HOUSING_HAR_ALLEGIANCE_GUEST) != 0u) ==
                    (pending.value != 0u);
        case AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE:
            return ((access.access_bitmask & AC_HOUSING_HAR_ALLEGIANCE_STORAGE) != 0u) ==
                (pending.value != 0u);
        case AC_HOUSING_ACTION_REMOVE_ALL_GUESTS:
        case AC_HOUSING_ACTION_REMOVE_ALL_STORAGE:
            return AcHousingAccessPolicy::BulkMutationReconciled(
                pending.action, access);
        default:
            return false;
        }
    }

    void CopyHookVisibility(const AcBridgeShared* shared, uint32_t player_iid,
            AcHousingSnapshot* snapshot, uint32_t* out_hook_count,
            uint32_t* out_empty_hook_count) {
        if (!snapshot) return;
        snapshot->hook_visibility = AC_HOUSING_HOOK_VISIBILITY_UNKNOWN;
        if (out_hook_count) *out_hook_count = 0u;
        if (out_empty_hook_count) *out_empty_hook_count = 0u;
        if (!shared || player_iid == 0u ||
                (snapshot->flags & AC_HOUSING_HAS_HOUSE) == 0u) return;
        const AcBridgeFrame& frame = shared->buffers[shared->control.active_index & 1u];
        if (frame.header.player_object_id != player_iid ||
                frame.header.object_count > AC_BRIDGE_MAX_OBJECTS ||
                (frame.header.flags & AC_FRAME_TRUNCATED) != 0u) return;
        uint32_t hookCount = 0u;
        uint32_t emptyHookCount = 0u;
        uint32_t visibleEmpty = 0u;
        uint32_t hiddenEmpty = 0u;
        for (uint32_t i = 0u; i < frame.header.object_count; ++i) {
            const AcObject& object = frame.objects[i];
            const uint32_t required = AC_OBJ_VISIBLE | AC_OBJ_HOUSE_HOOK |
                    AC_OBJ_HOUSE_HOOK_OWNED;
            if ((object.flags & required) != required) continue;
            ++hookCount;
            if ((object.flags & AC_OBJ_HOUSE_HOOK_EMPTY) == 0u) continue;
            ++emptyHookCount;
            if ((object.flags & AC_OBJ_NODRAW) != 0u) ++hiddenEmpty;
            else ++visibleEmpty;
        }
        snapshot->hook_visibility = AcHousingAccessPolicy::HookVisibilityFromCounts(
            emptyHookCount, visibleEmpty, hiddenEmpty);
        if (out_hook_count) *out_hook_count = hookCount;
        if (out_empty_hook_count) *out_empty_hook_count = emptyHookCount;
    }

    void PublishManagementResult(AcHousingManagementMailbox& mailbox,
            uint32_t request_seq, uint32_t action,
            uint32_t request_id_lo, uint32_t request_id_hi,
            uint32_t state, uint32_t error, uint32_t flags,
            uint64_t generation) {
        AcHousingManagementResult value{};
        value.published_seq = NextNonzero(g_management_result_publish_seq);
        g_management_result_publish_seq = value.published_seq;
        value.request_seq = request_seq;
        value.request_id_lo = request_id_lo;
        value.request_id_hi = request_id_hi;
        value.bridge_epoch = g_bridge_epoch;
        value.player_epoch = g_player_epoch;
        value.action = action;
        value.state = state;
        value.error_code = error;
        value.flags = flags | AC_HOUSING_ACTION_RESULT_TERMINAL;
        Split64(generation, &value.observed_access_generation_lo,
            &value.observed_access_generation_hi);
        Split64(g_generation, &value.observed_house_generation_lo,
            &value.observed_house_generation_hi);
        Split64(g_hook_generation, &value.observed_hook_generation_lo,
            &value.observed_hook_generation_hi);
        AcHousingManagementResult& destination =
            g_shared->housing_extension.management_result;
        AcBridge_HousingManagementResultBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(&value) + sizeof(uint32_t),
            sizeof(value) - sizeof(uint32_t));
        AcBridge_HousingManagementResultEnd(&destination);
        mailbox.dispatch_state = state;
        mailbox.terminal_request_seq = request_seq;
        mailbox.terminal_result_seq = value.published_seq;
        mailbox.terminal_state = state;
    }

    void FinishManagement(AcHousingManagementMailbox& mailbox,
            uint32_t state, uint32_t error, uint32_t flags,
            uint64_t generation) {
        PublishManagementResult(mailbox, g_management_pending.request_seq,
            g_management_pending.action, g_management_pending.request_id_lo,
            g_management_pending.request_id_hi, state, error, flags, generation);
        g_management_pending = PendingManagementOperation{};
    }

    void TickManagement() {
        if (!g_shared || !LockInput()) return;
        AcHousingExtension& extension = g_shared->housing_extension;
        AcHousingManagementMailbox& mailbox = extension.management_mailbox;
        if (mailbox.terminal_result_seq != 0u &&
                mailbox.terminal_ack_seq == mailbox.terminal_result_seq) {
            const uint32_t publish_seq = mailbox.publish_seq;
            memset(&mailbox, 0, sizeof(mailbox));
            mailbox.publish_seq = publish_seq;
            mailbox.accepted_seq = publish_seq;
            mailbox.schema = AC_HOUSING_MANAGEMENT_SCHEMA;
            mailbox.bridge_epoch = g_bridge_epoch;
            AcHousingManagementResult& result = extension.management_result;
            AcBridge_HousingManagementResultBegin(&result);
            memset(reinterpret_cast<uint8_t*>(&result) + sizeof(uint32_t), 0,
                sizeof(result) - sizeof(uint32_t));
            AcBridge_HousingManagementResultEnd(&result);
        }
        const uint64_t generation = g_access_generation;
        const uint64_t house_generation = g_generation;
        const uint64_t hook_generation = g_hook_generation;
        if (g_management_pending.active) {
            bool send_requery = false;
            // A recall or a boot: nothing to read back, so native acceptance decides.
            if (AcHousingAccessPolicy::CompletesOnNativeAcceptance(
                    g_management_pending.action)) {
                const bool accepted = g_management_pending.native_error ==
                    AC_HOUSING_ACTION_ERROR_NONE;
                FinishManagement(mailbox,
                    accepted ? AC_HOUSING_ACTION_STATE_SUCCEEDED
                             : AC_HOUSING_ACTION_STATE_FAILED,
                    accepted ? AC_HOUSING_ACTION_ERROR_NONE
                             : g_management_pending.native_error,
                    0u, generation);
            } else if (g_management_pending.native_error !=
                    AC_HOUSING_ACTION_ERROR_NONE) {
                FinishManagement(mailbox, AC_HOUSING_ACTION_STATE_FAILED,
                    g_management_pending.native_error, 0u, generation);
            } else if (InterlockedCompareExchange(&g_native_failure_serial, 0, 0) !=
                    g_management_pending.initial_failure_serial) {
                FinishManagement(mailbox, AC_HOUSING_ACTION_STATE_FAILED,
                    AC_HOUSING_ACTION_ERROR_NATIVE_FAILED, 0u, generation);
            } else if (g_management_pending.action == AC_HOUSING_ACTION_ABANDON) {
                const bool have_new_house =
                    house_generation > g_management_pending.expected_house_generation &&
                    (g_last.flags & (AC_HOUSING_VALID | AC_HOUSING_COMPLETE)) ==
                        (AC_HOUSING_VALID | AC_HOUSING_COMPLETE);
                if (have_new_house &&
                        (g_last.flags & AC_HOUSING_HAS_HOUSE) == 0u) {
                    FinishManagement(mailbox, AC_HOUSING_ACTION_STATE_SUCCEEDED,
                        AC_HOUSING_ACTION_ERROR_NONE,
                        AC_HOUSING_ACTION_RESULT_RECONCILED, generation);
                } else if (GetTickCount64() >= g_management_pending.deadline_ms) {
                    FinishManagement(mailbox,
                        AC_HOUSING_ACTION_STATE_INDETERMINATE,
                        AC_HOUSING_ACTION_ERROR_TIMEOUT, 0u, generation);
                }
            } else if (g_management_pending.action ==
                    AC_HOUSING_ACTION_SET_HOOKS_VISIBLE) {
                const bool have_new_hooks =
                    hook_generation > g_management_pending.expected_hook_generation &&
                    g_last_hook_count == g_management_pending.initial_hook_count &&
                    g_last_empty_hook_count ==
                        g_management_pending.initial_empty_hook_count &&
                    (g_last.flags & (AC_HOUSING_VALID | AC_HOUSING_COMPLETE |
                        AC_HOUSING_HAS_HOUSE)) ==
                        (AC_HOUSING_VALID | AC_HOUSING_COMPLETE |
                         AC_HOUSING_HAS_HOUSE);
                if (have_new_hooks &&
                        AcHousingAccessPolicy::HookVisibilityReconciled(
                            g_management_pending.value, g_last)) {
                    FinishManagement(mailbox, AC_HOUSING_ACTION_STATE_SUCCEEDED,
                        AC_HOUSING_ACTION_ERROR_NONE,
                        AC_HOUSING_ACTION_RESULT_RECONCILED, generation);
                } else if (GetTickCount64() >= g_management_pending.deadline_ms) {
                    FinishManagement(mailbox,
                        AC_HOUSING_ACTION_STATE_INDETERMINATE,
                        AC_HOUSING_ACTION_ERROR_TIMEOUT, 0u, generation);
                }
            } else {
                const bool have_new_access =
                    generation > g_management_pending.expected_access_generation &&
                    (g_last_access.flags & (AC_HOUSING_ACCESS_VALID |
                        AC_HOUSING_ACCESS_COMPLETE)) ==
                    (AC_HOUSING_ACCESS_VALID | AC_HOUSING_ACCESS_COMPLETE);
                const HarReplyWatch& watch = g_published_har_watch;
                const bool target_seen = watch.armed && watch.seen;
                const bool target_parsed = target_seen && watch.parsed &&
                    (watch.reply.flags & (AC_HOUSING_ACCESS_VALID |
                        AC_HOUSING_ACCESS_COMPLETE)) ==
                    (AC_HOUSING_ACCESS_VALID | AC_HOUSING_ACCESS_COMPLETE);
                const ULONGLONG now = GetTickCount64();
                const AcHousingAccessPolicy::AccessMutationVerdict verdict =
                    g_management_pending.follow_up.Decide(now,
                        have_new_access && ManagementReconciled(
                            g_management_pending, g_last_access),
                        g_management_pending.reply_target_trusted,
                        target_seen, target_parsed,
                        target_parsed && ManagementReconciled(
                            g_management_pending, watch.reply));
                if (verdict == AcHousingAccessPolicy::AccessMutationVerdict::Succeeded) {
                    FinishManagement(mailbox, AC_HOUSING_ACTION_STATE_SUCCEEDED,
                        AC_HOUSING_ACTION_ERROR_NONE,
                        AC_HOUSING_ACTION_RESULT_RECONCILED, generation);
                } else if (verdict ==
                        AcHousingAccessPolicy::AccessMutationVerdict::Refused) {
                    // Every answer in the re-query window came back without the change:
                    // the server refused it (a chat line or a WeenieError says why).
                    FinishManagement(mailbox, AC_HOUSING_ACTION_STATE_FAILED,
                        AC_HOUSING_ACTION_ERROR_NATIVE_FAILED, 0u, generation);
                } else if (g_management_pending.follow_up.TakeDueRequery(now)) {
                    send_requery = true;
                } else if (now >= g_management_pending.deadline_ms) {
                    FinishManagement(mailbox,
                        AC_HOUSING_ACTION_STATE_INDETERMINATE,
                        AC_HOUSING_ACTION_ERROR_TIMEOUT, 0u, generation);
                }
            }
            UnlockInput();
            if (send_requery) {
                // Ask again, outside the input lock like the first query; this re-arms
                // the watch for the new query's answer. A query the client will not send
                // leaves no target reply, so the action waits for the deadline.
                bool trusted = false;
                g_published_har_watch = HarReplyWatch{};
                if (RequestBridgeAccessSnapshot(nullptr, true, &trusted)) {
                    g_management_pending.reply_target_trusted = trusted;
                }
            }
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
        const bool recall = mailbox.action == AC_HOUSING_ACTION_RECALL_HOUSE ||
            mailbox.action == AC_HOUSING_ACTION_RECALL_MANSION;
        const bool access_action =
            (mailbox.action >= AC_HOUSING_ACTION_SET_OPEN &&
             mailbox.action <= AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE) ||
            mailbox.action == AC_HOUSING_ACTION_REMOVE_ALL_GUESTS ||
            mailbox.action == AC_HOUSING_ACTION_REMOVE_ALL_STORAGE;
        const bool abandon = mailbox.action == AC_HOUSING_ACTION_ABANDON;
        const bool hook_visibility =
            mailbox.action == AC_HOUSING_ACTION_SET_HOOKS_VISIBLE;
        // A boot needs only the house (ACE refuses one without it): no generation compare,
        // no access re-query.
        const bool boot = AcHousingAccessPolicy::IsBootAction(mailbox.action);
        if (mailbox.schema != AC_HOUSING_MANAGEMENT_SCHEMA ||
                (!access_action && !recall && !abandon && !hook_visibility && !boot)) {
            error = AC_HOUSING_ACTION_ERROR_INVALID_REQUEST;
        } else if (mailbox.bridge_epoch != g_bridge_epoch ||
                mailbox.player_epoch != g_player_epoch) {
            error = AC_HOUSING_ACTION_ERROR_STALE_EPOCH;
        } else if (!AcHousingAccessPolicy::ManagementRequestShapeValid(mailbox.action,
                mailbox.name_length, mailbox.name, mailbox.value)) {
            error = AC_HOUSING_ACTION_ERROR_INVALID_REQUEST;
        } else if ((access_action ||
                mailbox.action == AC_HOUSING_ACTION_RECALL_HOUSE) &&
                (Join64(mailbox.expected_access_generation_lo,
                    mailbox.expected_access_generation_hi) != generation ||
                 (g_last_access.flags & (AC_HOUSING_ACCESS_VALID |
                    AC_HOUSING_ACCESS_COMPLETE)) !=
                    (AC_HOUSING_ACCESS_VALID | AC_HOUSING_ACCESS_COMPLETE))) {
            error = AC_HOUSING_ACTION_ERROR_STALE_PROFILE;
        } else if (mailbox.action == AC_HOUSING_ACTION_RECALL_MANSION &&
                (Join64(mailbox.expected_house_generation_lo,
                    mailbox.expected_house_generation_hi) != house_generation ||
                 (g_last.flags & (AC_HOUSING_VALID | AC_HOUSING_COMPLETE)) !=
                    (AC_HOUSING_VALID | AC_HOUSING_COMPLETE))) {
            error = AC_HOUSING_ACTION_ERROR_STALE_PROFILE;
        } else if ((abandon || hook_visibility) &&
                  (Join64(mailbox.expected_house_generation_lo,
                    mailbox.expected_house_generation_hi) != house_generation ||
                 (g_last.flags & (AC_HOUSING_VALID | AC_HOUSING_COMPLETE |
                    AC_HOUSING_HAS_HOUSE)) !=
                    (AC_HOUSING_VALID | AC_HOUSING_COMPLETE |
                     AC_HOUSING_HAS_HOUSE))) {
            error = AC_HOUSING_ACTION_ERROR_STALE_PROFILE;
        } else if (hook_visibility &&
                (Join64(mailbox.expected_hook_generation_lo,
                    mailbox.expected_hook_generation_hi) != hook_generation ||
                 g_last_empty_hook_count == 0u ||
                 g_last.hook_visibility == AC_HOUSING_HOOK_VISIBILITY_UNKNOWN)) {
            error = AC_HOUSING_ACTION_ERROR_STALE_PROFILE;
        } else if (mailbox.action != AC_HOUSING_ACTION_RECALL_MANSION &&
                (g_last.flags & (AC_HOUSING_VALID | AC_HOUSING_COMPLETE |
                    AC_HOUSING_HAS_HOUSE)) !=
                    (AC_HOUSING_VALID | AC_HOUSING_COMPLETE |
                     AC_HOUSING_HAS_HOUSE)) {
            error = AC_HOUSING_ACTION_ERROR_PROFILE_UNAVAILABLE;
        }
        if (error != AC_HOUSING_ACTION_ERROR_NONE) {
            PublishManagementResult(mailbox, request_seq, mailbox.action,
                mailbox.request_id_lo, mailbox.request_id_hi,
                AC_HOUSING_ACTION_STATE_FAILED, error, 0u, generation);
            UnlockInput();
            return;
        }
        const AcHousingManagementMailbox request = mailbox;
        mailbox.dispatch_state = AC_HOUSING_ACTION_STATE_PENDING;
        UnlockInput();

        const LONG initial_failure_serial =
            InterlockedCompareExchange(&g_native_failure_serial, 0, 0);
        uint32_t native_error = AC_HOUSING_ACTION_ERROR_NONE;
        const bool accepted = InvokeManagementAction(request, &native_error);
        g_management_pending.active = true;
        g_management_pending.request_seq = request_seq;
        g_management_pending.action = request.action;
        g_management_pending.value = request.value;
        g_management_pending.request_id_lo = request.request_id_lo;
        g_management_pending.request_id_hi = request.request_id_hi;
        g_management_pending.expected_access_generation = generation;
        g_management_pending.expected_house_generation = house_generation;
        g_management_pending.expected_hook_generation = hook_generation;
        g_management_pending.initial_hook_count = g_last_hook_count;
        g_management_pending.initial_empty_hook_count = g_last_empty_hook_count;
        memcpy(g_management_pending.name, request.name,
            AC_HOUSING_GUEST_NAME_MAX);
        g_management_pending.native_error = accepted
            ? AC_HOUSING_ACTION_ERROR_NONE : native_error;
        g_management_pending.initial_failure_serial = initial_failure_serial;
        g_management_pending.deadline_ms = GetTickCount64() + 15000u;
        if (accepted && access_action) {
            uint32_t query_error = AC_HOUSING_ACTION_ERROR_NONE;
            bool trusted = false;
            if (RequestBridgeAccessSnapshot(&query_error, true, &trusted)) {
                g_management_pending.reply_target_trusted = trusted;
            } else {
                g_management_pending.native_error = query_error;
            }
        } else if (accepted && abandon && !RequestHouseSnapshot()) {
            g_next_house_query_ms = GetTickCount64() + 1000u;
            g_house_query_retry_ms = 1000u;
        }
    }
}
