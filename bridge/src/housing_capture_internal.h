// housing_capture_internal.h -- what the housing_capture*.cpp units share: the
// live-verified client layout (RVAs and struct sizes), the pending-operation records,
// the capture state housing_capture.cpp owns that the action units read, and the
// cross-unit entry points. Internal to housing capture; the public surface is
// housing_capture.h.
#pragma once
#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include "ac_bridge_protocol.h"
#include "housing_access_policy.h"

namespace HousingCapturePrivate {
    const uint32_t HOUSE_NOTICE_RVA = 0x2AC070u;
    const uint32_t HOUSE_STATUS_DISPATCH_RVA = 0x2AB280u;
    const uint32_t HOUSE_ACCESS_DISPATCH_RVA = 0x2AB2E0u;
    const uint32_t HOUSE_PROFILE_NOTICE_RVA = 0x0C9C30u;
    const uint32_t HOUSE_RANGE_EXIT_RVA = 0x0C88A0u;
    const uint32_t HOUSE_FAILED_NOTICE_RVA = 0x0C8BB0u;
    const uint32_t BUY_HOUSE_RVA = 0x2AB600u;
    const uint32_t RENT_HOUSE_RVA = 0x2ABBE0u;
    const uint32_t PACKABLE_LIST_INSERT_TAIL_RVA = 0x08BD40u;
    const uint32_t PACKABLE_LIST_FLUSH_RVA = 0x08BC30u;
    const uint32_t PACKABLE_LIST_VTABLE_RVA = 0x3A4ED0u;
    const uint32_t GET_WEENIE_OBJECT_RVA = 0x1583F0u;
    const uint32_t REQUEST_ACCESS_RVA = 0x2ABCD0u;
    const uint32_t QUERY_HOUSE_RVA = 0x2AB960u;
    const uint32_t SET_OPEN_RVA = 0x2ABE30u;
    const uint32_t ADD_GUEST_RVA = 0x2AC1C0u;
    const uint32_t REMOVE_GUEST_RVA = 0x2AC440u;
    const uint32_t SET_GUEST_STORAGE_RVA = 0x2AC340u;
    const uint32_t SET_ALLEGIANCE_GUEST_RVA = 0x2AB7C0u;
    const uint32_t SET_ALLEGIANCE_STORAGE_RVA = 0x2AB890u;
    const uint32_t RECALL_HOUSE_RVA = 0x2ABF00u;
    const uint32_t RECALL_MANSION_RVA = 0x2ABF90u;
    const uint32_t REMOVE_ALL_GUESTS_RVA = 0x2ABAC0u;
    const uint32_t REMOVE_ALL_STORAGE_RVA = 0x2ABB50u;
    const uint32_t ABANDON_HOUSE_RVA = 0x2AB450u;
    const uint32_t SET_HOOKS_VISIBILITY_RVA = 0x2ABD60u;
    // CM_House::Event_BootSpecificHouseGuest / Event_BootEveryone (re/offsets/housing.md;
    // probed live, #2115).
    const uint32_t BOOT_PLAYER_RVA = 0x2AC280u;
    const uint32_t BOOT_ALL_RVA = 0x2AB570u;
    const uint32_t HOUSE_DATA_SIZE = 0x7Cu;
    const uint32_t HOUSE_PROFILE_SIZE = 0x4Cu;
    const uint32_t PAYMENT_NODE_SIZE = 0x20u;
    const uint32_t PSTRING_TEXT_OFFSET = 0x14u;

    // Under g_capture_lock: the bridge's own outstanding guest-list queries, how many
    // UpdateHAR replies answered them, and the one reply a pending access action waits for
    // (the answer to its post-action query) as it arrived. The tick copies the watched
    // reply with the access snapshot it publishes (g_published_har_watch, tick thread only).
    struct HarReplyWatch {
        bool armed;
        uint32_t target_serial;
        bool seen;
        bool parsed;
        AcHousingAccessSnapshot reply;
    };

