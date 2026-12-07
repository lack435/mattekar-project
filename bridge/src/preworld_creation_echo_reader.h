#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

enum AcPreWorldCreationProposalReadFailure {
    AC_PREWORLD_CREATION_READ_NONE = 0,
    AC_PREWORLD_CREATION_READ_SKILLS = 1,
    AC_PREWORLD_CREATION_READ_NAME = 2,
};

static inline void AcPreWorldSplitCreationGeneration(
        uint64_t generation, uint32_t* low, uint32_t* high) {
    *low = static_cast<uint32_t>(generation);
    *high = static_cast<uint32_t>(generation >> 32u);
}

// v139 (#2903): the barber's echo, the same CharGenState fields the barber page edits: heritage,
// gender and the appearance choices; every other field (clothing, profession, attributes, skills,
// name) is zero, as the protocol says.
static inline void AcPreWorldReadNativeBarberProposal(
        uintptr_t state, uint64_t catalog_generation,
        AcPreWorldCreationProposal* proposal) {
    memset(proposal, 0, sizeof(*proposal));
    proposal->schema = AC_PREWORLD_CREATION_PROPOSAL_SCHEMA;
    AcPreWorldSplitCreationGeneration(
        catalog_generation,
        &proposal->catalog_generation_lo,
        &proposal->catalog_generation_hi);
    proposal->heritage_key = *reinterpret_cast<const uint32_t*>(state + 0xD4u);
    proposal->gender_key = *reinterpret_cast<const uint32_t*>(state + 0xD8u);
    proposal->eyes_index = *reinterpret_cast<const int32_t*>(state + 0xDCu);
    proposal->nose_index = *reinterpret_cast<const int32_t*>(state + 0xE0u);
    proposal->mouth_index = *reinterpret_cast<const int32_t*>(state + 0xE4u);
    proposal->hair_color_index = *reinterpret_cast<const int32_t*>(state + 0xE8u);
    proposal->eye_color_index = *reinterpret_cast<const int32_t*>(state + 0xECu);
    proposal->hair_style_index = *reinterpret_cast<const int32_t*>(state + 0xF0u);
    proposal->skin_shade = static_cast<float>(*reinterpret_cast<const double*>(state + 0x148u));
    proposal->hair_shade = static_cast<float>(*reinterpret_cast<const double*>(state + 0x150u));
}

static inline bool AcPreWorldReadNativeCreationProposal(
        uintptr_t state, uint64_t catalog_generation,
        AcPreWorldCreationProposal* proposal,
        uint32_t* failure = nullptr) {
    if (failure) *failure = AC_PREWORLD_CREATION_READ_NONE;
    if (!state || !proposal) return false;
    memset(proposal, 0, sizeof(*proposal));
    proposal->schema = AC_PREWORLD_CREATION_PROPOSAL_SCHEMA;
    AcPreWorldSplitCreationGeneration(
        catalog_generation,
        &proposal->catalog_generation_lo,
        &proposal->catalog_generation_hi);
    proposal->heritage_key =
        *reinterpret_cast<const uint32_t*>(state + 0xD4u);
    proposal->gender_key =
        *reinterpret_cast<const uint32_t*>(state + 0xD8u);
    proposal->eyes_index =
        *reinterpret_cast<const int32_t*>(state + 0xDCu);
    proposal->nose_index =
        *reinterpret_cast<const int32_t*>(state + 0xE0u);
    proposal->mouth_index =
        *reinterpret_cast<const int32_t*>(state + 0xE4u);
    proposal->hair_color_index =
        *reinterpret_cast<const int32_t*>(state + 0xE8u);
    proposal->eye_color_index =
        *reinterpret_cast<const int32_t*>(state + 0xECu);
    proposal->hair_style_index =
        *reinterpret_cast<const int32_t*>(state + 0xF0u);
    proposal->headgear_style_index =
        *reinterpret_cast<const int32_t*>(state + 0xF4u);
    proposal->headgear_color_index =
        *reinterpret_cast<const int32_t*>(state + 0xF8u);
    proposal->shirt_style_index =
        *reinterpret_cast<const int32_t*>(state + 0xFCu);
    proposal->shirt_color_index =
        *reinterpret_cast<const int32_t*>(state + 0x100u);
    proposal->trousers_style_index =
        *reinterpret_cast<const int32_t*>(state + 0x104u);
    proposal->trousers_color_index =
        *reinterpret_cast<const int32_t*>(state + 0x108u);
    proposal->footwear_style_index =
        *reinterpret_cast<const int32_t*>(state + 0x10Cu);
    proposal->footwear_color_index =
        *reinterpret_cast<const int32_t*>(state + 0x110u);
    proposal->skin_shade = static_cast<float>(
        *reinterpret_cast<const double*>(state + 0x148u));
    proposal->hair_shade = static_cast<float>(
        *reinterpret_cast<const double*>(state + 0x150u));
    proposal->headgear_shade = static_cast<float>(
        *reinterpret_cast<const double*>(state + 0x158u));
    proposal->shirt_shade = static_cast<float>(
        *reinterpret_cast<const double*>(state + 0x160u));
    proposal->trousers_shade = static_cast<float>(
        *reinterpret_cast<const double*>(state + 0x168u));
    proposal->footwear_shade = static_cast<float>(
        *reinterpret_cast<const double*>(state + 0x170u));
    proposal->template_index =
        *reinterpret_cast<const int32_t*>(state + 0x180u);
    for (uint32_t index = 0u; index < 6u; ++index) {
        proposal->attributes[index] =
            *reinterpret_cast<const uint32_t*>(
                state + 0x184u + index * 4u);
    }
    proposal->skill_count =
        *reinterpret_cast<const uint32_t*>(state + 0x1ACu);
    const uintptr_t levels =
        *reinterpret_cast<const uintptr_t*>(state + 0x1B0u);
    if (proposal->skill_count > AC_PREWORLD_CREATION_MAX_SKILLS ||
        (proposal->skill_count != 0u && !levels)) {
        if (failure) *failure = AC_PREWORLD_CREATION_READ_SKILLS;
        return false;
    }
    for (uint32_t index = 0u;
         index < proposal->skill_count; ++index) {
        proposal->skill_levels[index] =
            *reinterpret_cast<const uint32_t*>(
                levels + index * 4u);
    }
    const char* name =
        reinterpret_cast<const char*>(state + 0x1D0u);
    bool terminated = false;
    for (uint32_t index = 0u;
         index < 33u && index < AC_PREWORLD_NAME_MAX; ++index) {
        proposal->requested_name[index] = name[index];
        if (name[index] == '\0') {
            terminated = true;
            break;
        }
    }
    if (!terminated) {
        if (failure) *failure = AC_PREWORLD_CREATION_READ_NAME;
        return false;
    }
    proposal->start_area =
        *reinterpret_cast<const uint32_t*>(state + 0x1F8u);
    return true;
}
