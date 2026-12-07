#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

// A primary attribute the creator may propose: 10..100 in steps of one, as retail spends them.
static inline bool AcPreWorldCreationAttributeValid(uint32_t value) {
    return value >= 10u && value <= 100u;
}

// The lowest level a creation proposal may give a trained skill for a heritage (#2155): trained (2) when
// training it is free, else no floor here (untrained, or unavailable when the echo already is). The
// trained cost is value0 of the heritage's own skill entry ({skill, normalCost, primaryCost}: Arcane
// Lore's {0, 2}), else of the skill's base option (Run's 0). Retail's skills page locks a skill whose
// trained cost is 0 at trained (gmCGSkillsPage_DoSkillRecords). The caller applies it only to a skill the
// echo has at the floor or above, so it never lifts one. UE's AcPreWorldCreationStep::SkillFloor matches.
static inline uint32_t AcPreWorldCreationSkillFloor(
        const AcPreWorldCreationCatalog& catalog, uint32_t heritage,
        uint32_t skill) {
    const uint32_t count =
        catalog.header.option_count < AC_PREWORLD_CREATION_MAX_OPTIONS
            ? catalog.header.option_count
            : AC_PREWORLD_CREATION_MAX_OPTIONS;
    const AcPreWorldCreationOption* base = nullptr;
    for (uint32_t index = 0u; index < count; ++index) {
        const AcPreWorldCreationOption& option = catalog.options[index];
        if (option.kind != AC_PREWORLD_CREATION_OPTION_SKILL ||
            option.native_index != skill ||
            (option.flags &
             AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID) == 0u) {
            continue;
        }
        const bool heritage_entry =
            (option.flags &
             AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) != 0u;
        if (heritage_entry && option.heritage_key == heritage) {
            return option.value0 == 0 ? 2u : 0u;
        }
        if (!heritage_entry && option.heritage_key == 0u &&
            option.gender_key == 0u && !base) {
            base = &option;
        }
    }
    return base && base->value0 == 0 ? 2u : 0u;
}

static inline bool AcPreWorldCreationOperationCarriesProposal(
        uint32_t operation) {
    return operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL ||
        operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
        operation ==
            AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES;
}

static inline bool AcPreWorldCreationShouldFlagAutomaticEntry(
        uint32_t terminal, uint32_t operation,
        bool entered_in_world) {
    return terminal == AC_PREWORLD_TERMINAL_SUCCEEDED &&
        (operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
         operation ==
             AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) &&
        entered_in_world;
}

static inline void AcPreWorldCreationMarkDispatchAttempted(
        uint32_t* creation_stage) {
    if (creation_stage) *creation_stage = 2u;
}

static inline bool AcPreWorldCreationExceptionIsIndeterminate(
        uint32_t error, uint32_t creation_stage) {
    return error == AC_PREWORLD_ERROR_NATIVE_EXCEPTION &&
        creation_stage >= 2u;
}

static inline bool AcPreWorldCreationShouldPublishReturnedName(
        uint32_t terminal, uint32_t operation, uint32_t result_gid,
        bool name_valid) {
    return terminal == AC_PREWORLD_TERMINAL_SUCCEEDED &&
        (operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
         operation ==
             AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) &&
        result_gid != 0u && name_valid;
}

static inline bool AcPreWorldCopyBoundedAsciiName(
        const char* source, uint32_t source_capacity,
        char* destination, uint32_t destination_capacity) {
    if (!destination || destination_capacity == 0u) return false;
    memset(destination, 0, destination_capacity);
    if (!source || source_capacity == 0u) return false;
    uint32_t limit = source_capacity;
    if (limit > destination_capacity) limit = destination_capacity;
    for (uint32_t index = 0u; index < limit; ++index) {
        const unsigned char value =
            static_cast<unsigned char>(source[index]);
        if (value == 0u) return index != 0u;
        if (value < 0x20u || value > 0x7Eu ||
            index + 1u >= destination_capacity) {
            memset(destination, 0, destination_capacity);
            return false;
        }
        destination[index] = static_cast<char>(value);
    }
    memset(destination, 0, destination_capacity);
    return false;
}

static inline bool AcPreWorldCreationIdentityMatches(
        const AcPreWorldIdentity& identity, uint32_t expected_gid,
        const char* expected_name) {
    if (identity.gid != expected_gid || !expected_name ||
        expected_name[0] == '\0') {
        return false;
    }
    const char* actual =
        (identity.flags &
             AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID) != 0u
            ? identity.display_name
            : identity.raw_name;
    if (actual[0] == '+') ++actual;
    return strcmp(actual, expected_name) == 0;
}
