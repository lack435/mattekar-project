// preworld_recovery.h -- retained ADR 0020 operation reconciliation.
#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"
#include "preworld_creation_policy.h"
#include "preworld_deletion_policy.h"

enum AcPreWorldRecoveryDisposition {
    AC_PREWORLD_RECOVERY_NO_REQUEST = 0,
    AC_PREWORLD_RECOVERY_CLEARED_ACKNOWLEDGED = 1,
    AC_PREWORLD_RECOVERY_READVERTISED = 2,
    AC_PREWORLD_RECOVERY_PUBLISHED_CANCELLED = 3,
    AC_PREWORLD_RECOVERY_PUBLISHED_INDETERMINATE = 4,
    AC_PREWORLD_RECOVERY_BLOCKED_BY_UNACKNOWLEDGED_RESULT = 5,
    AC_PREWORLD_RECOVERY_PRESERVED_PENDING = 6,
    AC_PREWORLD_RECOVERY_DISCARDED_INVALID_PENDING = 7,
};

enum AcPreWorldAcknowledgedResultDisposition {
    AC_PREWORLD_ACKNOWLEDGED_RESULT_NONE = 0,
    AC_PREWORLD_ACKNOWLEDGED_RESULT_CLEARED = 1,
    AC_PREWORLD_ACKNOWLEDGED_RESULT_RECONCILED = 2,
    AC_PREWORLD_ACKNOWLEDGED_RESULT_RETIRED_FOR_PENDING = 3,
};

static inline uint32_t AcPreWorldRecoveryNextNonzero(uint32_t value) {
    ++value;
    return value == 0u ? 1u : value;
}

static inline bool AcPreWorldRecoveryTerminalStateValid(uint32_t state) {
    return state >= AC_PREWORLD_TERMINAL_SUCCEEDED &&
           state <= AC_PREWORLD_TERMINAL_CANCELLED_BEFORE_DISPATCH;
}

static inline bool AcPreWorldRecoveryHasAcceptedRequest(
        const AcPreWorldOperationMailbox& mailbox) {
    return mailbox.accepted_seq != 0u &&
           mailbox.publish_seq == mailbox.accepted_seq &&
           (mailbox.request_id_lo != 0u || mailbox.request_id_hi != 0u);
}

static inline bool AcPreWorldRecoveryPendingPayloadValid(
        const AcPreWorldExtension& extension) {
    const AcPreWorldOperationMailbox& mailbox = extension.mailbox;
    if (mailbox.operation != AC_PREWORLD_OPERATION_DELETE) {
        return true;
    }
    const AcPreWorldDeletionRequest& request =
        extension.deletion_request;
    return request.schema ==
               AC_PREWORLD_DELETION_REQUEST_SCHEMA &&
           request.request_id_lo == mailbox.request_id_lo &&
           request.request_id_hi == mailbox.request_id_hi &&
           request._reserved == 0u &&
           AcPreWorldDeletionNameValid(request.confirmed_name);
}

static inline bool AcPreWorldRecoveryResultStructValid(
        const AcPreWorldOperationResultControl& control,
        const AcPreWorldOperationResult& result) {
    return (control.flags & AC_PREWORLD_RESULT_TERMINAL) != 0u &&
           control.result_publish_seq != 0u &&
           result.published_seq == control.result_publish_seq &&
           result.request_seq != 0u &&
           (result.request_id_lo != 0u || result.request_id_hi != 0u) &&
           AcPreWorldRecoveryTerminalStateValid(result.terminal_state);
}

static inline bool AcPreWorldRecoveryIsCreationOperation(
        uint32_t operation) {
    return operation >= AC_PREWORLD_OPERATION_BEGIN_CREATE &&
           operation <= AC_PREWORLD_OPERATION_CANCEL_CREATE;
}

static inline bool AcPreWorldRecoveryReturnedNameSemanticsValid(
        const AcPreWorldExtension& extension) {
    const AcPreWorldOperationResult& result = extension.result;
    const AcPreWorldCreationResultDetail& detail =
        extension.creation.result;
    const bool returned_name_flagged =
        (detail.flags &
             AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID) != 0u;
    if (!returned_name_flagged) {
        if ((detail.flags &
                AC_PREWORLD_CREATION_RESULT_AUTOMATIC_ENTRY) != 0u) {
            return false;
        }
        for (uint32_t index = 0u;
             index < sizeof(detail.returned_name); ++index) {
            if (detail.returned_name[index] != '\0') return false;
        }
        return true;
    }
    char validated_name[AC_PREWORLD_NAME_MAX] = {};
    const bool name_valid = AcPreWorldCopyBoundedAsciiName(
        detail.returned_name, sizeof(detail.returned_name),
        validated_name, sizeof(validated_name));
    return AcPreWorldCreationShouldPublishReturnedName(
        result.terminal_state, result.operation,
        detail.result_gid, name_valid);
}

