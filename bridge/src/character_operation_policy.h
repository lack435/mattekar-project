// character_operation_policy.h -- pure ADR 0018 P2/P3 admission and reconciliation.
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

enum AcCharacterOperationTargetKind {
    AC_CHARACTER_OPERATION_TARGET_NONE = 0,
    AC_CHARACTER_OPERATION_TARGET_PRIMARY = 1,
    AC_CHARACTER_OPERATION_TARGET_VITAL = 2,
    AC_CHARACTER_OPERATION_TARGET_SKILL = 3,
};

struct AcCharacterOperationSpec {
    bool valid;
    uint32_t target_kind;
    uint32_t maximum_raise;
};

struct AcCharacterOperationObservation {
    uint32_t snapshot_flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint64_t generation;
    bool target_found;
    uint32_t target_kind;
    uint32_t target_id;
    uint32_t record_flags;
    uint32_t base_value;
    uint32_t effective_value;
    uint32_t advancement_class;
    uint32_t expected_after_value;
    uint64_t exact_cost;
    uint64_t invested_xp;
    uint64_t available_xp;
    uint32_t available_skill_credits;
};

struct AcCharacterOperationValidation {
    bool dispatchable;
    uint32_t terminal_state;
    uint32_t error_code;
    AcCharacterOperationSpec spec;
};

enum AcCharacterOperationReconcileState {
    AC_CHARACTER_RECONCILE_PENDING = 0,
    AC_CHARACTER_RECONCILE_SUCCEEDED = 1,
    AC_CHARACTER_RECONCILE_FOREIGN_CHANGE = 2,
    AC_CHARACTER_RECONCILE_INDETERMINATE = 3,
};

struct AcCharacterDispatchedOperation {
    uint32_t operation;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint64_t submitted_generation;
    uint32_t target_kind;
    uint32_t target_id;
    uint32_t before_value;
    uint32_t expected_after_value;
    uint32_t advancement_class;
    uint64_t exact_cost;
    uint64_t before_invested_xp;
    uint64_t before_available_xp;
    uint32_t before_available_skill_credits;
    uint64_t deadline_tick;
};

struct AcCharacterOperationReconciliation {
    uint32_t state;
    uint32_t error_code;
};

static inline bool AcCharacterOperationMutexAcquired(
        uint32_t wait_result) {
    // Win32 WAIT_OBJECT_0 and WAIT_ABANDONED both transfer ownership.
    return wait_result == 0u || wait_result == 0x80u;
}

static inline AcCharacterOperationSpec AcCharacterOperationDescribe(
        uint32_t operation) {
    switch (operation) {
        case AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1:
            return {true, AC_CHARACTER_OPERATION_TARGET_PRIMARY, 1u};
        case AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_10:
            return {true, AC_CHARACTER_OPERATION_TARGET_PRIMARY, 10u};
        case AC_CHARACTER_OPERATION_RAISE_VITAL_1:
            return {true, AC_CHARACTER_OPERATION_TARGET_VITAL, 1u};
        case AC_CHARACTER_OPERATION_RAISE_VITAL_10:
            return {true, AC_CHARACTER_OPERATION_TARGET_VITAL, 10u};
        case AC_CHARACTER_OPERATION_RAISE_SKILL_1:
            return {true, AC_CHARACTER_OPERATION_TARGET_SKILL, 1u};
        case AC_CHARACTER_OPERATION_RAISE_SKILL_10:
            return {true, AC_CHARACTER_OPERATION_TARGET_SKILL, 10u};
        case AC_CHARACTER_OPERATION_TRAIN_SKILL:
            return {true, AC_CHARACTER_OPERATION_TARGET_SKILL, 0u};
        default:
            return {false, AC_CHARACTER_OPERATION_TARGET_NONE, 0u};
    }
}

static inline bool AcCharacterOperationHasExactNextRequest(
        const AcCharacterOperationMailbox& mailbox) {
    return mailbox.publish_seq != mailbox.accepted_seq &&
           mailbox.publish_seq ==
               AcBridge_CharacterSeqNext(mailbox.accepted_seq);
}

static inline bool AcCharacterOperationResultSlotAvailable(
        const AcCharacterOperationMailbox& mailbox,
        const AcCharacterOperationResultControl& control,
        const AcCharacterOperationResult& result) {
    if ((control.flags & AC_CHARACTER_RESULT_TERMINAL) == 0u ||
        control.result_publish_seq == 0u || result.published_seq == 0u) {
        return true;
    }
    return control.result_publish_seq == result.published_seq &&
           mailbox.terminal_ack_seq == result.published_seq;
}

