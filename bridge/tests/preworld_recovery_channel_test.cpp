#include <stdint.h>
#include <string.h>
#include <Windows.h>

#include "preworld_publication_policy.h"
#include "preworld_creation_policy.h"
#include "preworld_creation_echo_reader.h"
#include "preworld_creation_mutation_policy.h"
#include "preworld_recovery.h"

namespace {
    void Initialize(AcPreWorldExtension& extension) {
        memset(&extension, 0, sizeof(extension));
        extension.snapshot.header.schema =
            AC_PREWORLD_SNAPSHOT_SCHEMA;
        extension.snapshot.header.generation_lo = 9u;
        extension.snapshot.header.mode =
            AC_PREWORLD_MODE_CHARACTER_LIST;
        extension.snapshot.header.selected_gid = 0x50000001u;
        extension.mailbox.schema = AC_PREWORLD_MAILBOX_SCHEMA;
        extension.mailbox.bridge_epoch = 6u;
        extension.mailbox.publish_seq = 10u;
        extension.mailbox.accepted_seq = 10u;
        extension.mailbox.request_id_lo = 0x12345678u;
        extension.mailbox.request_id_hi = 0x9ABCDEF0u;
        extension.mailbox.operation = AC_PREWORLD_OPERATION_ENTER;
        extension.mailbox.target_gid = 0x50000001u;
        extension.result_control.schema =
            AC_PREWORLD_RESULT_SCHEMA;
        extension.result_control.bridge_epoch = 6u;
    }

    void SeedTerminal(
            AcPreWorldExtension& extension,
            uint32_t published_seq) {
        extension.result_control.flags =
            AC_PREWORLD_RESULT_TERMINAL;
        extension.result_control.result_publish_seq =
            published_seq;
        extension.result.published_seq = published_seq;
        extension.result.request_seq =
            extension.mailbox.accepted_seq;
        extension.result.request_id_lo =
            extension.mailbox.request_id_lo;
        extension.result.request_id_hi =
            extension.mailbox.request_id_hi;
        extension.result.submitted_bridge_epoch =
            extension.mailbox.bridge_epoch;
        extension.result.operation =
            extension.mailbox.operation;
        extension.result.target_gid =
            extension.mailbox.target_gid;
        extension.result.terminal_state =
            AC_PREWORLD_TERMINAL_SUCCEEDED;
    }
}

