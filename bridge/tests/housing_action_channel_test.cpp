#include <cassert>
#include <cstring>

#include "ac_bridge_protocol.h"

int main() {
    AcHousingProfileSnapshot profile{};
    profile.schema = AC_HOUSING_PROFILE_SCHEMA;
    profile.byte_size = sizeof(profile);
    AcBridge_HousingProfileBegin(&profile);
    assert(profile.seq != 0u && (profile.seq & 1u) != 0u);
    profile.flags = AC_HOUSING_PROFILE_VALID |
        AC_HOUSING_PROFILE_COMPLETE | AC_HOUSING_PROFILE_ACTIVE;
    profile.bridge_epoch = 7u;
    profile.player_epoch = 3u;
    profile.player_iid = 0x50000013u;
    profile.generation_lo = 11u;
    profile.marker_iid = 0x7B2D4091u;
    profile.house_id = 1428u;
    profile.house_type = 2u;
    profile.purchase_count = 1u;
    profile.purchase[0].wcid = 273u;
    profile.purchase[0].required = 2000000u;
    std::memcpy(profile.purchase[0].plural, "Pyreals", 8u);
    AcBridge_HousingProfileEnd(&profile);
    assert(profile.seq != 0u && (profile.seq & 1u) == 0u);

    AcHousingActionMailbox mailbox{};
    mailbox.schema = AC_HOUSING_ACTION_SCHEMA;
    mailbox.publish_seq = AcBridge_InventorySeqNext(mailbox.accepted_seq);
    mailbox.bridge_epoch = profile.bridge_epoch;
    mailbox.player_epoch = profile.player_epoch;
    mailbox.request_id_lo = 17u;
    mailbox.expected_profile_generation_lo = profile.generation_lo;
    mailbox.action = AC_HOUSING_ACTION_BUY;
    mailbox.flags = AC_HOUSING_ACTION_REQUEST_CONFIRMED;
    mailbox.marker_iid = profile.marker_iid;
    mailbox.item_count = 2u;
    mailbox.item_iids[0] = 0x50001001u;
    mailbox.item_iids[1] = 0x50001002u;
    assert(mailbox.publish_seq == 1u);
    assert(mailbox.item_count <= AC_HOUSING_MAX_STAGED_ITEMS);
    mailbox.accepted_seq = mailbox.publish_seq;
    mailbox.dispatch_state = AC_HOUSING_ACTION_STATE_PENDING;

    AcHousingActionResult result{};
    result.request_seq = mailbox.accepted_seq;
    result.request_id_lo = mailbox.request_id_lo;
    result.action = mailbox.action;
    result.state = AC_HOUSING_ACTION_STATE_SUCCEEDED;
    result.flags = AC_HOUSING_ACTION_RESULT_TERMINAL |
        AC_HOUSING_ACTION_RESULT_RECONCILED;
    result.marker_iid = mailbox.marker_iid;
    result.observed_profile_generation_lo = profile.generation_lo + 1u;
    result.published_seq = 1u;
    AcBridge_HousingActionResultBegin(&result);
    assert((result.seq & 1u) != 0u);
    AcBridge_HousingActionResultEnd(&result);
    assert((result.seq & 1u) == 0u);

    mailbox.dispatch_state = result.state;
    mailbox.terminal_request_seq = result.request_seq;
    mailbox.terminal_result_seq = result.published_seq;
    mailbox.terminal_state = result.state;
    assert(mailbox.terminal_request_seq == mailbox.accepted_seq);
    assert(result.observed_profile_generation_lo >
        mailbox.expected_profile_generation_lo);
    mailbox.terminal_ack_seq = mailbox.terminal_request_seq;
    assert(mailbox.terminal_ack_seq == mailbox.terminal_request_seq);
    return 0;
}