static inline bool AcCharacterOperationSnapshotAvailable(
        const AcCharacterOperationObservation& observation) {
    const uint32_t required =
        AC_CHARACTER_SNAPSHOT_VALID | AC_CHARACTER_SNAPSHOT_COMPLETE;
    const uint32_t rejected =
        AC_CHARACTER_SNAPSHOT_OVERFLOW |
        AC_CHARACTER_SNAPSHOT_MALFORMED |
        AC_CHARACTER_SNAPSHOT_UNSUPPORTED_STATE;
    return (observation.snapshot_flags & required) == required &&
           (observation.snapshot_flags & rejected) == 0u;
}

static inline AcCharacterOperationValidation
AcCharacterOperationValidationFailure(uint32_t error_code) {
    const bool unavailable =
        error_code == AC_CHARACTER_ERROR_SNAPSHOT_UNAVAILABLE ||
        error_code == AC_CHARACTER_ERROR_NOT_AFFORDABLE ||
        error_code == AC_CHARACTER_ERROR_CAPPED ||
        error_code == AC_CHARACTER_ERROR_NATIVE_NOT_READY;
    return {
        false,
        static_cast<uint32_t>(
            unavailable ? AC_CHARACTER_TERMINAL_UNAVAILABLE
                        : AC_CHARACTER_TERMINAL_INVALID_REQUEST),
        error_code,
        {false, AC_CHARACTER_OPERATION_TARGET_NONE, 0u}
    };
}

static inline AcCharacterOperationValidation AcCharacterOperationValidate(
        const AcCharacterOperationMailbox& request,
        const AcCharacterOperationObservation& observation) {
    if (request.schema != AC_CHARACTER_MAILBOX_SCHEMA ||
        (request.request_id_lo == 0u && request.request_id_hi == 0u)) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_INVALID_OPERATION);
    }

    const AcCharacterOperationSpec spec =
        AcCharacterOperationDescribe(request.operation);
    if (!spec.valid) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_INVALID_OPERATION);
    }
    if (!AcCharacterOperationSnapshotAvailable(observation)) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_SNAPSHOT_UNAVAILABLE);
    }
    if (request.bridge_epoch != observation.bridge_epoch) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_STALE_BRIDGE_EPOCH);
    }
    if (request.player_epoch != observation.player_epoch ||
        request.player_iid != observation.player_iid) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_STALE_PLAYER_EPOCH);
    }
    const uint64_t expected_generation =
        (static_cast<uint64_t>(request.expected_generation_hi) << 32) |
        request.expected_generation_lo;
    if (expected_generation == 0u ||
        expected_generation != observation.generation) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_STALE_GENERATION);
    }
    if (!observation.target_found || request.target_id == 0u ||
        request.target_id != observation.target_id ||
        observation.target_kind != spec.target_kind) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_INVALID_TARGET);
    }
    if (request.expected_base_value != observation.base_value ||
        request.expected_effective_value != observation.effective_value) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_STALE_VALUE);
    }
    if (request.expected_advancement_class !=
            observation.advancement_class) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_STALE_CLASS);
    }
    if ((observation.record_flags & AC_CHARACTER_RECORD_VALID) == 0u ||
        (observation.record_flags & AC_CHARACTER_RECORD_UNAVAILABLE) != 0u) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_NATIVE_NOT_READY);
    }
    if (request.operation == AC_CHARACTER_OPERATION_TRAIN_SKILL) {
        if (observation.advancement_class !=
                AC_CHARACTER_CLASS_UNTRAINED) {
            return AcCharacterOperationValidationFailure(
                AC_CHARACTER_ERROR_CAPPED);
        }
        if (observation.exact_cost >
                observation.available_skill_credits) {
            return AcCharacterOperationValidationFailure(
                AC_CHARACTER_ERROR_NOT_AFFORDABLE);
        }
        if ((observation.record_flags &
                AC_CHARACTER_RECORD_TRAINABLE) == 0u) {
            return AcCharacterOperationValidationFailure(
                AC_CHARACTER_ERROR_NATIVE_NOT_READY);
        }
        return {
            true,
            AC_CHARACTER_TERMINAL_NONE,
            AC_CHARACTER_ERROR_NONE,
            spec
        };
    }
    if ((observation.record_flags & AC_CHARACTER_RECORD_CAPPED) != 0u) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_CAPPED);
    }

    const uint32_t required_flag =
        spec.maximum_raise == 1u ? AC_CHARACTER_RECORD_CAN_RAISE_1
                                : AC_CHARACTER_RECORD_CAN_RAISE_10;
    if (observation.exact_cost == 0u ||
        observation.expected_after_value <= observation.base_value ||
        observation.expected_after_value - observation.base_value >
            spec.maximum_raise) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_CAPPED);
    }
    if (observation.exact_cost > UINT32_MAX) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_NATIVE_NOT_READY);
    }
    if (observation.available_xp < observation.exact_cost) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_NOT_AFFORDABLE);
    }
    if ((observation.record_flags & required_flag) == 0u) {
        return AcCharacterOperationValidationFailure(
            AC_CHARACTER_ERROR_NATIVE_NOT_READY);
    }

    return {
        true,
        AC_CHARACTER_TERMINAL_NONE,
        AC_CHARACTER_ERROR_NONE,
        spec
    };
}

