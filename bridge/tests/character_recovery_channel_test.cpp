#include <stdint.h>
#include <string.h>

#include "character_recovery.h"

namespace {
    void Initialize(AcCharacterExtension& extension) {
        memset(&extension, 0, sizeof(extension));
        extension.snapshot.header.schema = AC_CHARACTER_SNAPSHOT_SCHEMA;
        extension.mailbox.schema = AC_CHARACTER_MAILBOX_SCHEMA;
        extension.mailbox.bridge_epoch = 6u;
        extension.mailbox.player_epoch = 4u;
        extension.mailbox.publish_seq = 10u;
        extension.mailbox.accepted_seq = 10u;
        extension.mailbox.request_id_lo = 0x12345678u;
        extension.mailbox.request_id_hi = 0x9ABCDEF0u;
        extension.mailbox.player_iid = 0x50000001u;
        extension.mailbox.operation = AC_CHARACTER_OPERATION_RAISE_SKILL_1;
        extension.mailbox.target_id = 14u;
        extension.result_control.schema = AC_CHARACTER_RESULT_SCHEMA;
        extension.result_control.bridge_epoch = 6u;
    }

    void SeedTerminal(AcCharacterExtension& extension, uint32_t published_seq) {
        extension.result_control.flags = AC_CHARACTER_RESULT_TERMINAL;
        extension.result_control.result_publish_seq = published_seq;
        extension.result.published_seq = published_seq;
        extension.result.request_seq = extension.mailbox.accepted_seq;
        extension.result.request_id_lo = extension.mailbox.request_id_lo;
        extension.result.request_id_hi = extension.mailbox.request_id_hi;
        extension.result.submitted_bridge_epoch =
            extension.mailbox.bridge_epoch;
        extension.result.submitted_player_epoch =
            extension.mailbox.player_epoch;
        extension.result.player_iid = extension.mailbox.player_iid;
        extension.result.operation = extension.mailbox.operation;
        extension.result.target_id = extension.mailbox.target_id;
        extension.result.terminal_state = AC_CHARACTER_TERMINAL_SUCCEEDED;
    }
}

