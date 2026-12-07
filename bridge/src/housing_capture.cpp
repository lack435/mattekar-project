// housing_capture.cpp -- authoritative retained HouseData publication (ADR 0038).
//
// The structure decoders, the payment action mailbox and the management mailbox live in
// housing_capture_readers.cpp, housing_capture_actions.cpp and
// housing_capture_management.cpp; this file owns the capture state, the notice hooks,
// snapshot publication and the public entry points.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "housing_capture.h"
#include "housing_capture_internal.h"
#include "housing_access_policy.h"
#include "housing_profile_policy.h"
#include "ui_events_hook.h"

namespace HousingCapturePrivate {
    AcBridgeShared* g_shared = nullptr;
    HANDLE g_input_mutex = nullptr;
    uint32_t g_bridge_epoch = 0u;
    uint32_t g_player_epoch = 0u;
    uint32_t g_last_player_iid = 0u;
    bool g_player_gap = false;
    bool g_captured_during_gap = false;
    uint64_t g_generation = 0u;
    uint64_t g_hook_generation = 0u;
    uint32_t g_last_hook_count = 0u;
    uint32_t g_last_empty_hook_count = 0u;
    ULONGLONG g_next_house_query_ms = 0u;
    uint32_t g_house_query_retry_ms = 1000u;
    AcHousingSnapshot g_last{};
    bool g_ever_published = false;
    typedef bool (__cdecl* HouseNoticeFn)(void* data);
    HouseNoticeFn g_original_notice = nullptr;
    void* g_notice_target = nullptr;
    typedef uint32_t (__cdecl* HouseStatusDispatchFn)(void* queue, void* message,
        uint32_t size);
    HouseStatusDispatchFn g_original_status_dispatch = nullptr;
    void* g_status_dispatch_target = nullptr;
    HouseStatusDispatchFn g_original_access_dispatch = nullptr;
    void* g_access_dispatch_target = nullptr;
    CRITICAL_SECTION g_capture_lock{};
    bool g_capture_lock_initialized = false;
    AcHousingSnapshot g_latest{};
    bool g_have_latest = false;
    uint64_t g_profile_generation = 0u;
    AcHousingProfileSnapshot g_last_profile{};
    bool g_ever_published_profile = false;
    AcHousingProfileSnapshot g_latest_profile{};
    bool g_have_profile = false;
    // Profile notices seen (under g_capture_lock), and the count last published: an unchanged
    // refresh (the marker used again in range) still publishes a new generation (ADR 0038).
    uint32_t g_profile_notice = 0u;
    uint32_t g_last_profile_notice = 0u;
    volatile LONG g_native_failure_serial = 0;
    uint64_t g_access_generation = 0u;
    AcHousingAccessSnapshot g_last_access{};
    AcHousingAccessSnapshot g_latest_access{};
    bool g_have_access = false;
    bool g_ever_published_access = false;
    ULONGLONG g_next_access_query_ms = 0u;
    uint32_t g_access_query_retry_ms = 1000u;
    AcHousingAccessPolicy::HarQueryLedger g_har_ledger{};
    uint32_t g_bridge_har_reply_serial = 0u;
    HarReplyWatch g_har_watch{};
    HarReplyWatch g_published_har_watch{};
    typedef void (__fastcall* HouseProfileNoticeFn)(void*, void*, uint32_t, void*);
    HouseProfileNoticeFn g_original_profile_notice = nullptr;
    void* g_profile_notice_target = nullptr;
    typedef void (__fastcall* HouseRangeExitFn)(void*, void*, uint32_t);
    HouseRangeExitFn g_original_range_exit = nullptr;
    void* g_range_exit_target = nullptr;
    typedef void (__fastcall* HouseFailedNoticeFn)(void*, void*, uint32_t);
    HouseFailedNoticeFn g_original_failed_notice = nullptr;
    void* g_failed_notice_target = nullptr;

    uint32_t NextNonzero(uint32_t value) {
        ++value;
        return value ? value : 1u;
    }

    uint32_t QueryRetryDelay(bool accepted, uint32_t* retry_ms) {
        if (!retry_ms) return 60000u;
        if (accepted) {
            *retry_ms = 1000u;
            return 60000u;
        }
        const uint32_t delay = *retry_ms;
        *retry_ms = *retry_ms >= 30000u ? 60000u : *retry_ms * 2u;
        return delay;
    }

    void Split64(uint64_t value, uint32_t* lo, uint32_t* hi) {
        *lo = static_cast<uint32_t>(value);
        *hi = static_cast<uint32_t>(value >> 32);
    }

    uint64_t Join64(uint32_t lo, uint32_t hi) {
        return static_cast<uint64_t>(lo) |
            (static_cast<uint64_t>(hi) << 32u);
    }