static inline void AcPreWorldRecoverySanitizeCreationDetail(
        AcPreWorldExtension& extension) {
    if (!AcPreWorldRecoveryIsCreationOperation(
            extension.result.operation) ||
        extension.creation.result.schema !=
            AC_PREWORLD_CREATION_RESULT_SCHEMA ||
        (extension.creation.result.flags &
             AC_PREWORLD_CREATION_RESULT_VALID) == 0u ||
        AcPreWorldRecoveryReturnedNameSemanticsValid(extension)) {
        return;
    }
    AcBridge_PreWorldResultBegin(&extension.result_control);
    extension.creation.result.flags &=
        ~(AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID |
          AC_PREWORLD_CREATION_RESULT_AUTOMATIC_ENTRY);
    memset(
        extension.creation.result.returned_name, 0,
        sizeof(extension.creation.result.returned_name));
    AcBridge_PreWorldResultEnd(&extension.result_control);
}

static inline bool AcPreWorldRecoveryCreationDetailValid(
        const AcPreWorldExtension& extension) {
    const AcPreWorldOperationResult& result = extension.result;
    if (!AcPreWorldRecoveryIsCreationOperation(result.operation)) {
        return true;
    }
    const AcPreWorldCreationResultDetail& detail =
        extension.creation.result;
    return detail.schema == AC_PREWORLD_CREATION_RESULT_SCHEMA &&
           (detail.flags & AC_PREWORLD_CREATION_RESULT_VALID) != 0u &&
           (detail.flags &
                ~(AC_PREWORLD_CREATION_RESULT_VALID |
                  AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID |
                  AC_PREWORLD_CREATION_RESULT_AUTOMATIC_ENTRY)) == 0u &&
           detail.request_id_lo == result.request_id_lo &&
           detail.request_id_hi == result.request_id_hi &&
           detail._reserved[0] == 0u &&
           detail._reserved[1] == 0u &&
           AcPreWorldRecoveryReturnedNameSemanticsValid(extension);
}

static inline bool AcPreWorldRecoveryExtensionResultValid(
        const AcPreWorldExtension& extension) {
    return AcPreWorldRecoveryResultStructValid(
               extension.result_control, extension.result) &&
           AcPreWorldRecoveryCreationDetailValid(extension);
}

static inline bool AcPreWorldRecoveryResultMatches(
        const AcPreWorldOperationMailbox& mailbox,
        const AcPreWorldOperationResultControl& control,
        const AcPreWorldOperationResult& result) {
    return AcPreWorldRecoveryHasAcceptedRequest(mailbox) &&
           AcPreWorldRecoveryResultStructValid(control, result) &&
           result.request_seq == mailbox.accepted_seq &&
           result.request_id_lo == mailbox.request_id_lo &&
           result.request_id_hi == mailbox.request_id_hi;
}

static inline bool AcPreWorldRecoveryExtensionResultMatches(
        const AcPreWorldExtension& extension) {
    return AcPreWorldRecoveryResultMatches(
               extension.mailbox, extension.result_control,
               extension.result) &&
           AcPreWorldRecoveryCreationDetailValid(extension);
}

static inline void AcPreWorldRecoveryClearMailbox(
        AcPreWorldOperationMailbox& mailbox, uint32_t bridge_epoch) {
    const uint32_t publish_seq = mailbox.publish_seq;
    const uint32_t accepted_seq = mailbox.accepted_seq;
    const uint32_t terminal_ack_seq = mailbox.terminal_ack_seq;
    memset(&mailbox, 0, sizeof(mailbox));
    mailbox.publish_seq = publish_seq;
    mailbox.accepted_seq = accepted_seq;
    mailbox.terminal_ack_seq = terminal_ack_seq;
    mailbox.schema = AC_PREWORLD_MAILBOX_SCHEMA;
    mailbox.bridge_epoch = bridge_epoch;
}

static inline bool AcPreWorldRecoveryRepairInterruptedResult(
        AcPreWorldExtension& extension) {
    AcPreWorldOperationMailbox& mailbox = extension.mailbox;
    AcPreWorldOperationResultControl& control =
        extension.result_control;
    AcPreWorldOperationResult& result = extension.result;
    if ((control.seq & 1u) == 0u) return false;

    const uint32_t retained_seq = control.result_publish_seq;
    const bool sequence_valid =
        result.published_seq == retained_seq ||
        result.published_seq ==
            AcPreWorldRecoveryNextNonzero(retained_seq);
    const bool result_valid =
        sequence_valid &&
        AcPreWorldRecoveryHasAcceptedRequest(mailbox) &&
        (control.flags & AC_PREWORLD_RESULT_TERMINAL) != 0u &&
        result.published_seq != 0u &&
        result.request_seq == mailbox.accepted_seq &&
        result.request_id_lo == mailbox.request_id_lo &&
        result.request_id_hi == mailbox.request_id_hi &&
        AcPreWorldRecoveryTerminalStateValid(
            result.terminal_state) &&
        AcPreWorldRecoveryCreationDetailValid(extension);

    if (result_valid) {
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(
                &control.result_publish_seq),
            static_cast<long>(result.published_seq));
        control.flags |= AC_PREWORLD_RESULT_TERMINAL;
    } else {
        memset(&result, 0, sizeof(result));
        control.flags = AC_PREWORLD_RESULT_NONE;
    }
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&control.seq);
    return result_valid;
}