// Recovery of a retained transport and the result it publishes.
static int CheckRetainedTransportRecovery() {
    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_ACCEPTED_NOT_DISPATCHED;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_PUBLISHED_CANCELLED) return 1;
        if (extension.result.terminal_state !=
            AC_PREWORLD_TERMINAL_CANCELLED_BEFORE_DISPATCH) return 2;
        if (extension.result.error_code !=
            AC_PREWORLD_ERROR_BRIDGE_RESET) return 3;
        if (extension.result.submitted_bridge_epoch != 6u) return 4;
        if (extension.result.observed_generation_lo != 9u) return 5;
        if (extension.result_control.result_publish_seq != 1u) return 6;
        if (extension.mailbox.terminal_result_seq != 1u) return 7;
        if (extension.mailbox.bridge_epoch != 7u) return 8;
        if (extension.result_control.bridge_epoch != 7u) return 9;
        if (extension.result_control.flags !=
            (AC_PREWORLD_RESULT_TERMINAL |
             AC_PREWORLD_RESULT_RECONCILED)) return 10;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_DISPATCHED_AWAITING;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_PUBLISHED_INDETERMINATE) return 11;
        if (extension.result.terminal_state !=
            AC_PREWORLD_TERMINAL_INDETERMINATE) return 12;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        SeedTerminal(extension, 42u);
        const AcPreWorldOperationResult retained = extension.result;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_READVERTISED) return 13;
        if (memcmp(
                &retained, &extension.result,
                sizeof(retained)) != 0) return 14;
        if (extension.mailbox.terminal_result_seq != 42u) return 15;
        if (extension.mailbox.dispatch_state !=
            AC_PREWORLD_DISPATCH_TERMINAL) return 16;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        SeedTerminal(extension, 42u);
        extension.mailbox.terminal_ack_seq = 42u;
        const AcPreWorldOperationResult retained = extension.result;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_CLEARED_ACKNOWLEDGED) return 17;
        if (extension.mailbox.dispatch_state !=
            AC_PREWORLD_DISPATCH_NONE) return 18;
        if (extension.mailbox.accepted_seq != 10u) return 19;
        if (extension.mailbox.request_id_lo != 0u ||
            extension.mailbox.request_id_hi != 0u) return 20;
        if (extension.mailbox.publish_seq != 10u ||
            extension.mailbox.terminal_ack_seq != 42u) return 21;
        if (memcmp(
                &retained, &extension.result,
                sizeof(retained)) != 0) return 22;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_DISPATCHED_AWAITING;
        extension.result_control.seq = 3u;
        extension.result_control.result_publish_seq = 12u;
        SeedTerminal(extension, 13u);
        extension.result_control.seq = 3u;
        extension.result_control.result_publish_seq = 12u;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_READVERTISED) return 23;
        if (extension.result_control.seq != 4u) return 24;
        if (extension.result_control.result_publish_seq != 13u) return 25;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_ACCEPTED_NOT_DISPATCHED;
        extension.result_control.seq = 3u;
        extension.result_control.flags =
            AC_PREWORLD_RESULT_TERMINAL;
        extension.result_control.result_publish_seq = 12u;
        extension.result.published_seq = 13u;
        extension.result.request_seq =
            extension.mailbox.accepted_seq;
        extension.result.request_id_lo =
            extension.mailbox.request_id_lo + 1u;
        extension.result.request_id_hi =
            extension.mailbox.request_id_hi;
        extension.result.terminal_state =
            AC_PREWORLD_TERMINAL_SUCCEEDED;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_PUBLISHED_CANCELLED) return 26;
        if (extension.result_control.seq != 6u) return 27;
        if (extension.result_control.result_publish_seq != 13u) return 28;
        if (extension.result.request_id_lo !=
            extension.mailbox.request_id_lo) return 29;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_DISPATCHED_AWAITING;
        SeedTerminal(extension, 42u);
        extension.result.request_id_lo++;
        const AcPreWorldOperationResult retained = extension.result;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_BLOCKED_BY_UNACKNOWLEDGED_RESULT)
            return 30;
        if (memcmp(
                &retained, &extension.result,
                sizeof(retained)) != 0) return 31;
        extension.mailbox.terminal_ack_seq = 42u;
        if (AcPreWorldRecoverRetainedTransport(extension, 8u) !=
            AC_PREWORLD_RECOVERY_PUBLISHED_INDETERMINATE) return 32;
        if (extension.result.terminal_state !=
            AC_PREWORLD_TERMINAL_INDETERMINATE) return 33;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.publish_seq = 0u;
        extension.mailbox.accepted_seq = 0u;
        extension.mailbox.request_id_lo = 0u;
        extension.mailbox.request_id_hi = 0u;
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_DISPATCHED_AWAITING;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_NO_REQUEST) return 34;
        if (extension.mailbox.dispatch_state !=
            AC_PREWORLD_DISPATCH_NONE) return 35;
        if (extension.result.published_seq != 0u) return 36;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_ACCEPTED_NOT_DISPATCHED;
        extension.result_control.result_publish_seq = UINT32_MAX;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_PUBLISHED_CANCELLED) return 37;
        if (extension.result.published_seq != 1u) return 38;
    }
    return 0;
}

