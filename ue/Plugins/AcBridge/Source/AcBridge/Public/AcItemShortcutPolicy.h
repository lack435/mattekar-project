// AcItemShortcutPolicy.h -- portable ADR 0017 P8 UI recovery policy.
#pragma once

#include <stdint.h>

static constexpr uint32_t AC_ITEM_SHORTCUT_UI_MAX_RETRIES = 3u;

enum class EAcItemShortcutPendingEvent : uint8_t {
    Published,
    DeadlineExpired,
    MatchingTerminalResult,
    ContextEpochChanged,
};

struct FAcItemShortcutPendingPolicyState {
    bool owns_request;
    bool reconciling;
    uint8_t workflow_stage;
};

static inline FAcItemShortcutPendingPolicyState
AcItemShortcutReducePendingRequest(
        FAcItemShortcutPendingPolicyState state,
        EAcItemShortcutPendingEvent event) {
    switch (event) {
    case EAcItemShortcutPendingEvent::Published:
        return {true, false, state.workflow_stage};
    case EAcItemShortcutPendingEvent::DeadlineExpired:
        return state.owns_request
            ? FAcItemShortcutPendingPolicyState{
                true, true, state.workflow_stage}
            : state;
    case EAcItemShortcutPendingEvent::MatchingTerminalResult:
        return {false, false, state.workflow_stage};
    case EAcItemShortcutPendingEvent::ContextEpochChanged:
        return {false, false, 0u};
    }
    return state;
}

static inline bool AcItemShortcutResultMatchesPending(
        uint64_t pending_request_id, uint64_t result_request_id) {
    return pending_request_id != 0u &&
        pending_request_id == result_request_id;
}

static inline bool AcItemShortcutContextEpochChanged(
        uint32_t last_bridge_epoch, uint32_t last_player_iid,
        uint32_t bridge_epoch, uint32_t player_iid) {
    const bool bridge_changed =
        last_bridge_epoch != 0u && bridge_epoch != 0u &&
        last_bridge_epoch != bridge_epoch;
    const bool player_changed =
        last_player_iid != 0u && player_iid != 0u &&
        last_player_iid != player_iid;
    return bridge_changed || player_changed;
}

static inline bool AcItemShortcutDeadlineExpired(
        double now, double deadline) {
    return deadline > 0.0 && now > deadline;
}

static inline bool AcItemShortcutRetryExhausted(uint32_t attempts) {
    return attempts >= AC_ITEM_SHORTCUT_UI_MAX_RETRIES;
}

static inline double AcItemShortcutRetryDelaySeconds(uint32_t attempts) {
    return 0.25 * static_cast<double>(attempts);
}
