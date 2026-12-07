// player_option_channel.h -- ADR 0021 P4 transport policy.
#pragma once

#include "ac_bridge_protocol.h"

static inline uint32_t AcBridge_PlayerOptionSupportedLow() {
    return AC_PLAYER_OPTION_SUPPORTED_LO;
}

static inline uint32_t AcBridge_PlayerOptionSupportedHigh() {
    return AC_PLAYER_OPTION_SUPPORTED_HI;
}

static inline bool AcBridge_PlayerOptionSupported(uint32_t option_id) {
    if (option_id >= AC_PLAYER_OPTION_COUNT) return false;
    return option_id < 32u
        ? (AC_PLAYER_OPTION_SUPPORTED_LO & (1u << option_id)) != 0u
        : (AC_PLAYER_OPTION_SUPPORTED_HI & (1u << (option_id - 32u))) != 0u;
}

// Whether the client's own option setter sends the change to the server (PlayerOptionChangedEvent
// 0x0005, from its change callback): retail's immediate options (re/wire/player-state-actions.md,
// "Character options"). Every other option only marks the player module dirty; retail's Options
// page Apply sends the whole module (CharacterOptionsEvent 0x01A1), and the bridge does the same.
static inline bool AcBridge_PlayerOptionSetterSends(uint32_t option_id) {
    switch (option_id) {
    case 0u: case 1u: case 2u: case 15u: case 16u: case 17u: case 18u:
    case 25u: case 27u: case 35u: case 36u: case 37u: case 38u: case 39u:
    case 42u: case 43u: case 46u: case 47u: case 49u: case 50u: case 51u: case 52u:
        return true;
    default:
        return false;
    }
}

static inline bool AcBridge_PlayerOptionBit(
        uint32_t low, uint32_t high, uint32_t option_id) {
    if (option_id >= AC_PLAYER_OPTION_COUNT) return false;
    return option_id < 32u
        ? (low & (1u << option_id)) != 0u
        : (high & (1u << (option_id - 32u))) != 0u;
}

static inline uint64_t AcBridge_PlayerOptionGeneration(
        const AcPlayerOptionSnapshot& snapshot) {
    return static_cast<uint64_t>(snapshot.generation_lo) |
        (static_cast<uint64_t>(snapshot.generation_hi) << 32);
}

static inline bool AcBridge_PlayerOptionSnapshotReady(
        const AcPlayerOptionSnapshot& snapshot) {
    return snapshot.schema == AC_PLAYER_OPTION_SCHEMA &&
        snapshot.byte_size == sizeof(AcPlayerOptionSnapshot) &&
        snapshot.flags == (AC_PLAYER_OPTION_SNAPSHOT_VALID |
            AC_PLAYER_OPTION_SNAPSHOT_COMPLETE) &&
        snapshot.bridge_epoch != 0u && snapshot.player_epoch != 0u &&
        snapshot.player_iid != 0u &&
        AcBridge_PlayerOptionGeneration(snapshot) != 0u &&
        snapshot.supported_lo == AcBridge_PlayerOptionSupportedLow() &&
        snapshot.supported_hi == AcBridge_PlayerOptionSupportedHigh();
}

static inline bool AcBridge_PlayerOptionIdentityChanged(
        const AcPlayerOptionSnapshot& next,
        const AcPlayerOptionSnapshot& previous) {
    return next.schema != previous.schema ||
        next.byte_size != previous.byte_size ||
        next.flags != previous.flags ||
        next.bridge_epoch != previous.bridge_epoch ||
        next.player_epoch != previous.player_epoch ||
        next.player_iid != previous.player_iid ||
        next.supported_lo != previous.supported_lo ||
        next.supported_hi != previous.supported_hi ||
        next.values_lo != previous.values_lo ||
        next.values_hi != previous.values_hi ||
        next.defaults_lo != previous.defaults_lo ||
        next.defaults_hi != previous.defaults_hi;
}

static inline uint32_t AcBridge_PlayerOptionRequestError(
        const AcPlayerOptionSnapshot& snapshot,
        const AcPlayerOptionMailbox& request) {
    if (request.schema != AC_PLAYER_OPTION_MAILBOX_SCHEMA ||
        (request.request_id_lo == 0u && request.request_id_hi == 0u) ||
        request.desired_value > 1u || request.option_id >= AC_PLAYER_OPTION_COUNT ||
        request._reserved[0] != 0u || request._reserved[1] != 0u) {
        return AC_PLAYER_OPTION_ERROR_INVALID_REQUEST;
    }
    if (!AcBridge_PlayerOptionSnapshotReady(snapshot)) {
        return AC_PLAYER_OPTION_ERROR_NATIVE_NOT_READY;
    }
    if (request.bridge_epoch != snapshot.bridge_epoch) {
        return AC_PLAYER_OPTION_ERROR_STALE_EPOCH;
    }
    if (request.player_epoch != snapshot.player_epoch ||
        request.player_iid == 0u || request.player_iid != snapshot.player_iid) {
        return AC_PLAYER_OPTION_ERROR_STALE_PLAYER;
    }
    if (request.expected_generation_lo != snapshot.generation_lo ||
        request.expected_generation_hi != snapshot.generation_hi) {
        return AC_PLAYER_OPTION_ERROR_STALE_GENERATION;
    }
    if (!AcBridge_PlayerOptionSupported(request.option_id) ||
        !AcBridge_PlayerOptionBit(
            snapshot.supported_lo, snapshot.supported_hi,
            request.option_id)) {
        return AC_PLAYER_OPTION_ERROR_UNSUPPORTED;
    }
    return AC_PLAYER_OPTION_ERROR_NONE;
}

static inline bool AcBridge_PlayerOptionDeadlineExpired(
        uint64_t now_ms, uint64_t started_ms) {
    return now_ms - started_ms >= 15000u;
}

// Invalid writers must still receive a structurally readable terminal so a
// consumer can acknowledge it and free the single retained-result slot.
static inline uint32_t AcBridge_PlayerOptionResultOptionId(uint32_t option_id) {
    return option_id < AC_PLAYER_OPTION_COUNT ? option_id : 0u;
}

static inline uint32_t AcBridge_PlayerOptionResultDesiredValue(
        uint32_t desired_value) {
    return desired_value != 0u ? 1u : 0u;
}

static inline uint32_t AcBridge_PlayerOptionNonzero(
        uint32_t value, uint32_t fallback) {
    return value != 0u ? value : (fallback != 0u ? fallback : 1u);
}

static inline uint64_t AcBridge_PlayerOptionNonzero64(
        uint64_t value, uint64_t fallback) {
    return value != 0u ? value : (fallback != 0u ? fallback : 1u);
}

static inline uint32_t AcBridge_PlayerOptionEvenSequence(uint32_t sequence) {
    return (sequence & 1u) != 0u ? sequence + 1u : sequence;
}