// Result publication policy, acknowledged results, and recovery after a publication.
static int CheckResultPublication() {
    {
        AcPreWorldSnapshot snapshot{};
        snapshot.header.seq = UINT32_MAX - 1u;
        AcBridge_PreWorldSnapshotBegin(&snapshot);
        if (snapshot.header.seq != UINT32_MAX) return 39;
        AcBridge_PreWorldSnapshotEnd(&snapshot);
        if (snapshot.header.seq != 2u) return 40;
    }

    {
        AcPreWorldOperationResultControl control{};
        control.seq = UINT32_MAX - 1u;
        AcBridge_PreWorldResultBegin(&control);
        if (control.seq != UINT32_MAX) return 41;
        AcBridge_PreWorldResultEnd(&control);
        if (control.seq != 2u) return 42;
    }

    {
        AcPreWorldPublicationPolicy policy{};
        if (AcPreWorldPublicationStep(
                policy, true, 0x1234u, true, 0u) !=
            AC_PREWORLD_PUBLICATION_NONE) return 43;
        if (AcPreWorldPublicationStep(
                policy, true, 0x1234u, true, 0u) !=
            AC_PREWORLD_PUBLICATION_FRESH) return 44;
        for (uint32_t tick = 1u; tick < 30u; ++tick) {
            if (AcPreWorldPublicationStep(
                    policy, false, 0u, false, 7u) !=
                AC_PREWORLD_PUBLICATION_NONE) return 45;
        }
        if (AcPreWorldPublicationStep(
                policy, false, 0u, false, 7u) !=
            AC_PREWORLD_PUBLICATION_STALE) return 46;
        if (AcPreWorldPublicationStep(
                policy, false, 0u, false, 7u) !=
            AC_PREWORLD_PUBLICATION_NONE) return 47;
        if (AcPreWorldPublicationStep(
                policy, true, 0x1234u, false, 0u) !=
            AC_PREWORLD_PUBLICATION_STALE) return 48;
        if (AcPreWorldPublicationStep(
                policy, true, 0x1234u, false, 0u) !=
            AC_PREWORLD_PUBLICATION_FRESH) return 49;
        if (policy.last_publication_stale) return 50;
        if (policy.unstable_ticks != 0u) return 51;
    }

    {
        AcPreWorldPublicationPolicy policy{};
        for (uint32_t tick = 1u; tick <= 300u; ++tick) {
            const AcPreWorldPublicationAction action =
                AcPreWorldPublicationStep(
                    policy, false, 0u, false, 9u);
            if (tick == 30u || tick == 300u) {
                if (action != AC_PREWORLD_PUBLICATION_STALE)
                    return 52;
            } else if (action != AC_PREWORLD_PUBLICATION_NONE) {
                return 53;
            }
        }
        if (AcPreWorldPublicationStep(
                policy, false, 0u, false, 10u) !=
            AC_PREWORLD_PUBLICATION_STALE) return 54;
    }

    {
        AcPreWorldPublicationPolicy policy{};
        if (AcPreWorldPublicationStep(
                policy, true, 0x77u, true, 9u) !=
            AC_PREWORLD_PUBLICATION_NONE) return 68;
        if (AcPreWorldPublicationStep(
                policy, true, 0x77u, true, 9u) !=
            AC_PREWORLD_PUBLICATION_FRESH) return 69;
        for (uint32_t tick = 1u; tick <= 30u; ++tick) {
            const bool valid = (tick & 1u) == 0u;
            const AcPreWorldPublicationAction action =
                AcPreWorldPublicationStep(
                    policy, valid, 0x77u, false, 9u);
            if (tick < 30u) {
                if (action != AC_PREWORLD_PUBLICATION_NONE)
                    return 70;
            } else if (action != AC_PREWORLD_PUBLICATION_STALE) {
                return 71;
            }
        }
        if (AcPreWorldPublicationStep(
                policy, true, 0x77u, false, 9u) !=
            AC_PREWORLD_PUBLICATION_FRESH) return 72;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        SeedTerminal(extension, 42u);
        extension.mailbox.terminal_ack_seq = 42u;
        extension.mailbox.publish_seq = 11u;
        extension.mailbox.request_id_lo = 0xCAFEBABEu;
        extension.mailbox.operation = AC_PREWORLD_OPERATION_SELECT;
        if (AcPreWorldConsumeAcknowledgedResult(extension, 7u) !=
            AC_PREWORLD_ACKNOWLEDGED_RESULT_RETIRED_FOR_PENDING)
            return 55;
        if (extension.mailbox.publish_seq != 11u ||
            extension.mailbox.request_id_lo != 0xCAFEBABEu ||
            extension.mailbox.operation !=
                AC_PREWORLD_OPERATION_SELECT) return 56;
        if (extension.result.published_seq != 0u ||
            extension.result_control.result_publish_seq != 42u ||
            extension.mailbox.terminal_ack_seq != 0u) return 62;
        extension.mailbox.accepted_seq =
            extension.mailbox.publish_seq;
        if (AcPreWorldRecoveryPublishTerminal(
                extension, 7u,
                AC_PREWORLD_TERMINAL_INDETERMINATE) != 43u)
            return 63;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        SeedTerminal(extension, 42u);
        extension.result.request_id_lo++;
        extension.mailbox.terminal_ack_seq = 42u;
        if (AcPreWorldConsumeAcknowledgedResult(extension, 7u) !=
            AC_PREWORLD_ACKNOWLEDGED_RESULT_RECONCILED) return 57;
        if (extension.result.terminal_state !=
            AC_PREWORLD_TERMINAL_INDETERMINATE) return 58;
        if (extension.result.request_id_lo !=
            extension.mailbox.request_id_lo) return 59;
        extension.mailbox.terminal_ack_seq =
            extension.result.published_seq;
        if (AcPreWorldConsumeAcknowledgedResult(extension, 7u) !=
            AC_PREWORLD_ACKNOWLEDGED_RESULT_CLEARED) return 60;
        if (extension.mailbox.dispatch_state !=
            AC_PREWORLD_DISPATCH_NONE) return 61;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.publish_seq = 11u;
        extension.mailbox.accepted_seq = 10u;
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_NONE;
        extension.mailbox.request_id_lo = 0xAABBCCDDu;
        extension.mailbox.operation =
            AC_PREWORLD_OPERATION_SELECT;
        extension.mailbox.target_gid = 0x50000002u;
        if (AcPreWorldRecoverRetainedTransport(
                extension, 7u) !=
            AC_PREWORLD_RECOVERY_PRESERVED_PENDING) return 64;
        if (extension.mailbox.publish_seq != 11u ||
            extension.mailbox.accepted_seq != 10u ||
            extension.mailbox.request_id_lo != 0xAABBCCDDu ||
            extension.mailbox.operation !=
                AC_PREWORLD_OPERATION_SELECT ||
            extension.mailbox.target_gid != 0x50000002u ||
            extension.mailbox.bridge_epoch != 6u) return 65;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.publish_seq = 11u;
        extension.mailbox.accepted_seq = 10u;
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_NONE;
        extension.mailbox.request_id_lo = 0u;
        extension.mailbox.request_id_hi = 0u;
        if (AcPreWorldRecoverRetainedTransport(
                extension, 7u) !=
            AC_PREWORLD_RECOVERY_DISCARDED_INVALID_PENDING)
            return 66;
        if (extension.mailbox.publish_seq != 10u ||
            extension.mailbox.accepted_seq != 10u ||
            extension.mailbox.operation != 0u ||
            extension.mailbox.target_gid != 0u ||
            extension.mailbox.dispatch_state !=
                AC_PREWORLD_DISPATCH_NONE) return 67;
    }
    return 0;
}