static inline AcCharacterOperationReconciliation
AcCharacterOperationReconcile(
        const AcCharacterDispatchedOperation& dispatched,
        const AcCharacterOperationObservation& observation,
        uint64_t now_tick) {
    if (observation.bridge_epoch != dispatched.bridge_epoch ||
        observation.player_epoch != dispatched.player_epoch ||
        observation.player_iid != dispatched.player_iid) {
        return {
            AC_CHARACTER_RECONCILE_INDETERMINATE,
            AC_CHARACTER_ERROR_BRIDGE_RESET
        };
    }

    const bool timed_out = now_tick >= dispatched.deadline_tick;
    if (!AcCharacterOperationSnapshotAvailable(observation) ||
        observation.generation <= dispatched.submitted_generation) {
        return {
            static_cast<uint32_t>(
                timed_out ? AC_CHARACTER_RECONCILE_INDETERMINATE
                          : AC_CHARACTER_RECONCILE_PENDING),
            static_cast<uint32_t>(
                timed_out ? AC_CHARACTER_ERROR_TIMEOUT
                          : AC_CHARACTER_ERROR_NONE)
        };
    }

    const bool matching_target =
        observation.target_found &&
        observation.target_kind == dispatched.target_kind &&
        observation.target_id == dispatched.target_id;
    const bool training =
        dispatched.operation == AC_CHARACTER_OPERATION_TRAIN_SKILL;
    const bool exact_training_credits =
        dispatched.exact_cost <=
            dispatched.before_available_skill_credits &&
        observation.available_skill_credits ==
            dispatched.before_available_skill_credits -
                static_cast<uint32_t>(dispatched.exact_cost);
    const bool exact_training =
        training && matching_target &&
        dispatched.advancement_class == AC_CHARACTER_CLASS_UNTRAINED &&
        observation.advancement_class == AC_CHARACTER_CLASS_TRAINED &&
        observation.available_xp == dispatched.before_available_xp &&
        observation.invested_xp == dispatched.before_invested_xp &&
        exact_training_credits;
    if (exact_training) {
        return {
            AC_CHARACTER_RECONCILE_SUCCEEDED,
            AC_CHARACTER_ERROR_NONE
        };
    }
    const bool exact_value =
        !training && matching_target &&
        observation.base_value == dispatched.expected_after_value &&
        observation.advancement_class == dispatched.advancement_class;
    const bool exact_xp =
        dispatched.before_available_xp >= dispatched.exact_cost &&
        observation.available_xp ==
            dispatched.before_available_xp - dispatched.exact_cost;
    const bool exact_investment =
        dispatched.before_invested_xp <=
            UINT64_MAX - dispatched.exact_cost &&
        observation.invested_xp ==
            dispatched.before_invested_xp + dispatched.exact_cost;
    const bool exact_credits =
        observation.available_skill_credits ==
            dispatched.before_available_skill_credits;
    if (exact_value && exact_xp && exact_investment && exact_credits) {
        return {
            AC_CHARACTER_RECONCILE_SUCCEEDED,
            AC_CHARACTER_ERROR_NONE
        };
    }

    const bool unchanged =
        matching_target &&
        observation.base_value == dispatched.before_value &&
        observation.advancement_class == dispatched.advancement_class &&
        observation.invested_xp == dispatched.before_invested_xp &&
        observation.available_xp == dispatched.before_available_xp &&
        observation.available_skill_credits ==
            dispatched.before_available_skill_credits;
    if (unchanged && !timed_out) {
        return {
            AC_CHARACTER_RECONCILE_PENDING,
            AC_CHARACTER_ERROR_NONE
        };
    }
    if (timed_out) {
        return {
            AC_CHARACTER_RECONCILE_INDETERMINATE,
            AC_CHARACTER_ERROR_TIMEOUT
        };
    }
    return {
        AC_CHARACTER_RECONCILE_FOREIGN_CHANGE,
        AC_CHARACTER_ERROR_NONE
    };
}
