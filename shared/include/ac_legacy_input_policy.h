// ac_legacy_input_policy.h -- portable ADR 0022 ordered-input ring policy.
#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

static inline uint32_t AcLegacyInput_QueueDepth(uint32_t write_seq,
                                                uint32_t read_seq) {
    return write_seq - read_seq;
}

static inline int AcLegacyInput_CanPublish(uint32_t write_seq,
                                           uint32_t read_seq) {
    return AcLegacyInput_QueueDepth(write_seq, read_seq) <
        AC_LEGACY_INPUT_CAPACITY;
}

static inline uint32_t AcLegacyInput_NextSequence(uint32_t write_seq) {
    return write_seq + 1u;
}

static inline uint32_t AcLegacyInput_SlotIndex(uint32_t sequence) {
    return (sequence - 1u) % AC_LEGACY_INPUT_CAPACITY;
}

static inline int AcLegacyInput_IsWindowMessageAllowed(uint32_t message) {
    switch (message) {
    case 0x001Fu: // WM_CANCELMODE
    case 0x0100u: // WM_KEYDOWN
    case 0x0101u: // WM_KEYUP
    case 0x0102u: // WM_CHAR
    case 0x0104u: // WM_SYSKEYDOWN
    case 0x0105u: // WM_SYSKEYUP
    case 0x0106u: // WM_SYSCHAR
    case 0x010Du: // WM_IME_STARTCOMPOSITION
    case 0x010Eu: // WM_IME_ENDCOMPOSITION
    case 0x010Fu: // WM_IME_COMPOSITION
    case 0x0200u: // WM_MOUSEMOVE
    case 0x0201u: // WM_LBUTTONDOWN
    case 0x0202u: // WM_LBUTTONUP
    case 0x0203u: // WM_LBUTTONDBLCLK
    case 0x0204u: // WM_RBUTTONDOWN
    case 0x0205u: // WM_RBUTTONUP
    case 0x0206u: // WM_RBUTTONDBLCLK
    case 0x0207u: // WM_MBUTTONDOWN
    case 0x0208u: // WM_MBUTTONUP
    case 0x0209u: // WM_MBUTTONDBLCLK
    case 0x020Au: // WM_MOUSEWHEEL
    case 0x0286u: // WM_IME_CHAR
        return 1;
    default:
        return 0;
    }
}

static inline int AcLegacyInput_ValidateEvent(
        const AcLegacyInputEvent* event, uint32_t expected_sequence,
        uint32_t expected_epoch, uint32_t expected_generation) {
    if (!event || event->sequence != expected_sequence ||
        expected_epoch == 0u || event->mode_generation == 0u ||
        event->bridge_epoch != expected_epoch ||
        event->ime_count > AC_LEGACY_INPUT_IME_CAPACITY ||
        event->_ime_reserved != 0u ||
        (event->flags & ~(AC_LEGACY_INPUT_EVENT_RESERVED_TOGGLE |
                          AC_LEGACY_INPUT_EVENT_REPEAT |
                          AC_LEGACY_INPUT_EVENT_SYNTHETIC |
                          AC_LEGACY_INPUT_EVENT_HARD_RELEASE)) != 0u) {
        return 0;
    }
    if (expected_generation != 0u &&
        event->mode_generation != expected_generation &&
        (int32_t)(event->mode_generation - expected_generation) <= 0) {
        return 0;
    }
    if ((event->flags & AC_LEGACY_INPUT_EVENT_HARD_RELEASE) != 0u &&
        event->type != AC_LEGACY_INPUT_RELEASE_ALL) {
        return 0;
    }
    if (event->ime_count == 0u) {
        if (event->ime_flags != 0u) return 0;
    } else if (event->ime_flags != AC_LEGACY_INPUT_IME_COMPSTR &&
               event->ime_flags != AC_LEGACY_INPUT_IME_RESULTSTR) {
        return 0;
    }
    if (event->type == AC_LEGACY_INPUT_WINDOW) {
        return AcLegacyInput_IsWindowMessageAllowed(event->message) &&
            (event->ime_count == 0u || event->message == 0x010Fu);
    }
    if (event->type == AC_LEGACY_INPUT_MOUSE_LOOK ||
        event->type == AC_LEGACY_INPUT_RELEASE_ALL) {
        return event->message == 0u && event->wparam == 0u &&
            event->lparam == 0u && event->ime_count == 0u;
    }
    return 0;
}

static inline int AcLegacyInput_ValidateResult(
        const AcLegacyInputResult* result, uint32_t expected_sequence,
        uint32_t expected_epoch, uint32_t expected_generation) {
    if (!result || result->sequence == 0u ||
        result->sequence != expected_sequence ||
        result->bridge_epoch != expected_epoch ||
        result->mode_generation != expected_generation ||
        result->_reserved != 0u ||
        (result->flags & ~(AC_LEGACY_INPUT_RESULT_FLAG_CLIENT_REACHED |
                           AC_LEGACY_INPUT_RESULT_FLAG_KEY_HIT |
                           AC_LEGACY_INPUT_RESULT_FLAG_KEY_HIT_CONSUMED |
                           AC_LEGACY_INPUT_RESULT_FLAG_TEXT_MODE |
                           AC_LEGACY_INPUT_RESULT_FLAG_ACTION_SEEN |
                           AC_LEGACY_INPUT_RESULT_FLAG_PLUGIN_CONSUMED |
                           AC_LEGACY_INPUT_RESULT_FLAG_FAIL_OPEN |
                           AC_LEGACY_INPUT_RESULT_FLAG_IME_UNAVAILABLE)) != 0u) {
        return 0;
    }
    return result->status >= AC_LEGACY_INPUT_RESULT_CONSUMED &&
        result->status <= AC_LEGACY_INPUT_RESULT_FAILED;
}
