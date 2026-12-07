#include <cassert>

#include "ac_bridge_protocol.h"

int main() {
    AcTitleSnapshot snapshot{};
    snapshot.schema = AC_TITLE_SCHEMA;
    snapshot.byte_size = sizeof(snapshot);
    AcBridge_TitleSnapshotBegin(&snapshot);
    assert(snapshot.seq != 0u && (snapshot.seq & 1u) != 0u);
    snapshot.flags = AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE;
    snapshot.bridge_epoch = 3u;
    snapshot.player_epoch = 5u;
    snapshot.player_iid = 0x50000024u;
    snapshot.generation_lo = 7u;
    snapshot.display_title_id = 6u;
    snapshot.title_count = 3u;
    snapshot.title_ids[0] = 6u;
    snapshot.title_ids[1] = 5u;
    snapshot.title_ids[2] = 9u;
    AcBridge_TitleSnapshotEnd(&snapshot);
    assert(snapshot.seq != 0u && (snapshot.seq & 1u) == 0u);
    assert(snapshot.title_count <= AC_TITLE_MAX_ENTRIES);
    assert(snapshot.title_ids[0] == snapshot.display_title_id);

    AcTitleMailbox mailbox{};
    mailbox.schema = AC_TITLE_MAILBOX_SCHEMA;
    mailbox.publish_seq = AcBridge_InventorySeqNext(mailbox.accepted_seq);
    mailbox.bridge_epoch = snapshot.bridge_epoch;
    mailbox.player_epoch = snapshot.player_epoch;
    mailbox.player_iid = snapshot.player_iid;
    mailbox.request_id_lo = 1u;
    mailbox.expected_generation_lo = snapshot.generation_lo;
    mailbox.title_id = snapshot.title_ids[1];
    assert(mailbox.publish_seq == 1u);
    assert(mailbox.title_id != snapshot.display_title_id);
    mailbox.accepted_seq = mailbox.publish_seq;
    mailbox.dispatch_state = AC_TITLE_DISPATCH_TERMINAL;
    mailbox.terminal_request_seq = mailbox.accepted_seq;
    mailbox.terminal_state = AC_TITLE_TERMINAL_SUCCEEDED;
    mailbox.observed_generation_lo = snapshot.generation_lo + 1u;
    assert(mailbox.terminal_request_seq == mailbox.accepted_seq);
    assert(mailbox.observed_generation_lo > mailbox.expected_generation_lo);
    mailbox.terminal_ack_seq = mailbox.terminal_request_seq;
    assert(mailbox.terminal_ack_seq == mailbox.terminal_request_seq);
    return 0;
}
