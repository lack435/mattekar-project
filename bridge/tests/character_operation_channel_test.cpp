#include <limits.h>
#include <stdint.h>

#include "character_operation_policy.h"

namespace {
    AcCharacterOperationMailbox Request(uint32_t operation) {
        AcCharacterOperationMailbox request{};
        request.publish_seq = 1u;
        request.schema = AC_CHARACTER_MAILBOX_SCHEMA;
        request.bridge_epoch = 7u;
        request.player_epoch = 9u;
        request.request_id_lo = 0x1234u;
        request.request_id_hi = 0x5678u;
        request.expected_generation_lo = 11u;
        request.player_iid = 0x50000001u;
        request.operation = operation;
        request.target_id = 14u;
        request.expected_advancement_class =
            AC_CHARACTER_CLASS_SPECIALIZED;
        request.expected_base_value = 50u;
        request.expected_effective_value = 54u;
        return request;
    }

    AcCharacterOperationObservation Observation(uint32_t kind) {
        AcCharacterOperationObservation observation{};
        observation.snapshot_flags =
            AC_CHARACTER_SNAPSHOT_VALID |
            AC_CHARACTER_SNAPSHOT_COMPLETE;
        observation.bridge_epoch = 7u;
        observation.player_epoch = 9u;
        observation.player_iid = 0x50000001u;
        observation.generation = 11u;
        observation.target_found = true;
        observation.target_kind = kind;
        observation.target_id = 14u;
        observation.record_flags =
            AC_CHARACTER_RECORD_VALID |
            AC_CHARACTER_RECORD_CAN_RAISE_1 |
            AC_CHARACTER_RECORD_CAN_RAISE_10;
        observation.base_value = 50u;
        observation.effective_value = 54u;
        observation.advancement_class =
            AC_CHARACTER_CLASS_SPECIALIZED;
        observation.expected_after_value = 51u;
        observation.exact_cost = 23u;
        observation.invested_xp = 0u;
        observation.available_xp = 749u;
        observation.available_skill_credits = 4u;
        return observation;
    }

    AcCharacterDispatchedOperation Dispatched() {
        AcCharacterDispatchedOperation dispatched{};
        dispatched.operation =
            AC_CHARACTER_OPERATION_RAISE_SKILL_1;
        dispatched.bridge_epoch = 7u;
        dispatched.player_epoch = 9u;
        dispatched.player_iid = 0x50000001u;
        dispatched.submitted_generation = 11u;
        dispatched.target_kind = AC_CHARACTER_OPERATION_TARGET_SKILL;
        dispatched.target_id = 14u;
        dispatched.before_value = 50u;
        dispatched.expected_after_value = 51u;
        dispatched.advancement_class =
            AC_CHARACTER_CLASS_SPECIALIZED;
        dispatched.exact_cost = 23u;
        dispatched.before_invested_xp = 0u;
        dispatched.before_available_xp = 749u;
        dispatched.before_available_skill_credits = 4u;
        dispatched.deadline_tick = 1000u;
        return dispatched;
    }
}