static inline uint32_t AcPreWorldRecoveryPublishTerminal(
        AcPreWorldExtension& extension, uint32_t bridge_epoch,
        uint32_t terminal_state) {
    AcPreWorldOperationMailbox& mailbox = extension.mailbox;
    AcPreWorldOperationResultControl& control =
        extension.result_control;
    AcPreWorldOperationResult& result = extension.result;
    const uint32_t result_seq =
        AcPreWorldRecoveryNextNonzero(control.result_publish_seq);

    AcPreWorldOperationResult next{};
    next.request_seq = mailbox.accepted_seq;
    next.request_id_lo = mailbox.request_id_lo;
    next.request_id_hi = mailbox.request_id_hi;
    next.submitted_bridge_epoch = mailbox.bridge_epoch;
    next.observed_generation_lo =
        extension.snapshot.header.generation_lo;
    next.observed_generation_hi =
        extension.snapshot.header.generation_hi;
    next.operation = mailbox.operation;
    next.target_gid = mailbox.target_gid;
    next.terminal_state = terminal_state;
    next.error_code = AC_PREWORLD_ERROR_BRIDGE_RESET;
    next.observed_mode = extension.snapshot.header.mode;
    next.observed_selected_gid =
        extension.snapshot.header.selected_gid;

    AcPreWorldCreationResultDetail creation_detail{};
    creation_detail.schema = AC_PREWORLD_CREATION_RESULT_SCHEMA;
    if (AcPreWorldRecoveryIsCreationOperation(next.operation)) {
        creation_detail.flags =
            AC_PREWORLD_CREATION_RESULT_VALID;
        creation_detail.request_id_lo = next.request_id_lo;
        creation_detail.request_id_hi = next.request_id_hi;
    }

    AcBridge_PreWorldResultBegin(&control);
    control.schema = AC_PREWORLD_RESULT_SCHEMA;
    control.flags =
        AC_PREWORLD_RESULT_TERMINAL |
        AC_PREWORLD_RESULT_RECONCILED;
    control.bridge_epoch = bridge_epoch;
    extension.creation.result = creation_detail;
    result = next;
    _ReadWriteBarrier();
    _InterlockedExchange(
        reinterpret_cast<long volatile*>(&result.published_seq),
        static_cast<long>(result_seq));
    _InterlockedExchange(
        reinterpret_cast<long volatile*>(
            &control.result_publish_seq),
        static_cast<long>(result_seq));
    AcBridge_PreWorldResultEnd(&control);

    mailbox.terminal_request_seq = mailbox.accepted_seq;
    mailbox.terminal_result_seq = result_seq;
    mailbox.terminal_state = terminal_state;
    mailbox.dispatch_state = AC_PREWORLD_DISPATCH_TERMINAL;
    return result_seq;
}

// Reconcile one retained single-slot transport while the shared input mutex is
// held. The function never dispatches or replays a client-owned operation.
static inline AcPreWorldAcknowledgedResultDisposition
AcPreWorldConsumeAcknowledgedResult(
        AcPreWorldExtension& extension, uint32_t bridge_epoch) {
    AcPreWorldOperationMailbox& mailbox = extension.mailbox;
    if (!AcPreWorldRecoveryExtensionResultValid(extension) ||
        mailbox.terminal_ack_seq !=
            extension.result.published_seq) {
        return AC_PREWORLD_ACKNOWLEDGED_RESULT_NONE;
    }
    if (mailbox.publish_seq != mailbox.accepted_seq) {
        AcBridge_PreWorldResultBegin(&extension.result_control);
        extension.result_control.schema =
            AC_PREWORLD_RESULT_SCHEMA;
        extension.result_control.flags = 0u;
        extension.result_control.bridge_epoch = bridge_epoch;
        extension.result = AcPreWorldOperationResult{};
        AcBridge_PreWorldResultEnd(&extension.result_control);
        mailbox.terminal_ack_seq = 0u;
        mailbox.terminal_request_seq = 0u;
        mailbox.terminal_result_seq = 0u;
        mailbox.terminal_state = AC_PREWORLD_TERMINAL_NONE;
        return
            AC_PREWORLD_ACKNOWLEDGED_RESULT_RETIRED_FOR_PENDING;
    }
    if (AcPreWorldRecoveryExtensionResultMatches(extension) ||
        !AcPreWorldRecoveryHasAcceptedRequest(mailbox)) {
        AcPreWorldRecoveryClearMailbox(mailbox, bridge_epoch);
        return AC_PREWORLD_ACKNOWLEDGED_RESULT_CLEARED;
    }
    AcPreWorldRecoveryPublishTerminal(
        extension, bridge_epoch,
        AC_PREWORLD_TERMINAL_INDETERMINATE);
    return AC_PREWORLD_ACKNOWLEDGED_RESULT_RECONCILED;
}