// Creation result details, the creation operation's proposal and name, identity matching and dispatch.
static int CheckCreationResults() {
    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.operation =
            AC_PREWORLD_OPERATION_SUBMIT_CREATE;
        SeedTerminal(extension, 42u);
        AcPreWorldCreationResultDetail& detail =
            extension.creation.result;
        detail.schema = AC_PREWORLD_CREATION_RESULT_SCHEMA;
        detail.flags =
            AC_PREWORLD_CREATION_RESULT_VALID |
            AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID |
            AC_PREWORLD_CREATION_RESULT_AUTOMATIC_ENTRY;
        detail.request_id_lo = extension.result.request_id_lo;
        detail.request_id_hi = extension.result.request_id_hi;
        detail.verification_response = 1u;
        detail.result_gid = 0x5000001Cu;
        memcpy(detail.returned_name, "Syntheticcreate", 16u);
        const AcPreWorldCreationResultDetail retained = detail;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_READVERTISED) return 73;
        if (memcmp(&retained, &extension.creation.result,
                   sizeof(retained)) != 0) return 74;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.operation =
            AC_PREWORLD_OPERATION_SUBMIT_CREATE;
        SeedTerminal(extension, 42u);
        extension.result.terminal_state =
            AC_PREWORLD_TERMINAL_REJECTED;
        AcPreWorldCreationResultDetail& detail =
            extension.creation.result;
        detail.schema = AC_PREWORLD_CREATION_RESULT_SCHEMA;
        detail.flags =
            AC_PREWORLD_CREATION_RESULT_VALID |
            AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID;
        detail.request_id_lo = extension.result.request_id_lo;
        detail.request_id_hi = extension.result.request_id_hi;
        memcpy(detail.returned_name, "Provisionalname", 16u);
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_READVERTISED) return 85;
        if (extension.result.terminal_state !=
                AC_PREWORLD_TERMINAL_REJECTED ||
            extension.creation.result.flags !=
                AC_PREWORLD_CREATION_RESULT_VALID ||
            extension.creation.result.returned_name[0] != '\0')
            return 86;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.operation =
            AC_PREWORLD_OPERATION_SUBMIT_CREATE;
        SeedTerminal(extension, 42u);
        extension.result.terminal_state =
            AC_PREWORLD_TERMINAL_REJECTED;
        AcPreWorldCreationResultDetail& detail =
            extension.creation.result;
        detail.schema = AC_PREWORLD_CREATION_RESULT_SCHEMA;
        detail.flags = AC_PREWORLD_CREATION_RESULT_VALID;
        detail.request_id_lo = extension.result.request_id_lo;
        detail.request_id_hi = extension.result.request_id_hi;
        memcpy(detail.returned_name, "Hiddenprovisional", 18u);
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_READVERTISED) return 87;
        if (extension.creation.result.flags !=
                AC_PREWORLD_CREATION_RESULT_VALID ||
            extension.creation.result.returned_name[0] != '\0')
            return 88;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.operation =
            AC_PREWORLD_OPERATION_SUBMIT_CREATE;
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_ACCEPTED_NOT_DISPATCHED;
        SeedTerminal(extension, 42u);
        extension.creation.result.schema =
            AC_PREWORLD_CREATION_RESULT_SCHEMA;
        extension.creation.result.flags =
            AC_PREWORLD_CREATION_RESULT_VALID;
        extension.creation.result.request_id_lo =
            extension.result.request_id_lo + 1u;
        extension.creation.result.request_id_hi =
            extension.result.request_id_hi;
        if (AcPreWorldRecoverRetainedTransport(extension, 7u) !=
            AC_PREWORLD_RECOVERY_PUBLISHED_CANCELLED) return 75;
        if (extension.creation.result.request_id_lo !=
                extension.result.request_id_lo ||
            extension.creation.result.request_id_hi !=
                extension.result.request_id_hi ||
            extension.creation.result.flags !=
                AC_PREWORLD_CREATION_RESULT_VALID) return 76;
    }

    {
        if (!AcPreWorldCreationOperationCarriesProposal(
                AC_PREWORLD_OPERATION_APPLY_PROPOSAL) ||
            !AcPreWorldCreationOperationCarriesProposal(
                AC_PREWORLD_OPERATION_SUBMIT_CREATE) ||
            !AcPreWorldCreationOperationCarriesProposal(
                AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) ||
            AcPreWorldCreationOperationCarriesProposal(
                AC_PREWORLD_OPERATION_RANDOMIZE)) return 77;
        if (AcPreWorldCreationShouldFlagAutomaticEntry(
                AC_PREWORLD_TERMINAL_SUCCEEDED,
                AC_PREWORLD_OPERATION_SUBMIT_CREATE, false) ||
            !AcPreWorldCreationShouldFlagAutomaticEntry(
                AC_PREWORLD_TERMINAL_SUCCEEDED,
                AC_PREWORLD_OPERATION_SUBMIT_CREATE, true) ||
            AcPreWorldCreationShouldFlagAutomaticEntry(
                AC_PREWORLD_TERMINAL_SUCCEEDED,
                AC_PREWORLD_OPERATION_APPLY_PROPOSAL, true) ||
            AcPreWorldCreationShouldFlagAutomaticEntry(
                AC_PREWORLD_TERMINAL_REJECTED,
                AC_PREWORLD_OPERATION_SUBMIT_CREATE, true)) return 78;
    }

    {
        char destination[AC_PREWORLD_NAME_MAX] = {};
        const char native_name[33] = "Boundedname";
        if (!AcPreWorldCopyBoundedAsciiName(
                native_name, sizeof(native_name), destination,
                sizeof(destination)) ||
            strcmp(destination, "Boundedname") != 0) return 79;
        char unterminated[33];
        memset(unterminated, 'A', sizeof(unterminated));
        if (AcPreWorldCopyBoundedAsciiName(
                unterminated, sizeof(unterminated), destination,
                sizeof(destination)) ||
            destination[0] != '\0') return 80;
        const char invalid[] = {'N', '\x01', '\0'};
        if (AcPreWorldCopyBoundedAsciiName(
                invalid, sizeof(invalid), destination,
                sizeof(destination)) ||
            destination[0] != '\0') return 81;
    }

    {
        AcPreWorldIdentity identity{};
        identity.gid = 0x5000001Eu;
        identity.flags =
            AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID;
        memcpy(identity.display_name, "+Verifiedname", 14u);
        if (!AcPreWorldCreationIdentityMatches(
                identity, 0x5000001Eu, "Verifiedname") ||
            AcPreWorldCreationIdentityMatches(
                identity, 0x5000001Fu, "Verifiedname") ||
            AcPreWorldCreationIdentityMatches(
                identity, 0x5000001Eu, "Othername")) return 82;
    }

    {
        uint32_t creation_stage = 1u;
        bool caught = false;
        __try {
            AcPreWorldCreationMarkDispatchAttempted(
                &creation_stage);
            RaiseException(
                0xE0000020u, 0u, 0u, nullptr);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            caught = true;
        }
        if (!caught ||
            !AcPreWorldCreationExceptionIsIndeterminate(
                AC_PREWORLD_ERROR_NATIVE_EXCEPTION,
                creation_stage) ||
            AcPreWorldCreationExceptionIsIndeterminate(
                AC_PREWORLD_ERROR_NATIVE_NOT_READY,
                creation_stage)) return 83;
    }

    {
        if (!AcPreWorldCreationShouldPublishReturnedName(
                AC_PREWORLD_TERMINAL_SUCCEEDED,
                AC_PREWORLD_OPERATION_SUBMIT_CREATE,
                0x50000020u, true) ||
            AcPreWorldCreationShouldPublishReturnedName(
                AC_PREWORLD_TERMINAL_REJECTED,
                AC_PREWORLD_OPERATION_SUBMIT_CREATE,
                0x50000020u, true) ||
            AcPreWorldCreationShouldPublishReturnedName(
                AC_PREWORLD_TERMINAL_INDETERMINATE,
                AC_PREWORLD_OPERATION_SUBMIT_CREATE,
                0u, true) ||
            AcPreWorldCreationShouldPublishReturnedName(
                AC_PREWORLD_TERMINAL_SUCCEEDED,
                AC_PREWORLD_OPERATION_APPLY_PROPOSAL,
                0x50000020u, true)) return 84;
    }
    return 0;
}

