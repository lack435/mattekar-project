// character_recovery.h -- retained ADR 0018 operation reconciliation.
#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

enum AcCharacterRecoveryDisposition {
    AC_CHARACTER_RECOVERY_NO_REQUEST = 0,
    AC_CHARACTER_RECOVERY_CLEARED_ACKNOWLEDGED = 1,
    AC_CHARACTER_RECOVERY_READVERTISED = 2,
    AC_CHARACTER_RECOVERY_PUBLISHED_CANCELLED = 3,
    AC_CHARACTER_RECOVERY_PUBLISHED_INDETERMINATE = 4,
};

static inline bool AcCharacterRecoveryTerminalStateValid(uint32_t state) {
    return state >= AC_CHARACTER_TERMINAL_SUCCEEDED &&
           state <= AC_CHARACTER_TERMINAL_INDETERMINATE;
}

static inline bool AcCharacterRecoveryHasAcceptedRequest(
        const AcCharacterOperationMailbox& mailbox) {
    return mailbox.accepted_seq != 0u &&
           (mailbox.request_id_lo != 0u || mailbox.request_id_hi != 0u);
}

static inline bool AcCharacterRecoveryResultMatches(
        const AcCharacterOperationMailbox& mailbox,
        const AcCharacterOperationResultControl& control,
        const AcCharacterOperationResult& result) {
    return AcCharacterRecoveryHasAcceptedRequest(mailbox) &&
           (control.flags & AC_CHARACTER_RESULT_TERMINAL) != 0u &&
           result.published_seq != 0u &&
           result.published_seq == control.result_publish_seq &&
           result.request_seq == mailbox.accepted_seq &&
           result.request_id_lo == mailbox.request_id_lo &&
           result.request_id_hi == mailbox.request_id_hi &&
           AcCharacterRecoveryTerminalStateValid(result.terminal_state);
}

static inline void AcCharacterRecoveryClearMailbox(
        AcCharacterOperationMailbox& mailbox, uint32_t bridge_epoch) {
    const uint32_t publish_seq = mailbox.publish_seq;
    const uint32_t accepted_seq = mailbox.accepted_seq;
    const uint32_t terminal_ack_seq = mailbox.terminal_ack_seq;
    memset(&mailbox, 0, sizeof(mailbox));
    mailbox.publish_seq = publish_seq;
    mailbox.accepted_seq = accepted_seq;
    mailbox.terminal_ack_seq = terminal_ack_seq;
    mailbox.schema = AC_CHARACTER_MAILBOX_SCHEMA;
    mailbox.bridge_epoch = bridge_epoch;
}

static inline bool AcCharacterRecoveryRepairInterruptedResult(
        AcCharacterExtension& extension) {
    AcCharacterOperationMailbox& mailbox = extension.mailbox;
    AcCharacterOperationResultControl& control = extension.result_control;
    AcCharacterOperationResult& result = extension.result;
    if ((control.seq & 1u) == 0u) return false;

    const uint32_t retained_seq = control.result_publish_seq;
    const bool sequence_valid =
        result.published_seq == retained_seq ||
        result.published_seq == AcBridge_CharacterSeqNext(retained_seq);
    const bool result_valid =
        sequence_valid &&
        AcCharacterRecoveryHasAcceptedRequest(mailbox) &&
        (control.flags & AC_CHARACTER_RESULT_TERMINAL) != 0u &&
        result.published_seq != 0u &&
        result.request_seq == mailbox.accepted_seq &&
        result.request_id_lo == mailbox.request_id_lo &&
        result.request_id_hi == mailbox.request_id_hi &&
        AcCharacterRecoveryTerminalStateValid(result.terminal_state);

    if (result_valid) {
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(&control.result_publish_seq),
            static_cast<long>(result.published_seq));
        control.flags |= AC_CHARACTER_RESULT_TERMINAL;
    } else {
        memset(&result, 0, sizeof(result));
        control.flags = AC_CHARACTER_RESULT_NONE;
      }
      _ReadWriteBarrier();
      AcBridge_CharacterCompleteNonzeroEven(&control.seq);
      return result_valid;
  }

