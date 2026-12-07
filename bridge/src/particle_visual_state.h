#pragma once

#include <cmath>
#include <stdint.h>
#include "ac_bridge_protocol.h"

namespace AcParticleVisualCapture {

static inline bool IsFinite(const AcVec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

static inline bool IsValidState(const AcParticleVisualState& state, uint32_t maximumSlots) {
    const AcQuat& rotation = state.rotation;
    const float norm = rotation.w * rotation.w + rotation.x * rotation.x +
        rotation.y * rotation.y + rotation.z * rotation.z;
    return maximumSlots <= AC_BRIDGE_MAX_PARTICLE_SLOTS && state.slot_index < maximumSlots &&
        (state.base_gfx_id >> 24) == 1 && IsFinite(state.origin) && IsFinite(state.scale) &&
        IsFinite(state.root_sort_center) && std::isfinite(norm) && norm > 0.5f && norm < 1.5f &&
        std::isfinite(state.material_alpha) && state.material_alpha >= 0 && state.material_alpha <= 1;
}

static inline bool IsValidAssociation(uintptr_t part, uintptr_t storedPart) {
    // Particle parts normally have null physobj. Array membership is identity.
    return part != 0 && part == storedPart;
}

static inline void FailRange(AcParticleVisualRange& range, uint32_t reason) {
    range.flags &= ~AC_PARTICLE_VISUAL_RANGE_COMPLETE;
    range.flags |= reason;
    range.count = 0; // partial writes are never published as an empty success
}

static inline bool CanAppend(const AcParticleVisualRange& range, uint32_t capacity) {
    return !(range.flags & (AC_PARTICLE_VISUAL_RANGE_FAULT | AC_PARTICLE_VISUAL_RANGE_TRUNCATED)) &&
        range.first <= capacity && range.count < capacity - range.first;
}

static inline bool CompleteRange(AcParticleVisualRange& range, uint32_t occupiedCount) {
    if (range.flags & (AC_PARTICLE_VISUAL_RANGE_FAULT | AC_PARTICLE_VISUAL_RANGE_TRUNCATED)) {
        range.count = 0;
        return false;
    }
    if (range.count != occupiedCount || !IsFinite(range.child_origin)) {
        FailRange(range, AC_PARTICLE_VISUAL_RANGE_FAULT);
        return false;
    }
    range.flags |= AC_PARTICLE_VISUAL_RANGE_COMPLETE;
    return true;
}

} // namespace AcParticleVisualCapture