int main() {
    {
        AcCharacterExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_CHARACTER_DISPATCH_ACCEPTED_NOT_DISPATCHED;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_PUBLISHED_CANCELLED) return 1;
        if (extension.result.terminal_state !=
            AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH) return 2;
        if (extension.result.error_code !=
            AC_CHARACTER_ERROR_BRIDGE_RESET) return 3;
        if (extension.result.submitted_bridge_epoch != 6u) return 4;
        if (extension.result_control.result_publish_seq != 1u) return 5;
        if (extension.mailbox.terminal_result_seq != 1u) return 6;
        if (extension.mailbox.bridge_epoch != 7u) return 7;
        if (extension.result_control.bridge_epoch != 7u) return 8;
        if (extension.result_control.flags !=
            (AC_CHARACTER_RESULT_TERMINAL |
             AC_CHARACTER_RESULT_RECONCILED)) return 9;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_CHARACTER_DISPATCH_DISPATCHED_AWAITING;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_PUBLISHED_INDETERMINATE) return 10;
        if (extension.result.terminal_state !=
            AC_CHARACTER_TERMINAL_INDETERMINATE) return 11;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        SeedTerminal(extension, 42u);
        const AcCharacterOperationResult retained = extension.result;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_READVERTISED) return 12;
        if (memcmp(&retained, &extension.result, sizeof(retained)) != 0)
            return 13;
        if (extension.mailbox.terminal_result_seq != 42u) return 14;
        if (extension.mailbox.dispatch_state !=
            AC_CHARACTER_DISPATCH_TERMINAL) return 15;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        SeedTerminal(extension, 42u);
        extension.mailbox.terminal_ack_seq = 42u;
        const AcCharacterOperationResult retained = extension.result;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_CLEARED_ACKNOWLEDGED) return 16;
        if (extension.mailbox.dispatch_state !=
            AC_CHARACTER_DISPATCH_NONE) return 17;
        if (extension.mailbox.accepted_seq != 10u) return 18;
        if (extension.mailbox.request_id_lo != 0u ||
            extension.mailbox.request_id_hi != 0u) return 19;
        if (extension.mailbox.publish_seq != 10u ||
            extension.mailbox.terminal_ack_seq != 42u) return 20;
        if (memcmp(&retained, &extension.result, sizeof(retained)) != 0)
            return 21;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_CHARACTER_DISPATCH_DISPATCHED_AWAITING;
        extension.result_control.seq = 3u;
        extension.result_control.result_publish_seq = 12u;
        SeedTerminal(extension, 13u);
        extension.result_control.seq = 3u;
        extension.result_control.result_publish_seq = 12u;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_READVERTISED) return 22;
        if (extension.result_control.seq != 4u) return 23;
        if (extension.result_control.result_publish_seq != 13u) return 24;
        if (extension.result.published_seq != 13u) return 25;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_CHARACTER_DISPATCH_ACCEPTED_NOT_DISPATCHED;
        extension.result_control.seq = 3u;
        extension.result_control.flags = AC_CHARACTER_RESULT_TERMINAL;
        extension.result_control.result_publish_seq = 12u;
        extension.result.published_seq = 13u;
        extension.result.request_seq = extension.mailbox.accepted_seq;
        extension.result.request_id_lo =
            extension.mailbox.request_id_lo + 1u;
        extension.result.request_id_hi = extension.mailbox.request_id_hi;
        extension.result.terminal_state = AC_CHARACTER_TERMINAL_SUCCEEDED;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_PUBLISHED_CANCELLED) return 26;
        if (extension.result_control.seq != 6u) return 27;
        if (extension.result_control.result_publish_seq != 13u) return 28;
        if (extension.result.request_id_lo !=
            extension.mailbox.request_id_lo) return 29;
        if (extension.result.terminal_state !=
            AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH) return 30;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state = AC_CHARACTER_DISPATCH_NONE;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_PUBLISHED_INDETERMINATE) return 31;
        if (extension.result.terminal_state !=
            AC_CHARACTER_TERMINAL_INDETERMINATE) return 32;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_CHARACTER_DISPATCH_ACCEPTED_NOT_DISPATCHED;
        extension.result_control.result_publish_seq = UINT32_MAX;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_PUBLISHED_CANCELLED) return 33;
        if (extension.result.published_seq != 1u) return 34;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        extension.mailbox.accepted_seq = 0u;
        extension.mailbox.request_id_lo = 0u;
        extension.mailbox.request_id_hi = 0u;
        extension.mailbox.dispatch_state =
            AC_CHARACTER_DISPATCH_DISPATCHED_AWAITING;
        if (AcCharacterRecoverRetainedTransport(extension, 7u) !=
            AC_CHARACTER_RECOVERY_NO_REQUEST) return 35;
        if (extension.mailbox.dispatch_state !=
            AC_CHARACTER_DISPATCH_NONE) return 36;
        if (extension.result.published_seq != 0u) return 37;
    }

    {
        AcCharacterSnapshot snapshot{};
        snapshot.header.seq = UINT32_MAX - 1u;
        AcBridge_CharacterSnapshotBegin(&snapshot);
        if (snapshot.header.seq != UINT32_MAX) return 38;
        AcBridge_CharacterSnapshotEnd(&snapshot);
        if (snapshot.header.seq != 2u) return 39;
    }

    {
        AcCharacterOperationResultControl control{};
        control.seq = UINT32_MAX - 1u;
        AcBridge_CharacterResultBegin(&control);
        if (control.seq != UINT32_MAX) return 40;
        AcBridge_CharacterResultEnd(&control);
        if (control.seq != 2u) return 41;
    }

    {
        AcCharacterExtension extension{};
        Initialize(extension);
        SeedTerminal(extension, 42u);
        extension.result_control.seq = UINT32_MAX;
        if (!AcCharacterRecoveryRepairInterruptedResult(extension)) return 42;
        if (extension.result_control.seq != 2u) return 43;
    }

    return 0;
}
