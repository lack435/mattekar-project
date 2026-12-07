// character_operation.cpp -- one-request ADR 0018 advancement state machine.
//
// Admission, stale guards, one-shot native dispatch, immutable terminal
// publication, and authoritative snapshot reconciliation are active.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "character_capture.h"
#include "character_operation.h"
#include "character_operation_policy.h"
#include "character_recovery.h"

namespace {
    const uint64_t CHARACTER_OPERATION_DEADLINE_MS = 10000u;
    const uintptr_t RAISE_ATTRIBUTE_RVA = 0x2A8E90u;
    const uintptr_t RAISE_VITAL_RVA = 0x2A8FA0u;
    const uintptr_t RAISE_SKILL_RVA = 0x2A90B0u;
    const uintptr_t TRAIN_SKILL_RVA = 0x2A91C0u;

    typedef int (__cdecl *RaiseCharacterValueFn)(
        uint32_t target_id, uint32_t exact_cost);

    struct ActiveOperation {
        bool occupied;
        bool native_invoked;
        bool saw_foreign_change;
        bool terminal_pending;
        uint32_t request_seq;
        AcCharacterOperationMailbox request;
        AcCharacterOperationObservation before;
        AcCharacterOperationObservation after;
        uint64_t deadline_tick;
        uint32_t terminal_state;
        uint32_t error_code;
        uint32_t result_flags;
        uint32_t native_result;
    };

    AcBridgeShared* g_shared = nullptr;
    HANDLE g_input_mutex = nullptr;
    ActiveOperation g_active{};

    bool LockInput() {
        if (!g_input_mutex) return false;
        const DWORD wait = WaitForSingleObject(g_input_mutex, 0);
        return AcCharacterOperationMutexAcquired(wait);
    }

    void UnlockInput() {
        if (g_input_mutex) ReleaseMutex(g_input_mutex);
    }

    void Split64(uint64_t value, uint32_t* lo, uint32_t* hi) {
        *lo = static_cast<uint32_t>(value);
        *hi = static_cast<uint32_t>(value >> 32);
    }

    bool ActiveIdentityMatches(
            const AcCharacterOperationMailbox& mailbox) {
        return g_active.occupied &&
            mailbox.accepted_seq == g_active.request_seq &&
            mailbox.request_id_lo == g_active.request.request_id_lo &&
            mailbox.request_id_hi == g_active.request.request_id_hi;
    }

    void QueueTerminal(
            uint32_t terminal_state, uint32_t error_code,
            uint32_t result_flags,
            const AcCharacterOperationObservation& after) {
        g_active.after = after;
        g_active.terminal_state = terminal_state;
        g_active.error_code = error_code;
        g_active.result_flags =
            result_flags | AC_CHARACTER_RESULT_TERMINAL;
        g_active.terminal_pending = true;
    }