// A created character's identity against the snapshot.
static int CheckCreationIdentity() {
    {
        AcPreWorldSnapshot snapshot{};
        snapshot.header.flags =
            AC_PREWORLD_SNAPSHOT_VALID |
            AC_PREWORLD_SNAPSHOT_COMPLETE;
        snapshot.header.mode =
            AC_PREWORLD_MODE_CHARACTER_LIST;
        snapshot.header.bridge_epoch = 6u;
        snapshot.header.availability =
            AC_PREWORLD_AVAILABLE_DELETE;
        snapshot.header.generation_lo = 20u;
        snapshot.header.identity_count = 1u;
        AcPreWorldIdentity& identity = snapshot.identities[0];
        identity.gid = 0x50000021u;
        identity.flags =
            AC_PREWORLD_IDENTITY_VALID |
            AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID |
            AC_PREWORLD_IDENTITY_ENTER_ELIGIBLE |
            AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE;
        memcpy(identity.display_name, "+Exactname", 11u);
        AcPreWorldOperationMailbox mailbox{};
        mailbox.request_id_lo = 3u;
        mailbox.request_id_hi = 4u;
        mailbox.bridge_epoch = 6u;
        mailbox.expected_generation_lo = 20u;
        mailbox.target_gid = identity.gid;
        AcPreWorldDeletionRequest request{};
        request.schema = AC_PREWORLD_DELETION_REQUEST_SCHEMA;
        request.request_id_lo = 3u;
        request.request_id_hi = 4u;
        memcpy(request.confirmed_name, "+Exactname", 11u);
        if (AcPreWorldDeletionValidateRequest(
                snapshot, mailbox, request) !=
                AC_PREWORLD_ERROR_NONE) return 89;
        if (AcPreWorldDeletionValidateEnvelope(
                snapshot, 6u, mailbox, request) !=
                AC_PREWORLD_ERROR_NONE) return 98;
        mailbox.expected_generation_lo = 19u;
        if (AcPreWorldDeletionValidateEnvelope(
                snapshot, 6u, mailbox, request) !=
                AC_PREWORLD_ERROR_STALE_GENERATION) return 99;
        mailbox.expected_generation_lo = 20u;
        mailbox.bridge_epoch = 5u;
        if (AcPreWorldDeletionValidateEnvelope(
                snapshot, 6u, mailbox, request) !=
                AC_PREWORLD_ERROR_STALE_BRIDGE_EPOCH) return 100;
        mailbox.bridge_epoch = 6u;
        memcpy(request.confirmed_name, "Exactname", 10u);
        if (AcPreWorldDeletionValidateRequest(
                snapshot, mailbox, request) !=
                AC_PREWORLD_ERROR_NAME_CONFIRMATION_MISMATCH)
            return 90;
        memset(request.confirmed_name, 0,
               sizeof(request.confirmed_name));
        memcpy(request.confirmed_name, "+exactname", 11u);
        if (AcPreWorldDeletionValidateRequest(
                snapshot, mailbox, request) !=
                AC_PREWORLD_ERROR_NAME_CONFIRMATION_MISMATCH)
            return 91;
        if (AcPreWorldDeletionSucceeded(
                snapshot, 20u, identity.gid)) return 92;
        snapshot.header.generation_lo = 21u;
        identity.flags &=
            ~(AC_PREWORLD_IDENTITY_ENTER_ELIGIBLE |
              AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE);
        identity.flags |=
            AC_PREWORLD_IDENTITY_SOFT_DELETED;
        identity.greyed_seconds = 86400u;
        if (!AcPreWorldDeletionSucceeded(
                snapshot, 20u, identity.gid)) return 93;
        if (AcPreWorldDeletionSucceeded(
                snapshot, 20u, identity.gid + 1u)) return 94;
        identity.greyed_seconds = 0u;
        if (AcPreWorldDeletionSucceeded(
                snapshot, 20u, identity.gid)) return 95;
    }

    {
        static AcPreWorldExtension extension{};
        Initialize(extension);
        extension.mailbox.publish_seq = 11u;
        extension.mailbox.accepted_seq = 10u;
        extension.mailbox.dispatch_state =
            AC_PREWORLD_DISPATCH_NONE;
        extension.mailbox.operation =
            AC_PREWORLD_OPERATION_DELETE;
        extension.deletion_request.schema =
            AC_PREWORLD_DELETION_REQUEST_SCHEMA;
        extension.deletion_request.request_id_lo =
            extension.mailbox.request_id_lo;
        extension.deletion_request.request_id_hi =
            extension.mailbox.request_id_hi;
        memcpy(
            extension.deletion_request.confirmed_name,
            "Recoverable", 12u);
        if (AcPreWorldRecoverRetainedTransport(
                extension, 7u) !=
            AC_PREWORLD_RECOVERY_PRESERVED_PENDING) return 96;
        extension.deletion_request.request_id_lo++;
        if (AcPreWorldRecoverRetainedTransport(
                extension, 7u) !=
              AC_PREWORLD_RECOVERY_DISCARDED_INVALID_PENDING)
            return 97;
    }
    return 0;
}

