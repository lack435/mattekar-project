#include <cassert>
#include <cmath>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "ac_journal_policy.h"

int main()
{
    static_assert(sizeof(AcJournalContract) == 952, "journal row ABI");
    static_assert(sizeof(AcJournalSnapshot) == 95264, "journal snapshot ABI");
    assert(AcJournal_UseStartContact(1u, 1, 1));
    assert(!AcJournal_UseStartContact(2u, 1, 1));
    assert(AcJournal_UseStartContact(2u, 1, 0));
    assert(!AcJournal_UseStartContact(4u, 1, 1));

    const uint8_t title[] = {'F', 'i', 'n', 'd', 0};
    char copied_title[8] = {};
    int truncated = 0;
    assert(AcJournal_CopyCatalogAscii(
        title, sizeof(title), copied_title, sizeof(copied_title), &truncated) == 4u);
    assert(std::strcmp(copied_title, "Find") == 0);
    assert(!truncated);

    const uint8_t punctuation[] = {0x93u, 'T', 'e', 's', 't', 0x94u, 0};
    assert(AcJournal_CopyCatalogAscii(punctuation, sizeof(punctuation),
        copied_title, sizeof(copied_title), &truncated) == 6u);
    assert(std::strcmp(copied_title, "\"Test\"") == 0);

    double east_west = 0.0;
    double north_south = 0.0;
    assert(AcJournal_CellCoordinates(0x80800001u, &east_west, &north_south));
    assert(std::abs(east_west - 0.5) < 0.0001);
    assert(std::abs(north_south - 0.5) < 0.0001);
    assert(!AcJournal_CellCoordinates(0u, &east_west, &north_south));
    assert(!AcJournal_CellCoordinates(0x80800041u, &east_west, &north_south));
    assert(!AcJournal_CellCoordinates(0x80800100u, &east_west, &north_south));

	AcContractActionState action{};
	action.schema = AC_CONTRACT_ACTION_STATE_SCHEMA;
	action.byte_size = sizeof(action);
	AcBridge_ContractActionStateBegin(&action);
	action.bridge_epoch = 3u;
	action.player_epoch = 5u;
	action.player_iid = 0x50000016u;
	AcBridge_ContractActionStateEnd(&action);
	assert(action.seq != 0u && (action.seq & 1u) == 0u);

	AcContractActionMailbox mailbox{};
	mailbox.schema = AC_CONTRACT_ACTION_MAILBOX_SCHEMA;
	mailbox.publish_seq = AcBridge_InventorySeqNext(mailbox.accepted_seq);
	mailbox.bridge_epoch = action.bridge_epoch;
	mailbox.player_epoch = action.player_epoch;
	mailbox.player_iid = action.player_iid;
	mailbox.request_id_lo = 1u;
	mailbox.expected_generation_lo = 7u;
	mailbox.contract_id = 185u;
	assert(mailbox.publish_seq == 1u && mailbox.contract_id != 0u);
	mailbox.accepted_seq = mailbox.publish_seq;
	mailbox.dispatch_state = AC_CONTRACT_ACTION_DISPATCH_TERMINAL;
	mailbox.terminal_request_seq = mailbox.accepted_seq;
	mailbox.terminal_state = AC_CONTRACT_ACTION_TERMINAL_SUCCEEDED;
	mailbox.observed_generation_lo = 8u;
	assert(mailbox.observed_generation_lo > mailbox.expected_generation_lo);
	mailbox.terminal_ack_seq = mailbox.terminal_request_seq;
	assert(mailbox.terminal_ack_seq == mailbox.terminal_request_seq);
    return 0;
}