    bool LockInput() {
        if (!g_input_mutex) return false;
        const DWORD wait = WaitForSingleObject(g_input_mutex, 0u);
        return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    }

    void UnlockInput() {
        if (g_input_mutex) ReleaseMutex(g_input_mutex);
    }

    bool Gather(uint32_t player_iid, AcHousingSnapshot* out) {
        out->schema = AC_HOUSING_SCHEMA;
        out->byte_size = sizeof(*out);
        out->bridge_epoch = g_bridge_epoch;
        out->player_epoch = g_player_epoch;
        out->player_iid = player_iid;
        if (!player_iid) return true;

        bool have_latest = false;
        if (g_capture_lock_initialized) {
            EnterCriticalSection(&g_capture_lock);
            if (g_have_latest) {
                *out = g_latest;
                have_latest = true;
            }
            LeaveCriticalSection(&g_capture_lock);
        }
        if (have_latest) {
            out->bridge_epoch = g_bridge_epoch;
            out->player_epoch = g_player_epoch;
            out->player_iid = player_iid;
            return true;
        }

        // A post-login attach may have missed the one server response. Do not infer
        // authority from retained UI heap objects: remain unavailable until an owned
        // notice or the explicit no-house event is observed.
        return true;
    }

    void StoreLatest(const AcHousingSnapshot& captured, bool copied) {
        if (g_capture_lock_initialized) {
            EnterCriticalSection(&g_capture_lock);
            g_latest = copied ? captured : AcHousingSnapshot{};
            if (!copied) {
                g_latest.schema = AC_HOUSING_SCHEMA;
                g_latest.byte_size = sizeof(g_latest);
            }
            g_have_latest = true;
            if (g_player_gap) g_captured_during_gap = true;
            LeaveCriticalSection(&g_capture_lock);
        }
    }

    void StoreProfile(const AcHousingProfileSnapshot& captured, bool copied) {
        if (!g_capture_lock_initialized) return;
        EnterCriticalSection(&g_capture_lock);
        g_latest_profile = copied ? captured : AcHousingProfileSnapshot{};
        ++g_profile_notice;
        if (!copied) {
            g_latest_profile.schema = AC_HOUSING_PROFILE_SCHEMA;
            g_latest_profile.byte_size = sizeof(g_latest_profile);
        }
        g_have_profile = copied;
        LeaveCriticalSection(&g_capture_lock);
    }

    // Stores a parsed reply; returns true when the reply answers one of the bridge's own
    // queries (its client-side "Guests: ..." dump is then kept out of the UI ring).
    bool StoreAccess(const AcHousingAccessSnapshot& captured, bool copied) {
        if (!g_capture_lock_initialized) return false;
        EnterCriticalSection(&g_capture_lock);
        const bool bridge_owned = g_har_ledger.OnReply(GetTickCount64());
        if (copied) {
            g_latest_access = captured;
            g_have_access = true;
        }
        if (bridge_owned) {
            ++g_bridge_har_reply_serial;
            if (g_har_watch.armed && !g_har_watch.seen &&
                    g_har_watch.target_serial == g_bridge_har_reply_serial) {
                // The answer to the pending action's own query. An unparsed one is kept
                // as unparsed: it must not read as an unchanged answer.
                g_har_watch.seen = true;
                g_har_watch.parsed = copied;
                if (copied) g_har_watch.reply = captured;
            }
        }
        LeaveCriticalSection(&g_capture_lock);
        return bridge_owned;
    }

    bool __cdecl HookedHouseNotice(void* data) {
        AcHousingSnapshot captured{};
        const bool copied = CopyHouseData(reinterpret_cast<uintptr_t>(data), &captured);
        StoreLatest(captured, copied);
        return g_original_notice ? g_original_notice(data) : true;
    }

    void __fastcall HookedHouseProfileNotice(
            void* self, void* edx, uint32_t marker_iid, void* profile) {
        AcHousingProfileSnapshot captured{};
        StoreProfile(captured, CopyHouseProfile(marker_iid,
            reinterpret_cast<uintptr_t>(profile), &captured));
        if (g_original_profile_notice) {
            g_original_profile_notice(self, edx, marker_iid, profile);
        }
    }

    void __fastcall HookedHouseRangeExit(
            void* self, void* edx, uint32_t marker_iid) {
        if (g_capture_lock_initialized) {
            EnterCriticalSection(&g_capture_lock);
            if (g_have_profile && (!marker_iid ||
                    g_latest_profile.marker_iid == marker_iid)) {
                g_latest_profile.flags &= ~AC_HOUSING_PROFILE_ACTIVE;
            }
            LeaveCriticalSection(&g_capture_lock);
        }
        if (g_original_range_exit) g_original_range_exit(self, edx, marker_iid);
    }