    struct PendingOperation {
        bool active;
        uint32_t request_seq;
        uint32_t action;
        uint32_t marker_iid;
        uint32_t request_id_lo;
        uint32_t request_id_hi;
        uint64_t expected_generation;
        uint32_t initial_paid[AC_HOUSING_MAX_PAYMENTS];
        uint32_t initial_wcid[AC_HOUSING_MAX_PAYMENTS];
        uint32_t initial_count;
        LONG initial_failure_serial;
        uint32_t native_error;
        ULONGLONG deadline_ms;
    };

    struct PendingManagementOperation {
        bool active;
        uint32_t request_seq;
        uint32_t action;
        uint32_t value;
        uint32_t request_id_lo;
        uint32_t request_id_hi;
        uint64_t expected_access_generation;
        uint64_t expected_house_generation;
        uint64_t expected_hook_generation;
        uint32_t initial_hook_count;
        uint32_t initial_empty_hook_count;
        char name[AC_HOUSING_GUEST_NAME_MAX];
        LONG initial_failure_serial;
        uint32_t native_error;
        ULONGLONG deadline_ms;
        // The newest post-action query was sent while reply ordinals could be trusted.
        bool reply_target_trusted;
        // Re-queries after an unchanged answer (ACE can answer before its save lands).
        AcHousingAccessPolicy::AccessMutationFollowUp follow_up;
    };

    // Capture state owned by housing_capture.cpp.
    extern AcBridgeShared* g_shared;
    extern uint32_t g_bridge_epoch;
    extern uint32_t g_player_epoch;
    extern uint64_t g_generation;
    extern uint64_t g_hook_generation;
    extern uint32_t g_last_hook_count;
    extern uint32_t g_last_empty_hook_count;
    extern ULONGLONG g_next_house_query_ms;
    extern uint32_t g_house_query_retry_ms;
    extern AcHousingSnapshot g_last;
    extern uint64_t g_profile_generation;
    extern AcHousingProfileSnapshot g_last_profile;
    extern volatile LONG g_native_failure_serial;
    extern uint64_t g_access_generation;
    extern AcHousingAccessSnapshot g_last_access;
    extern HarReplyWatch g_published_har_watch;
    uint32_t NextNonzero(uint32_t value);
    void Split64(uint64_t value, uint32_t* lo, uint32_t* hi);
    uint64_t Join64(uint32_t lo, uint32_t hi);
    bool LockInput();
    void UnlockInput();
    bool RequestBridgeAccessSnapshot(uint32_t* out_error = nullptr,
            bool watch_reply = false, bool* out_trusted = nullptr);
    bool RequestHouseSnapshot();

    // housing_capture_readers.cpp
    bool IsReadableRange(const void* address, size_t size);
    bool CopyHouseData(uintptr_t house, AcHousingSnapshot* out);
    bool CopyHouseProfile(uint32_t marker_iid, uintptr_t profile,
            AcHousingProfileSnapshot* out);

    // housing_capture_actions.cpp
    extern PendingOperation g_pending;
    extern uint32_t g_result_publish_seq;
    void PublishActionResult(AcHousingActionMailbox& mailbox,
            uint32_t request_seq, uint32_t action, uint32_t marker_iid,
            uint32_t request_id_lo, uint32_t request_id_hi,
            uint32_t state, uint32_t error, uint32_t flags,
            uint64_t generation);
    void TickActions(uint32_t player_iid);

    // housing_capture_management.cpp
    extern PendingManagementOperation g_management_pending;
    extern uint32_t g_management_result_publish_seq;
    void CopyHookVisibility(const AcBridgeShared* shared, uint32_t player_iid,
            AcHousingSnapshot* snapshot, uint32_t* out_hook_count,
            uint32_t* out_empty_hook_count);
    void PublishManagementResult(AcHousingManagementMailbox& mailbox,
            uint32_t request_seq, uint32_t action,
            uint32_t request_id_lo, uint32_t request_id_hi,
            uint32_t state, uint32_t error, uint32_t flags,
            uint64_t generation);
    void TickManagement();
}
