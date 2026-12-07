// item_detail_extras.h -- pure packers for the v107 item-detail lines (#1915).
//
// ui_events_hook_appraisal.cpp reads the client's appraisal properties; these turn them into the
// record's fields exactly as retail's examine panel formats them (re/offsets/item-examine-panel.md).
#pragma once

#include <math.h>
#include <stdint.h>
#include "ac_bridge_protocol.h"

// One "Wield requires" requirement word: WieldRequirements | WieldSkillType << 8.
static inline uint32_t AcItemDetail_PackRequirement(int32_t kind, int32_t skill_type) {
    return (static_cast<uint32_t>(kind) & 0xFFu) |
        ((static_cast<uint32_t>(skill_type) & 0xFFFFFFu) << 8);
}

// ItemExamineUI::ShowMagicInfo's "Mana Cost: 1 point per N seconds.": N = _ftol(|1.0 / rate| + 0.5)
// with rate = STypeFloat 5 (ManaRate, negative). False when N is not a representable count.
static inline bool AcItemDetail_ManaRateSeconds(double rate, int32_t* out_seconds) {
    if (!(rate == rate) || rate == 0.0) return false;
    const double per_point = fabs(1.0 / rate) + 0.5;
    if (!(per_point < 2147483647.0)) return false;
    *out_seconds = static_cast<int32_t>(per_point); // truncates toward zero, as _ftol does
    return true;
}

static inline int16_t AcItemDetail_ClampRating(int32_t value) {
    if (value > INT16_MAX) return INT16_MAX;
    if (value < INT16_MIN) return INT16_MIN;
    return static_cast<int16_t>(value);
}

static inline uint16_t AcItemDetail_ClampLevel(int32_t value) {
    if (value < 0) return 0;
    if (value > UINT16_MAX) return UINT16_MAX;
    return static_cast<uint16_t>(value);
}

// The bonded / attuned int8 in item_flags' high bytes.
static inline uint32_t AcItemDetail_PackSignedByte(int32_t value, uint32_t shift) {
    return (static_cast<uint32_t>(static_cast<uint8_t>(static_cast<int8_t>(value)))) << shift;
}

// ShowSpecialProperties: "Unenchantable" when STypeInt 36 (ResistMagic) is at least 9999.
static inline bool AcItemDetail_IsUnenchantable(int32_t resist_magic) {
    return resist_magic >= 9999;
}
