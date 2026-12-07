#include <cassert>
#include <cmath>
#include <cstdint>

#include "ac_bridge_protocol.h"
#include "barber_policy.h"

int main() {
    // Each choosable kind lands on its retail part, CharGenState field and m_tChoices entry.
    AcBarberChoiceTarget target{};
    assert(AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_HAIR_STYLE, &target));
    assert(target.Part == AC_BARBER_PART_HAIR && target.StateOffset == 0xF0u && target.ChoiceIndex == 0u &&
           !target.bColor);
    assert(AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_EYES, &target));
    assert(target.Part == AC_BARBER_PART_EYES && target.StateOffset == 0xDCu && target.ChoiceIndex == 1u);
    assert(AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_NOSE, &target) && target.StateOffset == 0xE0u);
    assert(AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_MOUTH, &target) && target.ChoiceIndex == 3u);
    assert(AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, &target));
    assert(target.bColor && target.Part == AC_BARBER_PART_HAIR && target.StateOffset == 0xE8u);
    assert(AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_EYE_COLOR, &target));
    assert(target.bColor && target.Part == AC_BARBER_PART_EYES && target.StateOffset == 0xECu);
    // Creation-only kinds (clothing, heritage) are not the barber's.
    assert(!AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE, &target));
    assert(!AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_HERITAGE, &target));
    assert(!AcBarber_ChoiceTarget(0u, &target));

    // A choice is within the page's count; a colour also within the nine-swatch wheel.
    AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_HAIR_STYLE, &target);
    assert(AcBarber_ChoiceInRange(target, 0, 51) && AcBarber_ChoiceInRange(target, 50, 51));
    assert(!AcBarber_ChoiceInRange(target, 51, 51) && !AcBarber_ChoiceInRange(target, -1, 51));
    AcBarber_ChoiceTarget(AC_PREWORLD_CREATION_OPTION_EYE_COLOR, &target);
    assert(AcBarber_ChoiceInRange(target, 7, 8) && !AcBarber_ChoiceInRange(target, 8, 8));
    assert(!AcBarber_ChoiceInRange(target, 9, 12));

    // Shades: hair on HAIR, skin on SKIN, a fraction only.
    assert(AcBarber_ShadePart(AC_BARBER_SHADE_HAIR) == AC_BARBER_PART_HAIR);
    assert(AcBarber_ShadePart(AC_BARBER_SHADE_SKIN) == AC_BARBER_PART_SKIN);
    assert(AcBarber_ShadePart(0u) == 0u && AcBarber_ShadePart(7u) == 0u);
    assert(AcBarber_ShadeInRange(0.0f) && AcBarber_ShadeInRange(1.0f) && AcBarber_ShadeInRange(0.38f));
    assert(!AcBarber_ShadeInRange(-0.01f) && !AcBarber_ShadeInRange(1.01f) && !AcBarber_ShadeInRange(NAN));

    // A request counts only for this bridge's open session.
    AcBarberRequest request{};
    request.schema = AC_BARBER_SCHEMA;
    request.bridge_epoch = 2u;
    request.session_generation = 5u;
    assert(AcBarber_RequestIsCurrent(request, 2u, 5u));
    assert(!AcBarber_RequestIsCurrent(request, 3u, 5u));
    assert(!AcBarber_RequestIsCurrent(request, 2u, 6u));
    assert(!AcBarber_RequestIsCurrent(request, 2u, 0u));
    request.schema = 0u;
    assert(!AcBarber_RequestIsCurrent(request, 2u, 5u));
    return 0;
}