    bool PublishQueuedTerminal(AcCharacterExtension& extension) {
        if (!g_active.occupied || !g_active.terminal_pending ||
            !ActiveIdentityMatches(extension.mailbox) ||
            !AcCharacterOperationResultSlotAvailable(
                extension.mailbox, extension.result_control,
                extension.result)) {
            return false;
        }

        AcCharacterOperationMailbox& mailbox = extension.mailbox;
        AcCharacterOperationResultControl& control =
            extension.result_control;
        AcCharacterOperationResult& result = extension.result;
        const uint32_t result_seq =
            AcBridge_CharacterSeqNext(control.result_publish_seq);

        AcCharacterOperationResult next{};
        next.request_seq = g_active.request_seq;
        next.request_id_lo = g_active.request.request_id_lo;
        next.request_id_hi = g_active.request.request_id_hi;
        next.submitted_bridge_epoch = g_active.request.bridge_epoch;
        next.submitted_player_epoch = g_active.request.player_epoch;
        Split64(g_active.after.generation,
                &next.observed_generation_lo,
                &next.observed_generation_hi);
        next.player_iid = g_active.request.player_iid;
        next.operation = g_active.request.operation;
        next.target_id = g_active.request.target_id;
        next.terminal_state = g_active.terminal_state;
        next.error_code = g_active.error_code;
        next.native_result = g_active.native_result;
        next.before_value = g_active.before.base_value;
        next.after_value = g_active.after.base_value;
        next.before_advancement_class =
            g_active.before.advancement_class;
        next.after_advancement_class =
            g_active.after.advancement_class;
        Split64(g_active.before.available_xp,
                &next.before_available_xp_lo,
                &next.before_available_xp_hi);
        Split64(g_active.after.available_xp,
                &next.after_available_xp_lo,
                &next.after_available_xp_hi);
        next.before_available_skill_credits =
            g_active.before.available_skill_credits;
        next.after_available_skill_credits =
            g_active.after.available_skill_credits;

        AcBridge_CharacterResultBegin(&control);
        control.schema = AC_CHARACTER_RESULT_SCHEMA;
        control.flags = g_active.result_flags;
        control.bridge_epoch =
            extension.snapshot.header.bridge_epoch;
        result = next;
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(&result.published_seq),
            static_cast<long>(result_seq));
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(
                &control.result_publish_seq),
            static_cast<long>(result_seq));
        AcBridge_CharacterResultEnd(&control);

        mailbox.terminal_request_seq = g_active.request_seq;
        mailbox.terminal_result_seq = result_seq;
        mailbox.terminal_state = g_active.terminal_state;
        mailbox.dispatch_state = AC_CHARACTER_DISPATCH_TERMINAL;
        g_active = ActiveOperation{};
        return true;
    }

    void ClearAcknowledgedTerminal(AcCharacterExtension& extension) {
        AcCharacterOperationMailbox& mailbox = extension.mailbox;
        if (mailbox.terminal_result_seq != 0u &&
            mailbox.terminal_ack_seq == mailbox.terminal_result_seq) {
            const uint32_t bridge_epoch =
                extension.snapshot.header.bridge_epoch;
            AcCharacterRecoveryClearMailbox(
                mailbox, bridge_epoch != 0u ? bridge_epoch : 1u);
        }
    }

    bool NativeInvokerReady() {
        return AcClientModule() != nullptr;
    }

    uintptr_t NativeReceiverRva(uint32_t operation) {
        switch (operation) {
            case AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1:
            case AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_10:
                return RAISE_ATTRIBUTE_RVA;
            case AC_CHARACTER_OPERATION_RAISE_VITAL_1:
            case AC_CHARACTER_OPERATION_RAISE_VITAL_10:
                return RAISE_VITAL_RVA;
            case AC_CHARACTER_OPERATION_RAISE_SKILL_1:
            case AC_CHARACTER_OPERATION_RAISE_SKILL_10:
                return RAISE_SKILL_RVA;
            case AC_CHARACTER_OPERATION_TRAIN_SKILL:
                return TRAIN_SKILL_RVA;
            default:
                return 0u;
        }
    }

    void DispatchActive(AcCharacterExtension& extension) {
        if (!g_active.occupied || g_active.native_invoked ||
            g_active.terminal_pending) {
            return;
        }

        const uintptr_t receiver_rva =
            NativeReceiverRva(g_active.request.operation);
        HMODULE module = AcClientModule();
        if (!module || receiver_rva == 0u) {
            QueueTerminal(
                AC_CHARACTER_TERMINAL_UNAVAILABLE,
                AC_CHARACTER_ERROR_NATIVE_NOT_READY,
                AC_CHARACTER_RESULT_RECONCILED, g_active.before);
            return;
        }

        if (!LockInput()) return;
        AcCharacterOperationMailbox& mailbox = extension.mailbox;
        if (!ActiveIdentityMatches(mailbox) ||
            mailbox.dispatch_state !=
                AC_CHARACTER_DISPATCH_ACCEPTED_NOT_DISPATCHED) {
            UnlockInput();
            // The slot no longer names this accepted request, so no terminal
            // can be attributed safely. Drop only the process-local copy;
            // retained transport recovery owns any still-identifiable request.
            g_active = ActiveOperation{};
            return;
        }
        mailbox.dispatch_state =
            AC_CHARACTER_DISPATCH_DISPATCHED_AWAITING;
        _ReadWriteBarrier();
        UnlockInput();

        g_active.native_invoked = true;
        g_active.deadline_tick =
            GetTickCount64() + CHARACTER_OPERATION_DEADLINE_MS;
        RaiseCharacterValueFn invoke =
            reinterpret_cast<RaiseCharacterValueFn>(
                reinterpret_cast<uintptr_t>(module) + receiver_rva);
        int returned = 0;
        uint32_t exception_code = 0u;
        __try {
            returned = invoke(
                g_active.request.target_id,
                static_cast<uint32_t>(g_active.before.exact_cost));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            exception_code = 1u;
            returned = 0;
        }
        g_active.native_result =
            exception_code != 0u ? exception_code
                                 : (returned != 0 ? 1u : 0u);

        if (exception_code != 0u) {
            AcCharacterOperationObservation after{};
            AcBridge_QueryCharacterOperationObservation(
                g_active.request.player_iid,
                g_active.request.operation,
                g_active.request.target_id, &after);
            QueueTerminal(
                AC_CHARACTER_TERMINAL_INDETERMINATE,
                AC_CHARACTER_ERROR_NATIVE_EXCEPTION,
                AC_CHARACTER_RESULT_RECONCILED, after);
        } else if (returned == 0) {
            AcCharacterOperationObservation after{};
            AcBridge_QueryCharacterOperationObservation(
                g_active.request.player_iid,
                g_active.request.operation,
                g_active.request.target_id, &after);
            QueueTerminal(
                AC_CHARACTER_TERMINAL_REJECTED,
                AC_CHARACTER_ERROR_NATIVE_REJECTED,
                AC_CHARACTER_RESULT_RECONCILED, after);
        }
    }

    void TickActive(uint32_t player_iid) {
        if (!g_active.occupied || !g_active.native_invoked ||
            g_active.terminal_pending) {
            return;
        }

        AcCharacterOperationObservation observation{};
        AcBridge_QueryCharacterOperationObservation(
            player_iid, g_active.request.operation,
            g_active.request.target_id, &observation);
        const AcCharacterOperationReconciliation reconciliation =
            AcCharacterOperationReconcile(
                {
                    g_active.request.operation,
                    g_active.before.bridge_epoch,
                    g_active.before.player_epoch,
                    g_active.before.player_iid,
                    g_active.before.generation,
                    g_active.before.target_kind,
                    g_active.before.target_id,
                    g_active.before.base_value,
                    g_active.before.expected_after_value,
                    g_active.before.advancement_class,
                    g_active.before.exact_cost,
                    g_active.before.invested_xp,
                    g_active.before.available_xp,
                    g_active.before.available_skill_credits,
                    g_active.deadline_tick
                },
                observation, GetTickCount64());
        if (reconciliation.state == AC_CHARACTER_RECONCILE_PENDING) {
            return;
        }
        if (reconciliation.state ==
                AC_CHARACTER_RECONCILE_FOREIGN_CHANGE) {
            g_active.saw_foreign_change = true;
            return;
        }
        if (reconciliation.state == AC_CHARACTER_RECONCILE_SUCCEEDED) {
            QueueTerminal(
                AC_CHARACTER_TERMINAL_SUCCEEDED,
                AC_CHARACTER_ERROR_NONE,
                AC_CHARACTER_RESULT_RECONCILED |
                    (g_active.saw_foreign_change
                        ? AC_CHARACTER_RESULT_FOREIGN_CHANGE : 0u),
                observation);
            return;
        }
        QueueTerminal(
            AC_CHARACTER_TERMINAL_INDETERMINATE,
            reconciliation.error_code,
            AC_CHARACTER_RESULT_RECONCILED |
                (g_active.saw_foreign_change
                    ? AC_CHARACTER_RESULT_FOREIGN_CHANGE : 0u),
            observation);
    }
}

