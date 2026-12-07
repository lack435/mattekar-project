// barber_policy.h -- the pure rules of the v139 barber request (#2903), kept apart from the client
// calls so a policy test runs them without a client (re/offsets/barber.md).
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// gmBarberUI::EParts as SetSelection takes them.
constexpr uint32_t AC_BARBER_PART_HAIR = 1u;
constexpr uint32_t AC_BARBER_PART_EYES = 2u;
constexpr uint32_t AC_BARBER_PART_NOSE = 3u;
constexpr uint32_t AC_BARBER_PART_MOUTH = 4u;
constexpr uint32_t AC_BARBER_PART_SKIN = 5u;
// The page's colour wheel holds nine swatches (gmBarberUI::m_tColorWheel[9]).
constexpr int32_t AC_BARBER_COLOR_WHEEL_SIZE = 9;

// Where a CHOOSE lands: the part SetSelection takes, the CharGenState field it writes, the page's
// m_tChoices entry that counts it, and whether it is a colour (SetColor) or a style (state write).
struct AcBarberChoiceTarget {
    uint32_t Part;
    uint32_t StateOffset;
    uint32_t ChoiceIndex;
    bool bColor;
};

inline bool AcBarber_ChoiceTarget(uint32_t Kind, AcBarberChoiceTarget* Out) {
    switch (Kind) {
    case AC_PREWORLD_CREATION_OPTION_HAIR_STYLE: *Out = {AC_BARBER_PART_HAIR, 0xF0u, 0u, false}; return true;
    case AC_PREWORLD_CREATION_OPTION_EYES:       *Out = {AC_BARBER_PART_EYES, 0xDCu, 1u, false}; return true;
    case AC_PREWORLD_CREATION_OPTION_NOSE:       *Out = {AC_BARBER_PART_NOSE, 0xE0u, 2u, false}; return true;
    case AC_PREWORLD_CREATION_OPTION_MOUTH:      *Out = {AC_BARBER_PART_MOUTH, 0xE4u, 3u, false}; return true;
    case AC_PREWORLD_CREATION_OPTION_HAIR_COLOR: *Out = {AC_BARBER_PART_HAIR, 0xE8u, 0u, true}; return true;
    case AC_PREWORLD_CREATION_OPTION_EYE_COLOR:  *Out = {AC_BARBER_PART_EYES, 0xECu, 1u, true}; return true;
    default: return false;
    }
}

// A choice is one of Count (the page's count for it); a colour also has to be on the wheel.
inline bool AcBarber_ChoiceInRange(const AcBarberChoiceTarget& Target, int32_t Value, int32_t Count) {
    if (Value < 0 || Value >= Count) return false;
    return !Target.bColor || Value < AC_BARBER_COLOR_WHEEL_SIZE;
}

// The part SetShade reads for a shade target (hair: HAIR; skin: SKIN); 0 for an unknown target.
inline uint32_t AcBarber_ShadePart(uint32_t Target) {
    if (Target == AC_BARBER_SHADE_HAIR) return AC_BARBER_PART_HAIR;
    if (Target == AC_BARBER_SHADE_SKIN) return AC_BARBER_PART_SKIN;
    return 0u;
}

// A shade is a fraction, as CharGenState keeps it (NaN fails both compares).
inline bool AcBarber_ShadeInRange(float Shade) {
    return Shade >= 0.0f && Shade <= 1.0f;
}

// The request is for this bridge's open session.
inline bool AcBarber_RequestIsCurrent(const AcBarberRequest& Request, uint32_t BridgeEpoch,
                                      uint32_t SessionGeneration) {
    return Request.schema == AC_BARBER_SCHEMA && Request.bridge_epoch == BridgeEpoch &&
        SessionGeneration != 0u && Request.session_generation == SessionGeneration;
}
