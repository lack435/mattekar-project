#include <assert.h>
#include <limits>
#include "../src/particle_visual_state.h"

int main() {
    using namespace AcParticleVisualCapture;
    AcParticleVisualState state = {};
    state.base_gfx_id = 0x01000001;
    state.rotation.w = 1;
    state.scale = { 1, 1, 1 };
    state.material_alpha = 1;
    assert(IsValidState(state, 1));
    state.material_alpha = 0; // zero alpha is a real current slot, not a read fault
    state.scale = {}; // scale can legitimately cross zero during a life ramp
    assert(IsValidState(state, 1));
    state.slot_index = 1;
    assert(!IsValidState(state, 1));
    state.slot_index = 0;
    assert(!IsValidState(state, 0));
    assert(!IsValidState(state, AC_BRIDGE_MAX_PARTICLE_SLOTS + 1));
    state.material_alpha = std::numeric_limits<float>::quiet_NaN();
    assert(!IsValidState(state, 1));
    state.material_alpha = 1.01f;
    assert(!IsValidState(state, 1));
    state.material_alpha = 1;
    state.rotation.w = 0;
    assert(!IsValidState(state, 1));
    state.rotation.w = 1;
    state.root_sort_center.x = std::numeric_limits<float>::infinity();
    assert(!IsValidState(state, 1));
    assert(IsValidAssociation(0x1000, 0x1000));
    assert(!IsValidAssociation(0, 0));
    assert(!IsValidAssociation(0x1000, 0x2000));

    AcParticleVisualRange range = {};
    assert(CompleteRange(range, 0)); // complete-empty removes the previous presentation
    assert(range.flags & AC_PARTICLE_VISUAL_RANGE_COMPLETE);
    range = {};
    range.first = 2;
    assert(CanAppend(range, 3));
    ++range.count;
    assert(!CanAppend(range, 3));
    assert(CompleteRange(range, 1)); // exactly full is valid
    FailRange(range, AC_PARTICLE_VISUAL_RANGE_TRUNCATED);
    assert(!CompleteRange(range, 2) && range.count == 0);
    assert(!(range.flags & AC_PARTICLE_VISUAL_RANGE_COMPLETE));
    assert(!CanAppend(range, 10));
    range = {};
    range.first = UINT32_MAX;
    range.count = 1;
    assert(!CanAppend(range, 3)); // subtraction guard prevents wraparound
    range = {};
    range.count = 1;
    assert(!CompleteRange(range, 2)); // an incomplete walk is not complete-empty
    assert(range.count == 0 && (range.flags & AC_PARTICLE_VISUAL_RANGE_FAULT));
    assert(!(range.flags & AC_PARTICLE_VISUAL_RANGE_COMPLETE));
    return 0;
}
