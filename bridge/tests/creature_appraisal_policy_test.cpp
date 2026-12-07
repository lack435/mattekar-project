#include "creature_appraisal_policy.h"
#include <assert.h>

int main()
{
    // Native vtable word, then attribute ids 1..6. Distinct values catch the
    // Quickness/Coordination order difference from the UI.
    const uint32_t Profile[] = {0, 212, 170, 120, 195, 220, 230};
    AcUiAppraisal Appraisal{};
    Appraisal.flags = AC_APPRAISAL_SUCCESS | AC_APPRAISAL_HAS_CREATURE;
    Appraisal.creature_health = 85;
    AcBridge_CopyCreatureAttributes(Profile, Appraisal);
    assert(Appraisal.flags & AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES);
    assert(Appraisal.creature_strength == 212);
    assert(Appraisal.creature_endurance == 170);
    assert(Appraisal.creature_coordination == 195);
    assert(Appraisal.creature_quickness == 120);
    assert(Appraisal.creature_focus == 220);
    assert(Appraisal.creature_self == 230);
    assert(Appraisal.creature_health == 85);

    AcUiAppraisal Missing{};
    Missing.flags = AC_APPRAISAL_SUCCESS;
    AcBridge_CopyCreatureAttributes(nullptr, Missing);
    assert(!(Missing.flags & AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES));
    assert(Missing.creature_strength == 0);

    AcUiAppraisal Failed{};
    AcBridge_CopyCreatureAttributes(Profile, Failed);
    assert(!(Failed.flags & AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES));
    assert(Failed.creature_strength == 0);

    const uint32_t Partial[] = {0, 0, 170, 0, 195, 0, 0xFFFFFFFFu};
    AcBridge_CopyCreatureAttributes(Partial, Missing);
    assert(Missing.flags & AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES);
    assert(Missing.creature_strength == 0);
    assert(Missing.creature_endurance == 170);
    assert(Missing.creature_quickness == 0);
    assert(Missing.creature_coordination == 195);
    assert(Missing.creature_self == 0xFFFFFFFFu);
    return 0;
}
