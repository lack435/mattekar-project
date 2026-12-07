// player_option_channel_test.cpp -- ADR 0021 P4 transport policy.

#include <assert.h>

#include "../src/player_option_channel.h"

namespace {
    AcPlayerOptionSnapshot Snapshot() {
        AcPlayerOptionSnapshot snapshot{};
        snapshot.schema = AC_PLAYER_OPTION_SCHEMA;
        snapshot.byte_size = sizeof(snapshot);
        snapshot.flags = AC_PLAYER_OPTION_SNAPSHOT_VALID |
            AC_PLAYER_OPTION_SNAPSHOT_COMPLETE;
        snapshot.bridge_epoch = 7u;
        snapshot.player_epoch = 3u;
        snapshot.player_iid = 0x50000016u;
        snapshot.generation_lo = 11u;
        snapshot.supported_lo = AcBridge_PlayerOptionSupportedLow();
        snapshot.supported_hi = AcBridge_PlayerOptionSupportedHigh();
        snapshot.values_lo = 1u << AC_PLAYER_OPTION_COORDINATES_ON_RADAR;
        return snapshot;
    }

    AcPlayerOptionMailbox Request() {
        AcPlayerOptionMailbox request{};
        request.schema = AC_PLAYER_OPTION_MAILBOX_SCHEMA;
        request.bridge_epoch = 7u;
        request.player_epoch = 3u;
        request.player_iid = 0x50000016u;
        request.request_id_lo = 1u;
        request.expected_generation_lo = 11u;
        request.option_id = AC_PLAYER_OPTION_COORDINATES_ON_RADAR;
        request.desired_value = 0u;
        return request;
    }
}