static inline uint32_t AcCharacterRecoveryPublishTerminal(
        AcCharacterExtension& extension, uint32_t bridge_epoch,
        uint32_t terminal_state) {
    AcCharacterOperationMailbox& mailbox = extension.mailbox;
    AcCharacterOperationResultControl& control = extension.result_control;
    AcCharacterOperationResult& result = extension.result;
    const uint32_t result_seq =
        AcBridge_CharacterSeqNext(control.result_publish_seq);

    AcCharacterOperationResult next{};
    next.request_seq = mailbox.accepted_seq;
    next.request_id_lo = mailbox.request_id_lo;
    next.request_id_hi = mailbox.request_id_hi;
    next.submitted_bridge_epoch = mailbox.bridge_epoch;
    next.submitted_player_epoch = mailbox.player_epoch;
    next.player_iid = mailbox.player_iid;
    next.operation = mailbox.operation;
    next.target_id = mailbox.target_id;
    next.terminal_state = terminal_state;
    next.error_code = AC_CHARACTER_ERROR_BRIDGE_RESET;

    AcBridge_CharacterResultBegin(&control);
    control.schema = AC_CHARACTER_RESULT_SCHEMA;
    control.flags =
        AC_CHARACTER_RESULT_TERMINAL | AC_CHARACTER_RESULT_RECONCILED;
    control.bridge_epoch = bridge_epoch;
    result = next;
    _ReadWriteBarrier();
    _InterlockedExchange(
        reinterpret_cast<long volatile*>(&result.published_seq),
        static_cast<long>(result_seq));
    _ReadWriteBarrier();
    _InterlockedExchange(
        reinterpret_cast<long volatile*>(&control.result_publish_seq),
        static_cast<long>(result_seq));
    AcBridge_CharacterResultEnd(&control);

    mailbox.terminal_request_seq = mailbox.accepted_seq;
    mailbox.terminal_result_seq = result_seq;
    mailbox.terminal_state = terminal_state;
    mailbox.dispatch_state = AC_CHARACTER_DISPATCH_TERMINAL;
    return result_seq;
}

// Reconcile one retained single-slot transport while the shared input mutex is
// held. The function never dispatches or replays a client-owned operation.
static inline AcCharacterRecoveryDisposition
AcCharacterRecoverRetainedTransport(
        AcCharacterExtension& extension, uint32_t bridge_epoch) {
    AcCharacterOperationMailbox& mailbox = extension.mailbox;
    AcCharacterOperationResultControl& control = extension.result_control;
    AcCharacterOperationResult& result = extension.result;

    AcCharacterRecoveryRepairInterruptedResult(extension);
    if (AcCharacterRecoveryResultMatches(mailbox, control, result)) {
        if (mailbox.terminal_ack_seq == result.published_seq) {
            AcCharacterRecoveryClearMailbox(mailbox, bridge_epoch);
            control.bridge_epoch = bridge_epoch;
            return AC_CHARACTER_RECOVERY_CLEARED_ACKNOWLEDGED;
        }
        mailbox.terminal_request_seq = result.request_seq;
        mailbox.terminal_result_seq = result.published_seq;
        mailbox.terminal_state = result.terminal_state;
        mailbox.dispatch_state = AC_CHARACTER_DISPATCH_TERMINAL;
        mailbox.bridge_epoch = bridge_epoch;
        control.bridge_epoch = bridge_epoch;
        return AC_CHARACTER_RECOVERY_READVERTISED;
    }

    if (!AcCharacterRecoveryHasAcceptedRequest(mailbox)) {
        AcCharacterRecoveryClearMailbox(mailbox, bridge_epoch);
        control.bridge_epoch = bridge_epoch;
        return AC_CHARACTER_RECOVERY_NO_REQUEST;
    }

    const bool provably_not_dispatched =
        mailbox.dispatch_state ==
        AC_CHARACTER_DISPATCH_ACCEPTED_NOT_DISPATCHED;
    const uint32_t terminal_state = provably_not_dispatched
        ? AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH
        : AC_CHARACTER_TERMINAL_INDETERMINATE;
    AcCharacterRecoveryPublishTerminal(
        extension, bridge_epoch, terminal_state);
    mailbox.bridge_epoch = bridge_epoch;
    control.bridge_epoch = bridge_epoch;
    return provably_not_dispatched
        ? AC_CHARACTER_RECOVERY_PUBLISHED_CANCELLED
        : AC_CHARACTER_RECOVERY_PUBLISHED_INDETERMINATE;
}