void AcBridge_CharacterOperationsInitialize(
        AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_active = ActiveOperation{};
}

void AcBridge_CharacterOperationsShutdown() {
    g_active = ActiveOperation{};
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_TickCharacterOperations(
        AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared) return;
    AcCharacterExtension& extension = shared->character_extension;

    if (!LockInput()) return;
    ClearAcknowledgedTerminal(extension);
    if (g_active.occupied && g_active.terminal_pending) {
        PublishQueuedTerminal(extension);
        UnlockInput();
        return;
    }
    UnlockInput();

    if (g_active.occupied) {
        if (!g_active.native_invoked) {
            DispatchActive(extension);
        } else {
            TickActive(player_iid);
        }
        if (g_active.terminal_pending && LockInput()) {
            PublishQueuedTerminal(extension);
            UnlockInput();
        }
        return;
    }

    AcCharacterOperationMailbox request{};
    uint32_t request_seq = 0u;
    if (!LockInput()) return;
    AcCharacterOperationMailbox& mailbox = extension.mailbox;
    if (!AcCharacterOperationHasExactNextRequest(mailbox) ||
        mailbox.dispatch_state != AC_CHARACTER_DISPATCH_NONE ||
        !AcCharacterOperationResultSlotAvailable(
            mailbox, extension.result_control, extension.result)) {
        UnlockInput();
        return;
    }
    request = mailbox;
    request_seq = mailbox.publish_seq;
    mailbox.accepted_seq = request_seq;
    mailbox.dispatch_state =
        AC_CHARACTER_DISPATCH_ACCEPTED_NOT_DISPATCHED;
    UnlockInput();

    AcCharacterOperationObservation observation{};
    AcBridge_QueryCharacterOperationObservation(
        player_iid, request.operation, request.target_id, &observation);
    const AcCharacterOperationValidation validation =
        AcCharacterOperationValidate(request, observation);

    g_active = ActiveOperation{};
    g_active.occupied = true;
    g_active.request_seq = request_seq;
    g_active.request = request;
    g_active.before = observation;
    g_active.after = observation;
    if (!validation.dispatchable) {
        QueueTerminal(
            validation.terminal_state, validation.error_code,
            AC_CHARACTER_RESULT_RECONCILED, observation);
    } else if (!NativeInvokerReady()) {
        QueueTerminal(
            AC_CHARACTER_TERMINAL_UNAVAILABLE,
            AC_CHARACTER_ERROR_NATIVE_NOT_READY,
            AC_CHARACTER_RESULT_RECONCILED, observation);
    } else {
        DispatchActive(extension);
    }

    if (g_active.terminal_pending && LockInput()) {
        PublishQueuedTerminal(extension);
        UnlockInput();
    }
}
