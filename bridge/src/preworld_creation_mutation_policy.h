#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

enum AcPreWorldBasicCreationMutation {
    AC_PREWORLD_BASIC_MUTATION_NONE = 0,
    AC_PREWORLD_BASIC_MUTATION_HERITAGE = 1,
    AC_PREWORLD_BASIC_MUTATION_GENDER = 2,
    AC_PREWORLD_BASIC_MUTATION_TEMPLATE = 3,
    AC_PREWORLD_BASIC_MUTATION_START_AREA = 4,
    AC_PREWORLD_BASIC_MUTATION_OTHER = 5,
};

static inline bool AcPreWorldCreationProposalBytesMatch(
        const AcPreWorldCreationProposal& left,
        const AcPreWorldCreationProposal& right) {
    return memcmp(&left, &right, sizeof(left)) == 0;
}

static inline bool AcPreWorldCreationNativeEchoMatches(
        const AcPreWorldCreationProposal& expected,
        const AcPreWorldCreationProposal& observed) {
    AcPreWorldCreationProposal normalized = expected;
    normalized.catalog_generation_lo =
        observed.catalog_generation_lo;
    normalized.catalog_generation_hi =
        observed.catalog_generation_hi;
    return AcPreWorldCreationProposalBytesMatch(
        normalized, observed);
}

static inline uint32_t AcPreWorldClassifyBasicCreationMutation(
        const AcPreWorldCreationProposal& proposal,
        const AcPreWorldCreationProposal& echo) {
    if (AcPreWorldCreationProposalBytesMatch(proposal, echo)) {
        return AC_PREWORLD_BASIC_MUTATION_NONE;
    }

    AcPreWorldCreationProposal candidate = proposal;
    if (proposal.heritage_key != echo.heritage_key) {
        candidate.heritage_key = echo.heritage_key;
        if (AcPreWorldCreationProposalBytesMatch(candidate, echo)) {
            return AC_PREWORLD_BASIC_MUTATION_HERITAGE;
        }
        candidate = proposal;
    }
    if (proposal.gender_key != echo.gender_key) {
        candidate.gender_key = echo.gender_key;
        if (AcPreWorldCreationProposalBytesMatch(candidate, echo)) {
            return AC_PREWORLD_BASIC_MUTATION_GENDER;
        }
        candidate = proposal;
    }
    if (proposal.template_index != echo.template_index) {
        candidate.template_index = echo.template_index;
        if (AcPreWorldCreationProposalBytesMatch(candidate, echo)) {
            return AC_PREWORLD_BASIC_MUTATION_TEMPLATE;
        }
        candidate = proposal;
    }
    if (proposal.start_area != echo.start_area) {
        candidate.start_area = echo.start_area;
        if (AcPreWorldCreationProposalBytesMatch(candidate, echo)) {
            return AC_PREWORLD_BASIC_MUTATION_START_AREA;
        }
    }
    return AC_PREWORLD_BASIC_MUTATION_OTHER;
}

static inline bool AcPreWorldBasicCreationMutationTargetMatches(
        uint32_t mutation,
        const AcPreWorldCreationProposal& requested,
        const AcPreWorldCreationProposal& observed) {
    switch (mutation) {
    case AC_PREWORLD_BASIC_MUTATION_HERITAGE:
        return observed.heritage_key == requested.heritage_key;
    case AC_PREWORLD_BASIC_MUTATION_GENDER:
        return observed.gender_key == requested.gender_key;
    case AC_PREWORLD_BASIC_MUTATION_TEMPLATE:
        return observed.template_index == requested.template_index;
    case AC_PREWORLD_BASIC_MUTATION_START_AREA:
        return observed.start_area == requested.start_area;
    default:
        return false;
    }
}

static inline bool AcPreWorldCreationGenerationAdvanced(
        uint64_t submitted_generation,
        uint64_t observed_generation) {
    return submitted_generation != 0u &&
        observed_generation != 0u &&
        observed_generation > submitted_generation;
}