static inline AcPreWorldRecoveryDisposition
AcPreWorldRecoverRetainedTransport(
        AcPreWorldExtension& extension, uint32_t bridge_epoch) {
    AcPreWorldOperationMailbox& mailbox = extension.mailbox;
    AcPreWorldOperationResultControl& control =
        extension.result_control;
    AcPreWorldOperationResult& result = extension.result;

    AcPreWorldRecoveryRepairInterruptedResult(extension);
    AcPreWorldRecoverySanitizeCreationDetail(extension);
    if (AcPreWorldRecoveryExtensionResultMatches(extension)) {
        if (mailbox.terminal_ack_seq == result.published_seq) {
            AcPreWorldRecoveryClearMailbox(mailbox, bridge_epoch);
            control.bridge_epoch = bridge_epoch;
            return AC_PREWORLD_RECOVERY_CLEARED_ACKNOWLEDGED;
        }
        mailbox.terminal_request_seq = result.request_seq;
        mailbox.terminal_result_seq = result.published_seq;
        mailbox.terminal_state = result.terminal_state;
        mailbox.dispatch_state = AC_PREWORLD_DISPATCH_TERMINAL;
        mailbox.bridge_epoch = bridge_epoch;
        control.bridge_epoch = bridge_epoch;
        return AC_PREWORLD_RECOVERY_READVERTISED;
    }

    if (mailbox.publish_seq != mailbox.accepted_seq) {
        const bool exact_pending =
            mailbox.publish_seq ==
                AcPreWorldRecoveryNextNonzero(
                    mailbox.accepted_seq) &&
            mailbox.dispatch_state ==
                AC_PREWORLD_DISPATCH_NONE &&
            (mailbox.request_id_lo != 0u ||
             mailbox.request_id_hi != 0u) &&
            AcPreWorldRecoveryPendingPayloadValid(extension);
        if (exact_pending) {
            // The writer published this request, but the previous bridge never
            // accepted it. Preserve the complete payload. Admission under the
            // new epoch will reject it safely as stale without dispatching.
            control.bridge_epoch = bridge_epoch;
            return AC_PREWORLD_RECOVERY_PRESERVED_PENDING;
        }
        // A malformed pending sequence cannot produce an acknowledgeable
        // terminal. Consume the sequence and clear its payload atomically
        // under the caller-held input mutex.
        mailbox.publish_seq = mailbox.accepted_seq;
        AcPreWorldRecoveryClearMailbox(mailbox, bridge_epoch);
        control.bridge_epoch = bridge_epoch;
        return
            AC_PREWORLD_RECOVERY_DISCARDED_INVALID_PENDING;
    }

    if (!AcPreWorldRecoveryHasAcceptedRequest(mailbox)) {
        AcPreWorldRecoveryClearMailbox(mailbox, bridge_epoch);
        control.bridge_epoch = bridge_epoch;
        return AC_PREWORLD_RECOVERY_NO_REQUEST;
    }

    if (AcPreWorldRecoveryExtensionResultValid(extension) &&
        mailbox.terminal_ack_seq != result.published_seq) {
        mailbox.bridge_epoch = bridge_epoch;
        control.bridge_epoch = bridge_epoch;
        return
            AC_PREWORLD_RECOVERY_BLOCKED_BY_UNACKNOWLEDGED_RESULT;
    }

    const bool provably_not_dispatched =
        mailbox.dispatch_state ==
            AC_PREWORLD_DISPATCH_ACCEPTED_NOT_DISPATCHED;
    const uint32_t terminal_state = provably_not_dispatched
        ? AC_PREWORLD_TERMINAL_CANCELLED_BEFORE_DISPATCH
        : AC_PREWORLD_TERMINAL_INDETERMINATE;
    AcPreWorldRecoveryPublishTerminal(
        extension, bridge_epoch, terminal_state);
    mailbox.bridge_epoch = bridge_epoch;
    control.bridge_epoch = bridge_epoch;
    return provably_not_dispatched
        ? AC_PREWORLD_RECOVERY_PUBLISHED_CANCELLED
        : AC_PREWORLD_RECOVERY_PUBLISHED_INDETERMINATE;
}
