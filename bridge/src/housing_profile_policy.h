// housing_profile_policy.h -- when the housing capture publishes a new profile generation (ADR 0038).
//
// ADR 0038 and re/offsets/housing.md promise one profile generation per profile notice, unchanged
// refreshes included: re-using a marker in range (retail's reopen gesture) sends the same profile
// again, and the UE side keys the Housing window's close and its indeterminate-retry block on the
// generation. So a publish is skipped only when neither the content nor the notice count moved.
//
// Pure function of its inputs so bridge/tests can prove it without the client.
#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

namespace AcHousingProfilePolicy {

// bEverPublished: a profile was published before (the first always publishes). Last / LastNotice:
// the content and notice count last published. Next / NextNotice: the content and notice count now.
inline bool ShouldPublishProfile(bool bEverPublished, const AcHousingProfileSnapshot& Last,
    uint32_t LastNotice, const AcHousingProfileSnapshot& Next, uint32_t NextNotice) {
    if (!bEverPublished) return true;
    if (NextNotice != LastNotice) return true;
    return memcmp(&Next, &Last, sizeof(Next)) != 0;
}

}  // namespace AcHousingProfilePolicy