int main() {
    if (!AcCharacterOperationMutexAcquired(0u)) return 1;
    if (!AcCharacterOperationMutexAcquired(0x80u)) return 2;
    if (AcCharacterOperationMutexAcquired(0x102u)) return 3;
    if (AcCharacterOperationMutexAcquired(UINT32_MAX)) return 4;

    AcCharacterOperationMailbox mailbox{};
    mailbox.publish_seq = 1u;
    if (!AcCharacterOperationHasExactNextRequest(mailbox)) return 5;
    mailbox.accepted_seq = 1u;
    if (AcCharacterOperationHasExactNextRequest(mailbox)) return 6;
    mailbox.publish_seq = 3u;
    if (AcCharacterOperationHasExactNextRequest(mailbox)) return 7;
    mailbox.accepted_seq = UINT32_MAX;
    mailbox.publish_seq = 1u;
    if (!AcCharacterOperationHasExactNextRequest(mailbox)) return 8;

    AcCharacterOperationResultControl control{};
    AcCharacterOperationResult result{};
    if (!AcCharacterOperationResultSlotAvailable(
            mailbox, control, result)) return 5;
    control.flags = AC_CHARACTER_RESULT_TERMINAL;
    control.result_publish_seq = 42u;
    result.published_seq = 42u;
    mailbox.terminal_ack_seq = 41u;
    if (AcCharacterOperationResultSlotAvailable(
            mailbox, control, result)) return 6;
    mailbox.terminal_ack_seq = 42u;
    if (!AcCharacterOperationResultSlotAvailable(
            mailbox, control, result)) return 7;

    AcCharacterOperationMailbox request =
        Request(AC_CHARACTER_OPERATION_RAISE_SKILL_1);
    AcCharacterOperationObservation observation =
        Observation(AC_CHARACTER_OPERATION_TARGET_SKILL);
    AcCharacterOperationValidation validation =
        AcCharacterOperationValidate(request, observation);
    if (!validation.dispatchable ||
        validation.spec.target_kind !=
            AC_CHARACTER_OPERATION_TARGET_SKILL ||
        validation.spec.maximum_raise != 1u) return 8;

    request.operation = AC_CHARACTER_OPERATION_RAISE_SKILL_10;
    observation.expected_after_value = 60u;
    observation.exact_cost = 671u;
    validation = AcCharacterOperationValidate(request, observation);
    if (!validation.dispatchable ||
        validation.spec.maximum_raise != 10u) return 9;

    request = Request(AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1);
    request.target_id = 4u;
    request.expected_advancement_class = 0u;
    request.expected_base_value = 10u;
    request.expected_effective_value = 10u;
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_PRIMARY);
    observation.target_id = 4u;
    observation.base_value = 10u;
    observation.effective_value = 10u;
    observation.advancement_class = 0u;
    observation.expected_after_value = 11u;
    observation.exact_cost = 110u;
    validation = AcCharacterOperationValidate(request, observation);
    if (!validation.dispatchable) return 10;

    request = Request(AC_CHARACTER_OPERATION_RAISE_VITAL_10);
    request.target_id = 3u;
    request.expected_advancement_class = 0u;
    request.expected_base_value = 70u;
    request.expected_effective_value = 63u;
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_VITAL);
    observation.target_id = 3u;
    observation.base_value = 70u;
    observation.effective_value = 63u;
    observation.advancement_class = 0u;
    observation.expected_after_value = 80u;
    observation.exact_cost = 2472u;
    observation.available_xp = 4000u;
    validation = AcCharacterOperationValidate(request, observation);
    if (!validation.dispatchable) return 11;

    request = Request(AC_CHARACTER_OPERATION_RAISE_SKILL_1);
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    request.bridge_epoch = 6u;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_STALE_BRIDGE_EPOCH) return 12;
    request = Request(AC_CHARACTER_OPERATION_RAISE_SKILL_1);
    request.player_epoch = 8u;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_STALE_PLAYER_EPOCH) return 13;
    request = Request(AC_CHARACTER_OPERATION_RAISE_SKILL_1);
    request.expected_generation_lo = 10u;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_STALE_GENERATION) return 14;
    request = Request(AC_CHARACTER_OPERATION_RAISE_SKILL_1);
    request.expected_base_value = 49u;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_STALE_VALUE) return 15;
    request = Request(AC_CHARACTER_OPERATION_RAISE_SKILL_1);
    request.expected_advancement_class =
        AC_CHARACTER_CLASS_TRAINED;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_STALE_CLASS) return 16;
    request = Request(AC_CHARACTER_OPERATION_RAISE_SKILL_1);
    observation.target_found = false;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_INVALID_TARGET) return 17;

    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    observation.snapshot_flags = AC_CHARACTER_SNAPSHOT_VALID;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_SNAPSHOT_UNAVAILABLE ||
        validation.terminal_state !=
            AC_CHARACTER_TERMINAL_UNAVAILABLE) return 18;
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    observation.available_xp = 22u;
    observation.record_flags &=
        ~(AC_CHARACTER_RECORD_CAN_RAISE_1 |
          AC_CHARACTER_RECORD_CAN_RAISE_10);
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_NOT_AFFORDABLE) return 19;
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    observation.record_flags |= AC_CHARACTER_RECORD_CAPPED;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_CAPPED) return 20;
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    observation.record_flags |= AC_CHARACTER_RECORD_UNAVAILABLE;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_NATIVE_NOT_READY) return 21;
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    observation.exact_cost =
        static_cast<uint64_t>(UINT32_MAX) + 1u;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_NATIVE_NOT_READY) return 22;
    request = Request(AC_CHARACTER_OPERATION_TRAIN_SKILL);
    request.expected_advancement_class =
        AC_CHARACTER_CLASS_UNTRAINED;
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    observation.advancement_class =
        AC_CHARACTER_CLASS_UNTRAINED;
    observation.record_flags =
        AC_CHARACTER_RECORD_VALID |
        AC_CHARACTER_RECORD_TRAINABLE;
    observation.exact_cost = 4u;
    validation = AcCharacterOperationValidate(request, observation);
    if (!validation.dispatchable ||
        validation.spec.maximum_raise != 0u) return 23;
    observation.available_skill_credits = 3u;
    observation.record_flags &= ~AC_CHARACTER_RECORD_TRAINABLE;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_NOT_AFFORDABLE) return 30;
    observation.available_skill_credits = 4u;
    observation.advancement_class = AC_CHARACTER_CLASS_TRAINED;
    request.expected_advancement_class = AC_CHARACTER_CLASS_TRAINED;
    validation = AcCharacterOperationValidate(request, observation);
    if (validation.error_code !=
            AC_CHARACTER_ERROR_CAPPED) return 31;

    AcCharacterDispatchedOperation dispatched = Dispatched();
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    AcCharacterOperationReconciliation reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 500u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_PENDING) return 24;

    observation.generation = 12u;
    observation.base_value = 51u;
    observation.expected_after_value = 52u;
    observation.invested_xp = 23u;
    observation.available_xp = 726u;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 500u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_SUCCEEDED) return 25;

    observation.available_xp = 725u;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 500u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_FOREIGN_CHANGE) return 26;
    observation.available_xp = 726u;
    observation.invested_xp = 24u;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 500u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_FOREIGN_CHANGE) return 27;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 1000u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_INDETERMINATE ||
        reconciliation.error_code !=
            AC_CHARACTER_ERROR_TIMEOUT) return 28;

    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    observation.player_epoch = 10u;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 500u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_INDETERMINATE ||
        reconciliation.error_code !=
            AC_CHARACTER_ERROR_BRIDGE_RESET) return 29;

    dispatched = Dispatched();
    dispatched.operation = AC_CHARACTER_OPERATION_TRAIN_SKILL;
    dispatched.expected_after_value = dispatched.before_value;
    dispatched.advancement_class = AC_CHARACTER_CLASS_UNTRAINED;
    dispatched.exact_cost = 4u;
    observation = Observation(
        AC_CHARACTER_OPERATION_TARGET_SKILL);
    observation.advancement_class = AC_CHARACTER_CLASS_TRAINED;
    observation.generation = 12u;
    observation.available_skill_credits = 0u;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 500u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_SUCCEEDED) return 32;
    observation.available_skill_credits = 1u;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 500u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_FOREIGN_CHANGE) return 33;
    observation.advancement_class = AC_CHARACTER_CLASS_UNTRAINED;
    observation.available_skill_credits = 4u;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 500u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_PENDING) return 34;
    reconciliation =
        AcCharacterOperationReconcile(dispatched, observation, 1000u);
    if (reconciliation.state !=
            AC_CHARACTER_RECONCILE_INDETERMINATE ||
        reconciliation.error_code !=
            AC_CHARACTER_ERROR_TIMEOUT) return 35;

    return 0;
}