int main() {
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_IGNORE_ALLEGIANCE_REQUESTS));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_IGNORE_FELLOWSHIP_REQUESTS));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_IGNORE_TRADE_REQUESTS));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR));
    assert((AcBridge_PlayerOptionSupportedLow() &
        (1u << AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR)) != 0u);
    assert(AcBridge_PlayerOptionSupported(AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK));
    assert(AcBridge_PlayerOptionSupported(AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW));
    assert(AcBridge_PlayerOptionSupported(AC_PLAYER_OPTION_AUTO_TARGET));
    assert(!AcBridge_PlayerOptionSupported(AC_PLAYER_OPTION_COUNT));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_FELLOWSHIP_SHARE_LOOT));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_FELLOWSHIP_AUTO_ACCEPT_REQUESTS));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_COORDINATES_ON_RADAR));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_USE_CRAFT_SUCCESS_DIALOG));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_DISPLAY_TIMESTAMPS));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_SALVAGE_MULTIPLE));
    assert(AcBridge_PlayerOptionSupported(
        AC_PLAYER_OPTION_APPEAR_OFFLINE));
    // #7119: every option retail's Options > Character page shows is writable (0-48, 50 and 52);
    // 49 and 51 are on no page.
    for (uint32_t option_id = 0u; option_id <= 48u; ++option_id) {
        assert(AcBridge_PlayerOptionSupported(option_id));
    }
    assert(AcBridge_PlayerOptionSupported(50u));
    assert(AcBridge_PlayerOptionSupported(52u));
    assert(!AcBridge_PlayerOptionSupported(53u));
    assert(!AcBridge_PlayerOptionSupported(49u));
    assert(!AcBridge_PlayerOptionSupported(51u));

    // The client's setter sends retail's immediate options itself; the rest go in the module save.
    assert(AcBridge_PlayerOptionSetterSends(AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK));
    assert(AcBridge_PlayerOptionSetterSends(AC_PLAYER_OPTION_FELLOWSHIP_AUTO_ACCEPT_REQUESTS));
    assert(AcBridge_PlayerOptionSetterSends(AC_PLAYER_OPTION_APPEAR_OFFLINE));
    assert(AcBridge_PlayerOptionSetterSends(46u));
    assert(AcBridge_PlayerOptionSetterSends(52u));
    assert(!AcBridge_PlayerOptionSetterSends(AC_PLAYER_OPTION_DISABLE_MOST_WEATHER_EFFECTS));
    assert(!AcBridge_PlayerOptionSetterSends(AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW));
    assert(!AcBridge_PlayerOptionSetterSends(AC_PLAYER_OPTION_DISPLAY_TIMESTAMPS));
    assert(!AcBridge_PlayerOptionSetterSends(19u));
    assert(!AcBridge_PlayerOptionSetterSends(48u));

    AcPlayerOptionSnapshot snapshot = Snapshot();
    AcPlayerOptionMailbox request = Request();
    assert(AcBridge_PlayerOptionRequestError(snapshot, request) ==
        AC_PLAYER_OPTION_ERROR_NONE);
    assert(AcBridge_PlayerOptionSnapshotReady(snapshot));

    AcPlayerOptionSnapshot invalid_snapshot = snapshot;
    invalid_snapshot.flags = 0u;
    assert(!AcBridge_PlayerOptionSnapshotReady(invalid_snapshot));
    assert(AcBridge_PlayerOptionRequestError(invalid_snapshot, request) ==
        AC_PLAYER_OPTION_ERROR_NATIVE_NOT_READY);
    invalid_snapshot = snapshot;
    invalid_snapshot.generation_lo = 0u;
    assert(!AcBridge_PlayerOptionSnapshotReady(invalid_snapshot));
    invalid_snapshot = snapshot;
    invalid_snapshot.supported_lo = 0u;
    assert(!AcBridge_PlayerOptionSnapshotReady(invalid_snapshot));
    invalid_snapshot = snapshot;
    invalid_snapshot.supported_hi = 1u;
    assert(!AcBridge_PlayerOptionSnapshotReady(invalid_snapshot));

    AcPlayerOptionMailbox stale = request;
    ++stale.expected_generation_lo;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_STALE_GENERATION);
    stale = request;
    ++stale.player_epoch;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_STALE_PLAYER);
    stale = request;
    ++stale.bridge_epoch;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_STALE_EPOCH);
    stale = request;
    stale.option_id = 49u;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_UNSUPPORTED);
    stale = request;
    stale.option_id = AC_PLAYER_OPTION_DISABLE_MOST_WEATHER_EFFECTS;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_NONE);
    // #2398: a request for Vivid Targeting Indicator (14) is accepted like any allowlisted option.
    stale = request;
    stale.option_id = AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_NONE);
    const uint32_t combat_options[] = {AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK,
        AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW, AC_PLAYER_OPTION_AUTO_TARGET};
    for (const uint32_t option_id : combat_options) {
        AcPlayerOptionMailbox combat = request;
        combat.option_id = option_id;
        assert(AcBridge_PlayerOptionRequestError(snapshot, combat) ==
            AC_PLAYER_OPTION_ERROR_NONE);
    }
    stale = request;
    stale.option_id = AC_PLAYER_OPTION_DISPLAY_TIMESTAMPS;
    stale.desired_value = 1u;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_NONE);
    stale = request;
    stale.desired_value = 2u;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_INVALID_REQUEST);
    stale = request;
    stale.request_id_lo = 0u;
    stale.request_id_hi = 0u;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_INVALID_REQUEST);
    stale = request;
    stale._reserved[0] = 1u;
    assert(AcBridge_PlayerOptionRequestError(snapshot, stale) ==
        AC_PLAYER_OPTION_ERROR_INVALID_REQUEST);

    AcPlayerOptionSnapshot changed = snapshot;
    changed.values_lo ^= 1u << AC_PLAYER_OPTION_COORDINATES_ON_RADAR;
    assert(AcBridge_PlayerOptionIdentityChanged(changed, snapshot));
    changed = snapshot;
    ++changed.observed_frame_lo;
    assert(!AcBridge_PlayerOptionIdentityChanged(changed, snapshot));
    assert(!AcBridge_PlayerOptionDeadlineExpired(14999u, 0u));
    assert(AcBridge_PlayerOptionDeadlineExpired(15000u, 0u));
    assert(AcBridge_PlayerOptionResultOptionId(20u) == 20u);
    assert(AcBridge_PlayerOptionResultOptionId(52u) == 52u);
    assert(AcBridge_PlayerOptionResultOptionId(53u) == 0u);
    assert(AcBridge_PlayerOptionResultDesiredValue(0u) == 0u);
    assert(AcBridge_PlayerOptionResultDesiredValue(2u) == 1u);
    assert(AcBridge_PlayerOptionNonzero(0u, 7u) == 7u);
    assert(AcBridge_PlayerOptionNonzero(0u, 0u) == 1u);
    assert(AcBridge_PlayerOptionNonzero64(0u, 9u) == 9u);
    assert(AcBridge_PlayerOptionEvenSequence(2u) == 2u);
    assert(AcBridge_PlayerOptionEvenSequence(3u) == 4u);
    assert(AcBridge_PlayerOptionEvenSequence(0xFFFFFFFFu) == 0u);
    return 0;
}