// Reading a creation proposal, attribute limits and free trained skills.
static int CheckCreationProposals() {
    {
        AcPreWorldCreationProposal echo{};
        echo.schema = AC_PREWORLD_CREATION_PROPOSAL_SCHEMA;
        echo.catalog_generation_lo = 7u;
        echo.heritage_key = 2u;
        echo.gender_key = 1u;
        echo.template_index = 3;
        echo.start_area = 2u;
        echo.skill_count = 2u;
        echo.attributes[0] = 40u;
        echo.attributes[1] = 50u;
        echo.skill_levels[0] = 1u;
        echo.skill_levels[1] = 2u;

        AcPreWorldCreationProposal proposal = echo;
        if (AcPreWorldClassifyBasicCreationMutation(proposal, echo) !=
            AC_PREWORLD_BASIC_MUTATION_NONE) return 101;

        proposal.heritage_key = 1u;
        if (AcPreWorldClassifyBasicCreationMutation(proposal, echo) !=
            AC_PREWORLD_BASIC_MUTATION_HERITAGE) return 102;
        AcPreWorldCreationProposal observed = echo;
        observed.heritage_key = 1u;
        observed.start_area = 0u;
        if (!AcPreWorldBasicCreationMutationTargetMatches(
                AC_PREWORLD_BASIC_MUTATION_HERITAGE,
                proposal, observed)) return 103;

        proposal = echo;
        proposal.gender_key = 2u;
        if (AcPreWorldClassifyBasicCreationMutation(proposal, echo) !=
            AC_PREWORLD_BASIC_MUTATION_GENDER) return 104;
        observed = echo;
        observed.gender_key = 2u;
        if (!AcPreWorldBasicCreationMutationTargetMatches(
                AC_PREWORLD_BASIC_MUTATION_GENDER,
                proposal, observed)) return 105;

        proposal = echo;
        proposal.template_index = 1;
        if (AcPreWorldClassifyBasicCreationMutation(proposal, echo) !=
            AC_PREWORLD_BASIC_MUTATION_TEMPLATE) return 106;
        observed = echo;
        observed.template_index = 1;
        observed.attributes[0] = 100u;
        observed.skill_levels[0] = 3u;
        if (!AcPreWorldBasicCreationMutationTargetMatches(
                AC_PREWORLD_BASIC_MUTATION_TEMPLATE,
                proposal, observed)) return 107;

        proposal = echo;
        proposal.start_area = 1u;
        if (AcPreWorldClassifyBasicCreationMutation(proposal, echo) !=
            AC_PREWORLD_BASIC_MUTATION_START_AREA) return 108;
        observed = echo;
        observed.start_area = 1u;
        if (!AcPreWorldBasicCreationMutationTargetMatches(
                AC_PREWORLD_BASIC_MUTATION_START_AREA,
                proposal, observed)) return 109;

        proposal = echo;
        proposal.heritage_key = 1u;
        proposal.gender_key = 2u;
        if (AcPreWorldClassifyBasicCreationMutation(proposal, echo) !=
            AC_PREWORLD_BASIC_MUTATION_OTHER) return 110;
        if (AcPreWorldBasicCreationMutationTargetMatches(
                AC_PREWORLD_BASIC_MUTATION_HERITAGE,
                proposal, echo)) return 111;

        if (!AcPreWorldCreationGenerationAdvanced(
                2u, 3u)) return 112;
        if (AcPreWorldCreationGenerationAdvanced(
                2u, 2u)) return 113;
        if (AcPreWorldCreationGenerationAdvanced(
                3u, 2u)) return 114;
        if (AcPreWorldCreationGenerationAdvanced(
                0u, 1u)) return 115;
        observed = echo;
        if (!AcPreWorldCreationProposalBytesMatch(
                observed, echo)) return 116;
          observed.requested_name[0] = 'A';
          if (AcPreWorldCreationProposalBytesMatch(
                  observed, echo)) return 117;
          observed = echo;
          observed.catalog_generation_lo = 8u;
          if (!AcPreWorldCreationNativeEchoMatches(
                  echo, observed)) return 118;
          observed.flags = 1u;
          if (AcPreWorldCreationNativeEchoMatches(
                  echo, observed)) return 119;
          observed = echo;
          observed._reserved[0] = 1u;
          if (AcPreWorldCreationNativeEchoMatches(
                  echo, observed)) return 120;
      }

      {
          uint8_t native_state[0x220u] = {};
          uint32_t skill_levels[2] = {1u, 3u};
          *reinterpret_cast<uint32_t*>(
              native_state + 0xD4u) = 2u;
          *reinterpret_cast<uint32_t*>(
              native_state + 0xD8u) = 1u;
          *reinterpret_cast<int32_t*>(
              native_state + 0x180u) = 4;
          *reinterpret_cast<uint32_t*>(
              native_state + 0x184u) = 50u;
          *reinterpret_cast<uint32_t*>(
              native_state + 0x1ACu) = 2u;
          *reinterpret_cast<uintptr_t*>(
              native_state + 0x1B0u) =
                  reinterpret_cast<uintptr_t>(skill_levels);
          memcpy(native_state + 0x1D0u, "Readername", 11u);
          *reinterpret_cast<uint32_t*>(
              native_state + 0x1F8u) = 3u;
          AcPreWorldCreationProposal proposal{};
          if (!AcPreWorldReadNativeCreationProposal(
                  reinterpret_cast<uintptr_t>(native_state),
                  0x100000002ull, &proposal) ||
              proposal.schema !=
                  AC_PREWORLD_CREATION_PROPOSAL_SCHEMA ||
              proposal.catalog_generation_lo != 2u ||
              proposal.catalog_generation_hi != 1u ||
              proposal.heritage_key != 2u ||
              proposal.gender_key != 1u ||
              proposal.template_index != 4 ||
              proposal.attributes[0] != 50u ||
              proposal.skill_count != 2u ||
              proposal.skill_levels[0] != 1u ||
              proposal.skill_levels[1] != 3u ||
              strcmp(proposal.requested_name, "Readername") != 0 ||
              proposal.start_area != 3u) return 121;
            *reinterpret_cast<uint32_t*>(
                native_state + 0x1ACu) =
                    AC_PREWORLD_CREATION_MAX_SKILLS + 1u;
            uint32_t failure = AC_PREWORLD_CREATION_READ_NONE;
            if (AcPreWorldReadNativeCreationProposal(
                    reinterpret_cast<uintptr_t>(native_state),
                    2u, &proposal, &failure) ||
                failure != AC_PREWORLD_CREATION_READ_SKILLS) return 122;
            memset(native_state + 0x1D0u, 'A', 33u);
            *reinterpret_cast<uint32_t*>(
                native_state + 0x1ACu) = 0u;
            failure = AC_PREWORLD_CREATION_READ_NONE;
            if (AcPreWorldReadNativeCreationProposal(
                    reinterpret_cast<uintptr_t>(native_state),
                    2u, &proposal, &failure) ||
                failure != AC_PREWORLD_CREATION_READ_NAME) return 123;
        }

    // Attributes step by one, as retail spends them (#2163), within 10..100.
    if (!AcPreWorldCreationAttributeValid(10u) ||
        !AcPreWorldCreationAttributeValid(37u) ||
        !AcPreWorldCreationAttributeValid(100u)) return 124;
    if (AcPreWorldCreationAttributeValid(9u) ||
        AcPreWorldCreationAttributeValid(101u)) return 125;

    // #2155: a free trained skill is locked at trained: a heritage entry {normalCost 0, ...} (today's
    // Arcane Lore, {0, 2}), else a base option costing 0 to train (Run); a priced heritage entry ({4, 6})
    // wins over a free base option and floors nothing; another heritage or an unlisted skill is not affected.
    {
        static AcPreWorldCreationCatalog catalog;
        memset(&catalog, 0, sizeof(catalog));
        catalog.header.option_count = 4u;
        const uint32_t entry_flags =
            AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT |
            AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID |
            AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
        catalog.options[0].kind = AC_PREWORLD_CREATION_OPTION_SKILL;
        catalog.options[0].native_index = 14u;
        catalog.options[0].heritage_key = 1u;
        catalog.options[0].flags = entry_flags;
        catalog.options[0].value0 = 0;
        catalog.options[0].value1 = 2;
        catalog.options[1] = catalog.options[0];
        catalog.options[1].native_index = 6u;
        catalog.options[1].value0 = 4;
        catalog.options[1].value1 = 6;
        // Base options (heritage 0): Run free to train, and Melee Defense free too but priced by heritage 1.
        catalog.options[2].kind = AC_PREWORLD_CREATION_OPTION_SKILL;
        catalog.options[2].native_index = 24u;
        catalog.options[2].flags = AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID |
            AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
        catalog.options[2].value0 = 0;
        catalog.options[2].value1 = 4;
        catalog.options[3] = catalog.options[2];
        catalog.options[3].native_index = 6u;
        if (AcPreWorldCreationSkillFloor(catalog, 1u, 14u) != 2u) return 126;
        if (AcPreWorldCreationSkillFloor(catalog, 1u, 6u) != 0u) return 127;
        if (AcPreWorldCreationSkillFloor(catalog, 2u, 14u) != 0u ||
            AcPreWorldCreationSkillFloor(catalog, 1u, 15u) != 0u) return 128;
        if (AcPreWorldCreationSkillFloor(catalog, 1u, 24u) != 2u ||
            AcPreWorldCreationSkillFloor(catalog, 2u, 6u) != 2u) return 129;
    }
    return 0;
}

int main() {
    if (const int failure = CheckRetainedTransportRecovery()) return failure;
    if (const int failure = CheckResultPublication()) return failure;
    if (const int failure = CheckCreationResults()) return failure;
    if (const int failure = CheckCreationIdentity()) return failure;
    if (const int failure = CheckCreationProposals()) return failure;
    return 0;
}