    void __fastcall HookedHouseFailedNotice(
            void* self, void* edx, uint32_t error) {
        InterlockedIncrement(&g_native_failure_serial);
        if (g_original_failed_notice) g_original_failed_notice(self, edx, error);
    }

    uint32_t __cdecl HookedHouseStatusDispatch(
            void* queue, void* message, uint32_t size) {
        // 0x0226 is the server's explicit response to HouseQuery when no house is
        // owned (ACE GameEventHouseStatus). Record the valid/complete null state;
        // transaction failures use their separate 0x0259 event.
        __try {
            if (message && IsReadableRange(message, sizeof(uint32_t)) &&
                    *reinterpret_cast<const uint32_t*>(message) == 0x0226u) {
                AcHousingSnapshot captured{};
                StoreLatest(captured, CopyHouseData(0u, &captured));
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        return g_original_status_dispatch
            ? g_original_status_dispatch(queue, message, size) : 0u;
    }

    uint32_t __cdecl HookedHouseAccessDispatch(
            void* queue, void* message, uint32_t size) {
        AcHousingAccessSnapshot captured{};
        bool copied = false;
        __try {
            copied = AcHousingAccessPolicy::ParseUpdateHar(
                message, size, &captured);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            copied = false;
        }
        const bool bridge_owned = StoreAccess(captured, copied);
        if (!g_original_access_dispatch) return 0u;
        if (!bridge_owned) return g_original_access_dispatch(queue, message, size);
        // The client dumps the list to chat on the dispatching thread (HAR_Dump then
        // AddTextToScroll), and the player never asked for this one.
        uint32_t result = 0u;
        AcBridge_BeginQuietSystemText();
        __try {
            result = g_original_access_dispatch(queue, message, size);
        } __finally {
            AcBridge_EndQuietSystemText();
        }
        return result;
    }

    bool SameHouseProperty(AcHousingSnapshot left, AcHousingSnapshot right) {
        left.seq = right.seq = 0u;
        left.generation_lo = right.generation_lo = 0u;
        left.generation_hi = right.generation_hi = 0u;
        left.observed_frame_lo = right.observed_frame_lo = 0u;
        left.observed_frame_hi = right.observed_frame_hi = 0u;
        left.hook_visibility = right.hook_visibility = 0u;
        left.hook_generation_lo = right.hook_generation_lo = 0u;
        left.hook_generation_hi = right.hook_generation_hi = 0u;
        return memcmp(&left, &right, sizeof(left)) == 0;
    }

    void Publish(AcBridgeShared* shared, AcHousingSnapshot* value, uint64_t observed_frame,
            uint32_t hook_count, uint32_t empty_hook_count) {
        const bool property_changed = !g_ever_published ||
            !SameHouseProperty(*value, g_last);
        const bool hooks_changed = !g_ever_published ||
            value->hook_visibility != g_last.hook_visibility ||
            hook_count != g_last_hook_count ||
            empty_hook_count != g_last_empty_hook_count;
        if (!property_changed && !hooks_changed) return;
        if (property_changed) {
            ++g_generation;
            if (!g_generation) ++g_generation;
        }
        if (hooks_changed) {
            ++g_hook_generation;
            if (!g_hook_generation) ++g_hook_generation;
        }
        g_last = *value;
        g_last_hook_count = hook_count;
        g_last_empty_hook_count = empty_hook_count;
        Split64(g_generation, &value->generation_lo, &value->generation_hi);
        Split64(g_hook_generation, &value->hook_generation_lo,
            &value->hook_generation_hi);
        Split64(observed_frame, &value->observed_frame_lo, &value->observed_frame_hi);
        AcHousingSnapshot& destination = shared->housing_extension.snapshot;
        AcBridge_HousingSnapshotBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        AcBridge_HousingSnapshotEnd(&destination);
        g_ever_published = true;
    }

    void PublishProfile(AcBridgeShared* shared,
            AcHousingProfileSnapshot* value, uint32_t notice, uint64_t observed_frame) {
        if (!AcHousingProfilePolicy::ShouldPublishProfile(g_ever_published_profile,
                g_last_profile, g_last_profile_notice, *value, notice)) return;
        g_last_profile = *value;
        g_last_profile_notice = notice;
        ++g_profile_generation;
        if (!g_profile_generation) ++g_profile_generation;
        Split64(g_profile_generation,
            &value->generation_lo, &value->generation_hi);
        Split64(observed_frame, &value->observed_frame_lo, &value->observed_frame_hi);
        AcHousingProfileSnapshot& destination = shared->housing_extension.profile;
        AcBridge_HousingProfileBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        AcBridge_HousingProfileEnd(&destination);
        g_ever_published_profile = true;
    }

    void PublishAccess(AcBridgeShared* shared,
            AcHousingAccessSnapshot* value, uint64_t observed_frame) {
        if (g_ever_published_access &&
                memcmp(value, &g_last_access, sizeof(*value)) == 0) return;
        g_last_access = *value;
        ++g_access_generation;
        if (!g_access_generation) ++g_access_generation;
        Split64(g_access_generation,
            &value->generation_lo, &value->generation_hi);
        Split64(observed_frame,
            &value->observed_frame_lo, &value->observed_frame_hi);
        AcHousingAccessSnapshot& destination = shared->housing_extension.access;
        AcBridge_HousingAccessBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        AcBridge_HousingAccessEnd(&destination);
        g_ever_published_access = true;
    }

    bool RequestAccessSnapshot(uint32_t* out_error = nullptr) {
        HMODULE module = AcClientModule();
        if (!module) {
            if (out_error) *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED;
            return false;
        }
        typedef bool (__cdecl* NoArgFn)();
        bool accepted = false;
        __try {
            accepted = reinterpret_cast<NoArgFn>(
                reinterpret_cast<uintptr_t>(module) + REQUEST_ACCESS_RVA)();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            if (out_error) *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_EXCEPTION;
            return false;
        }
        if (!accepted && out_error)
            *out_error = AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED;
        return accepted;
    }

    // A bridge-owned guest-list query: recorded in the ledger before it is sent (the reply
    // may dispatch on another thread) and withdrawn if the client refuses to send it. A
    // post-action query (watch_reply) also arms the watch for the reply that answers it;
    // out_trusted says whether that reply's ordinal can be trusted.
    bool RequestBridgeAccessSnapshot(uint32_t* out_error,
            bool watch_reply, bool* out_trusted) {
        if (!g_capture_lock_initialized) return RequestAccessSnapshot(out_error);
        const ULONGLONG now = GetTickCount64();
        EnterCriticalSection(&g_capture_lock);
        const uint32_t target = g_bridge_har_reply_serial + g_har_ledger.OnQuerySent(now);
        if (watch_reply) {
            g_har_watch = HarReplyWatch{};
            g_har_watch.armed = true;
            g_har_watch.target_serial = target;
            if (out_trusted) *out_trusted = g_har_ledger.OrdinalsTrusted(now);
        }
        LeaveCriticalSection(&g_capture_lock);
        const bool accepted = RequestAccessSnapshot(out_error);
        if (!accepted) {
            EnterCriticalSection(&g_capture_lock);
            g_har_ledger.OnQueryNotSent();
            if (watch_reply) g_har_watch = HarReplyWatch{};
            LeaveCriticalSection(&g_capture_lock);
        }
        return accepted;
    }

    bool RequestHouseSnapshot() {
        HMODULE module = AcClientModule();
        if (!module) return false;
        typedef bool (__cdecl* NoArgFn)();
        __try {
            return reinterpret_cast<NoArgFn>(
                reinterpret_cast<uintptr_t>(module) + QUERY_HOUSE_RVA)();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

}

void AcBridge_HousingInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    using namespace HousingCapturePrivate;
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_player_epoch = 0u;
    g_last_player_iid = 0u;
    g_player_gap = false;
    g_captured_during_gap = false;
    g_generation = 0u;
    g_hook_generation = 0u;
    g_last_hook_count = 0u;
    g_last_empty_hook_count = 0u;
    g_next_house_query_ms = 0u;
    g_house_query_retry_ms = 1000u;
    g_last = AcHousingSnapshot{};
    g_ever_published = false;
    g_latest = AcHousingSnapshot{};
    g_have_latest = false;
    g_profile_generation = 0u;
    g_last_profile = AcHousingProfileSnapshot{};
    g_ever_published_profile = false;
    g_latest_profile = AcHousingProfileSnapshot{};
    g_have_profile = false;
    g_profile_notice = 0u;
    g_last_profile_notice = 0u;
    g_native_failure_serial = 0;
    g_access_generation = 0u;
    g_last_access = AcHousingAccessSnapshot{};
    g_latest_access = AcHousingAccessSnapshot{};
    g_have_access = false;
    g_ever_published_access = false;
    g_next_access_query_ms = 0u;
    g_access_query_retry_ms = 1000u;
    g_pending = PendingOperation{};
    g_result_publish_seq = 0u;
    g_management_pending = PendingManagementOperation{};
    g_management_result_publish_seq = 0u;
    if (!g_capture_lock_initialized) {
        InitializeCriticalSection(&g_capture_lock);
        g_capture_lock_initialized = true;
    }
    if (!shared || !input_mutex) return;
    const DWORD wait = WaitForSingleObject(input_mutex, 2000u);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        g_input_mutex = nullptr;
        return;
    }
    AcHousingExtension& extension = shared->housing_extension;
    AcHousingSnapshot& snapshot = extension.snapshot;
    g_bridge_epoch = NextNonzero(snapshot.bridge_epoch);
    const bool current = snapshot.schema == AC_HOUSING_SCHEMA &&
        snapshot.byte_size == sizeof(AcHousingSnapshot) &&
        extension.profile.schema == AC_HOUSING_PROFILE_SCHEMA &&
        extension.profile.byte_size == sizeof(AcHousingProfileSnapshot) &&
        extension.mailbox.schema == AC_HOUSING_ACTION_SCHEMA &&
        extension.access.schema == AC_HOUSING_ACCESS_SCHEMA &&
        extension.access.byte_size == sizeof(AcHousingAccessSnapshot) &&
        extension.management_mailbox.schema == AC_HOUSING_MANAGEMENT_SCHEMA;
    const AcHousingActionMailbox retained_mailbox = extension.mailbox;
    const AcHousingActionResult retained_result = extension.result;
    const AcHousingManagementMailbox retained_management =
        extension.management_mailbox;
    const AcHousingManagementResult retained_management_result =
        extension.management_result;
    const uint64_t retained_request_id = Join64(retained_mailbox.request_id_lo,
        retained_mailbox.request_id_hi);
    const bool retained_terminal = current && retained_request_id != 0u &&
          retained_mailbox.accepted_seq != 0u &&
          retained_mailbox.terminal_request_seq == retained_mailbox.accepted_seq &&
          retained_mailbox.terminal_result_seq != 0u &&
          retained_mailbox.terminal_ack_seq != retained_mailbox.terminal_result_seq &&
          retained_result.published_seq == retained_mailbox.terminal_result_seq &&
          retained_result.request_seq == retained_mailbox.terminal_request_seq &&
          Join64(retained_result.request_id_lo, retained_result.request_id_hi) ==
              retained_request_id &&
          retained_result.state == retained_mailbox.terminal_state &&
          (retained_result.flags & AC_HOUSING_ACTION_RESULT_TERMINAL) != 0u;
    const bool abandoned = current && !retained_terminal &&
        retained_request_id != 0u && retained_mailbox.accepted_seq != 0u &&
        (retained_mailbox.dispatch_state == AC_HOUSING_ACTION_STATE_ACCEPTED ||
         retained_mailbox.dispatch_state == AC_HOUSING_ACTION_STATE_PENDING);
    const uint64_t retained_management_request_id = Join64(
        retained_management.request_id_lo, retained_management.request_id_hi);
    const bool retained_management_terminal = current &&
        retained_management_request_id != 0u &&
        retained_management.accepted_seq != 0u &&
        retained_management.terminal_request_seq ==
            retained_management.accepted_seq &&
        retained_management.terminal_result_seq != 0u &&
        retained_management.terminal_ack_seq !=
            retained_management.terminal_result_seq &&
        retained_management_result.published_seq ==
            retained_management.terminal_result_seq &&
        retained_management_result.request_seq ==
            retained_management.terminal_request_seq &&
        Join64(retained_management_result.request_id_lo,
            retained_management_result.request_id_hi) ==
            retained_management_request_id &&
        retained_management_result.state ==
            retained_management.terminal_state &&
        (retained_management_result.flags &
            AC_HOUSING_ACTION_RESULT_TERMINAL) != 0u;
    const bool abandoned_management = current &&
        !retained_management_terminal &&
        retained_management_request_id != 0u &&
        retained_management.accepted_seq != 0u &&
        (retained_management.dispatch_state == AC_HOUSING_ACTION_STATE_ACCEPTED ||
         retained_management.dispatch_state == AC_HOUSING_ACTION_STATE_PENDING);
    memset(&extension, 0, sizeof(extension));
    snapshot.schema = AC_HOUSING_SCHEMA;
    snapshot.byte_size = sizeof(snapshot);
    snapshot.bridge_epoch = g_bridge_epoch;
    extension.profile.schema = AC_HOUSING_PROFILE_SCHEMA;
    extension.profile.byte_size = sizeof(AcHousingProfileSnapshot);
    extension.profile.bridge_epoch = g_bridge_epoch;
    extension.mailbox.schema = AC_HOUSING_ACTION_SCHEMA;
    extension.mailbox.bridge_epoch = g_bridge_epoch;
    extension.access.schema = AC_HOUSING_ACCESS_SCHEMA;
    extension.access.byte_size = sizeof(AcHousingAccessSnapshot);
    extension.access.bridge_epoch = g_bridge_epoch;
    extension.management_mailbox.schema = AC_HOUSING_MANAGEMENT_SCHEMA;
    extension.management_mailbox.bridge_epoch = g_bridge_epoch;
    if (retained_terminal) {
        extension.mailbox = retained_mailbox;
        extension.result = retained_result;
        g_result_publish_seq = retained_result.published_seq;
    } else if (abandoned) {
        extension.mailbox = retained_mailbox;
        extension.mailbox.bridge_epoch = g_bridge_epoch;
        g_result_publish_seq = retained_result.published_seq;
        PublishActionResult(extension.mailbox, retained_mailbox.accepted_seq,
            retained_mailbox.action, retained_mailbox.marker_iid,
            retained_mailbox.request_id_lo, retained_mailbox.request_id_hi,
            AC_HOUSING_ACTION_STATE_INDETERMINATE,
            AC_HOUSING_ACTION_ERROR_BRIDGE_RESTARTED, 0u,
            Join64(retained_mailbox.expected_profile_generation_lo,
                retained_mailbox.expected_profile_generation_hi));
    }
    if (retained_management_terminal) {
        extension.management_mailbox = retained_management;
        extension.management_result = retained_management_result;
        g_management_result_publish_seq =
            retained_management_result.published_seq;
    } else if (abandoned_management) {
        extension.management_mailbox = retained_management;
        extension.management_mailbox.bridge_epoch = g_bridge_epoch;
        g_management_result_publish_seq =
            retained_management_result.published_seq;
        PublishManagementResult(extension.management_mailbox,
            retained_management.accepted_seq, retained_management.action,
            retained_management.request_id_lo,
            retained_management.request_id_hi,
            AC_HOUSING_ACTION_STATE_INDETERMINATE,
            AC_HOUSING_ACTION_ERROR_BRIDGE_RESTARTED, 0u,
            Join64(retained_management.expected_access_generation_lo,
                retained_management.expected_access_generation_hi));
    }
    ReleaseMutex(input_mutex);
}

void AcBridge_HousingShutdown() {
    using namespace HousingCapturePrivate;
    g_shared = nullptr;
    g_input_mutex = nullptr;
    g_pending = PendingOperation{};
    g_management_pending = PendingManagementOperation{};
    if (g_capture_lock_initialized) {
        DeleteCriticalSection(&g_capture_lock);
        g_capture_lock_initialized = false;
    }
}

bool AcBridge_InstallHousingHook() {
    using namespace HousingCapturePrivate;
    HMODULE module = AcClientModule();
    if (!module || g_original_notice || g_original_status_dispatch ||
            g_original_access_dispatch ||
            g_original_profile_notice || g_original_range_exit ||
            g_original_failed_notice) {
        return module != nullptr && g_original_notice != nullptr &&
            g_original_status_dispatch != nullptr &&
            g_original_access_dispatch != nullptr &&
            g_original_profile_notice != nullptr &&
            g_original_range_exit != nullptr &&
            g_original_failed_notice != nullptr;
    }
    g_notice_target = reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(module) + HOUSE_NOTICE_RVA);
    if (MH_CreateHook(g_notice_target, &HookedHouseNotice,
            reinterpret_cast<LPVOID*>(&g_original_notice)) != MH_OK) {
        g_notice_target = nullptr;
        return false;
    }
    if (MH_EnableHook(g_notice_target) != MH_OK) {
        MH_RemoveHook(g_notice_target);
        g_notice_target = nullptr;
        g_original_notice = nullptr;
        return false;
    }
    g_status_dispatch_target = reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(module) + HOUSE_STATUS_DISPATCH_RVA);
    if (MH_CreateHook(g_status_dispatch_target, &HookedHouseStatusDispatch,
            reinterpret_cast<LPVOID*>(&g_original_status_dispatch)) != MH_OK ||
            MH_EnableHook(g_status_dispatch_target) != MH_OK) {
        if (g_status_dispatch_target) {
            MH_DisableHook(g_status_dispatch_target);
            MH_RemoveHook(g_status_dispatch_target);
        }
        g_status_dispatch_target = nullptr;
        g_original_status_dispatch = nullptr;
        MH_DisableHook(g_notice_target);
        MH_RemoveHook(g_notice_target);
        g_notice_target = nullptr;
        g_original_notice = nullptr;
        return false;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    g_access_dispatch_target = reinterpret_cast<void*>(
        base + HOUSE_ACCESS_DISPATCH_RVA);
    if (MH_CreateHook(g_access_dispatch_target, &HookedHouseAccessDispatch,
            reinterpret_cast<LPVOID*>(&g_original_access_dispatch)) != MH_OK ||
            MH_EnableHook(g_access_dispatch_target) != MH_OK) {
        AcBridge_RemoveHousingHook();
        return false;
    }
    g_profile_notice_target = reinterpret_cast<void*>(base + HOUSE_PROFILE_NOTICE_RVA);
    if (MH_CreateHook(g_profile_notice_target, &HookedHouseProfileNotice,
            reinterpret_cast<LPVOID*>(&g_original_profile_notice)) != MH_OK ||
            MH_EnableHook(g_profile_notice_target) != MH_OK) {
        AcBridge_RemoveHousingHook();
        return false;
    }
    g_range_exit_target = reinterpret_cast<void*>(base + HOUSE_RANGE_EXIT_RVA);
    if (MH_CreateHook(g_range_exit_target, &HookedHouseRangeExit,
            reinterpret_cast<LPVOID*>(&g_original_range_exit)) != MH_OK ||
            MH_EnableHook(g_range_exit_target) != MH_OK) {
        AcBridge_RemoveHousingHook();
        return false;
    }
    g_failed_notice_target = reinterpret_cast<void*>(base + HOUSE_FAILED_NOTICE_RVA);
    if (MH_CreateHook(g_failed_notice_target, &HookedHouseFailedNotice,
            reinterpret_cast<LPVOID*>(&g_original_failed_notice)) != MH_OK ||
            MH_EnableHook(g_failed_notice_target) != MH_OK) {
        AcBridge_RemoveHousingHook();
        return false;
    }
    return true;
}

void AcBridge_RemoveHousingHook() {
    using namespace HousingCapturePrivate;
    if (g_failed_notice_target) {
        MH_DisableHook(g_failed_notice_target);
        MH_RemoveHook(g_failed_notice_target);
        g_failed_notice_target = nullptr;
        g_original_failed_notice = nullptr;
    }
    if (g_range_exit_target) {
        MH_DisableHook(g_range_exit_target);
        MH_RemoveHook(g_range_exit_target);
        g_range_exit_target = nullptr;
        g_original_range_exit = nullptr;
    }
    if (g_profile_notice_target) {
        MH_DisableHook(g_profile_notice_target);
        MH_RemoveHook(g_profile_notice_target);
        g_profile_notice_target = nullptr;
        g_original_profile_notice = nullptr;
    }
    if (g_access_dispatch_target) {
        MH_DisableHook(g_access_dispatch_target);
        MH_RemoveHook(g_access_dispatch_target);
        g_access_dispatch_target = nullptr;
        g_original_access_dispatch = nullptr;
    }
    if (g_status_dispatch_target) {
        MH_DisableHook(g_status_dispatch_target);
        MH_RemoveHook(g_status_dispatch_target);
        g_status_dispatch_target = nullptr;
        g_original_status_dispatch = nullptr;
    }
    if (g_notice_target) {
        MH_DisableHook(g_notice_target);
        MH_RemoveHook(g_notice_target);
        g_notice_target = nullptr;
        g_original_notice = nullptr;
    }
}

void AcBridge_UpdateHousing(
        AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame) {
    using namespace HousingCapturePrivate;
    if (!shared || shared != g_shared) return;
    if (player_iid == 0u) {
        // Object discovery can transiently lose the player during a load. Preserve
        // the last authoritative capture and let UE's in-world identity gate hide it.
        if (g_last_player_iid != 0u && g_capture_lock_initialized) {
            EnterCriticalSection(&g_capture_lock);
            if (!g_player_gap) {
                g_player_gap = true;
                g_captured_during_gap = false;
            }
            LeaveCriticalSection(&g_capture_lock);
        }
        AcHousingSnapshot unavailable{};
        unavailable.schema = AC_HOUSING_SCHEMA;
        unavailable.byte_size = sizeof(unavailable);
        unavailable.bridge_epoch = g_bridge_epoch;
        unavailable.player_epoch = g_player_epoch;
        Publish(shared, &unavailable, observed_frame, 0u, 0u);
        AcHousingProfileSnapshot profile_unavailable{};
        profile_unavailable.schema = AC_HOUSING_PROFILE_SCHEMA;
        profile_unavailable.byte_size = sizeof(profile_unavailable);
        profile_unavailable.bridge_epoch = g_bridge_epoch;
        profile_unavailable.player_epoch = g_player_epoch;
        PublishProfile(shared, &profile_unavailable, g_last_profile_notice, observed_frame);
        AcHousingAccessSnapshot access_unavailable{};
        access_unavailable.schema = AC_HOUSING_ACCESS_SCHEMA;
        access_unavailable.byte_size = sizeof(access_unavailable);
        access_unavailable.bridge_epoch = g_bridge_epoch;
        access_unavailable.player_epoch = g_player_epoch;
        PublishAccess(shared, &access_unavailable, observed_frame);
        return;
    }
    if (player_iid != g_last_player_iid) {
        // HouseData can arrive during login before the world walk has discovered the
        // player's IID. Preserve a capture from that zero-player gap when binding the
        // new player; otherwise a real nonzero player switch drops the old state.
        const bool had_player = g_last_player_iid != 0u;
        g_last_player_iid = player_iid;
        g_player_epoch = NextNonzero(g_player_epoch);
        if (g_capture_lock_initialized) {
            EnterCriticalSection(&g_capture_lock);
            // Login can deliver housing during the zero-player gap, before object
            // discovery binds the new IID. Preserve only that freshly captured state.
            // HouseData carries no owning-player IID, so this relies on the observed
            // protocol ordering documented in re/offsets/housing.md.
            if (had_player && !(g_player_gap && g_captured_during_gap)) {
                g_have_latest = false;
            }
            if (had_player) g_have_profile = false;
            if (had_player) g_have_access = false;
            g_next_access_query_ms = 0u;
            g_access_query_retry_ms = 1000u;
            g_next_house_query_ms = 0u;
            g_house_query_retry_ms = 1000u;
            g_player_gap = false;
            g_captured_during_gap = false;
            LeaveCriticalSection(&g_capture_lock);
        }
    } else if (g_player_gap && g_capture_lock_initialized) {
        EnterCriticalSection(&g_capture_lock);
        g_player_gap = false;
        g_captured_during_gap = false;
        LeaveCriticalSection(&g_capture_lock);
    }
    const ULONGLONG now = GetTickCount64();
    if (now >= g_next_house_query_ms) {
        g_next_house_query_ms = now + QueryRetryDelay(
            RequestHouseSnapshot(), &g_house_query_retry_ms);
    }
    AcHousingSnapshot next{};
    if (!Gather(player_iid, &next)) {
        next = AcHousingSnapshot{};
        next.schema = AC_HOUSING_SCHEMA;
        next.byte_size = sizeof(next);
        next.bridge_epoch = g_bridge_epoch;
        next.player_epoch = g_player_epoch;
        next.player_iid = player_iid;
    }
    uint32_t hook_count = 0u;
    uint32_t empty_hook_count = 0u;
    CopyHookVisibility(shared, player_iid, &next, &hook_count,
        &empty_hook_count);
    Publish(shared, &next, observed_frame, hook_count, empty_hook_count);
    if ((next.flags & (AC_HOUSING_VALID | AC_HOUSING_COMPLETE |
            AC_HOUSING_HAS_HOUSE)) ==
            (AC_HOUSING_VALID | AC_HOUSING_COMPLETE |
             AC_HOUSING_HAS_HOUSE)) {
        const ULONGLONG access_now = GetTickCount64();
        if (access_now >= g_next_access_query_ms) {
            g_next_access_query_ms = access_now + QueryRetryDelay(
                RequestBridgeAccessSnapshot(), &g_access_query_retry_ms);
        }
    } else if ((next.flags & (AC_HOUSING_VALID | AC_HOUSING_COMPLETE)) ==
            (AC_HOUSING_VALID | AC_HOUSING_COMPLETE) &&
            (next.flags & AC_HOUSING_HAS_HOUSE) == 0u) {
        if (g_capture_lock_initialized) {
            EnterCriticalSection(&g_capture_lock);
            g_have_access = false;
            LeaveCriticalSection(&g_capture_lock);
        }
        g_next_access_query_ms = 0u;
        g_access_query_retry_ms = 1000u;
    }
    AcHousingProfileSnapshot profile{};
    profile.schema = AC_HOUSING_PROFILE_SCHEMA;
    profile.byte_size = sizeof(profile);
    profile.bridge_epoch = g_bridge_epoch;
    profile.player_epoch = g_player_epoch;
    profile.player_iid = player_iid;
    uint32_t profile_notice = g_last_profile_notice;
    if (g_capture_lock_initialized) {
        EnterCriticalSection(&g_capture_lock);
        if (g_have_profile) profile = g_latest_profile;
        profile_notice = g_profile_notice;
        LeaveCriticalSection(&g_capture_lock);
    }
    profile.bridge_epoch = g_bridge_epoch;
    profile.player_epoch = g_player_epoch;
    profile.player_iid = player_iid;
    PublishProfile(shared, &profile, profile_notice, observed_frame);
    AcHousingAccessSnapshot access{};
    access.schema = AC_HOUSING_ACCESS_SCHEMA;
    access.byte_size = sizeof(access);
    access.bridge_epoch = g_bridge_epoch;
    access.player_epoch = g_player_epoch;
    access.player_iid = player_iid;
    if (g_capture_lock_initialized) {
        EnterCriticalSection(&g_capture_lock);
        if (g_have_access) access = g_latest_access;
        g_published_har_watch = g_har_watch;
        LeaveCriticalSection(&g_capture_lock);
    }
    access.bridge_epoch = g_bridge_epoch;
    access.player_epoch = g_player_epoch;
    access.player_iid = player_iid;
    PublishAccess(shared, &access, observed_frame);
    TickActions(player_iid);
    TickManagement();
}
