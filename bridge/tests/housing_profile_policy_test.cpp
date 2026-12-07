#include <cassert>
#include <cstdint>

#include "housing_profile_policy.h"

// When the housing capture publishes a new profile generation (ADR 0038: one per profile notice).
int main() {
    using AcHousingProfilePolicy::ShouldPublishProfile;

    AcHousingProfileSnapshot cottage{};
    cottage.flags = AC_HOUSING_PROFILE_VALID | AC_HOUSING_PROFILE_ACTIVE;
    cottage.marker_iid = 0x7A1234u;
    cottage.house_type = 1u;
    cottage.purchase_count = 1u;
    cottage.purchase[0].wcid = 273u;
    cottage.purchase[0].required = 150u;

    // The first profile always publishes, whatever the notice count.
    assert(ShouldPublishProfile(false, AcHousingProfileSnapshot{}, 0u, cottage, 0u));

    // The marker used again in range: the same content with a new notice publishes (the reopen).
    assert(ShouldPublishProfile(true, cottage, 3u, cottage, 4u));

    // Nothing new: the same content and the same notice is skipped (every frame's re-read).
    assert(!ShouldPublishProfile(true, cottage, 4u, cottage, 4u));

    // Changed content publishes without a notice (leaving range clears ACTIVE in place).
    AcHousingProfileSnapshot left = cottage;
    left.flags &= ~AC_HOUSING_PROFILE_ACTIVE;
    assert(ShouldPublishProfile(true, cottage, 4u, left, 4u));

    // A payment moving publishes too.
    AcHousingProfileSnapshot paid = cottage;
    paid.purchase[0].paid = 100u;
    assert(ShouldPublishProfile(true, cottage, 4u, paid, 4u));
    return 0;
}
