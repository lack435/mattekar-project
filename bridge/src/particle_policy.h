// particle_policy.h -- read-only normal-world particle degrade policy.
#pragma once

#include <cmath>
#include <stdint.h>

#include "ac_bridge_protocol.h"

// Plain sampled values keep policy selection testable without a retail process.
struct AcParticlePolicySample {
    int32_t creature_mode;
    int32_t saved_world_disabled;
    int32_t current_disabled;
    int32_t fixed_level;
    uint8_t auto_degrades;
    float manual_bias;
    float adaptive_bias;
    float distance_offset_m;
    float shared_distance_squared_m2;
};

static inline bool AcBridge_ParticlePolicyAnchorsValid(
    bool inWorld, uintptr_t smartbox, uint32_t objectMaint, uint32_t expectedObjectMaint,
    uint32_t player, uint32_t expectedPlayer) {
    return inWorld && smartbox != 0 && objectMaint != 0 && player != 0 &&
        objectMaint == expectedObjectMaint && player == expectedPlayer;
}

static inline bool AcBridge_ResolveParticleRenderPolicy(
    const AcParticlePolicySample& sample, AcParticleRenderPolicy* out) {
    if (out == nullptr) return false;
    *out = AcParticleRenderPolicy{};
    const float bias = sample.auto_degrades != 0 ? sample.adaptive_bias : sample.manual_bias;
    if (sample.fixed_level < -1 || !std::isfinite(bias) ||
        !std::isfinite(sample.distance_offset_m) ||
        !std::isfinite(sample.shared_distance_squared_m2) ||
        sample.shared_distance_squared_m2 < 0.0f) return false;

    // Creature/UI preview rendering leaves the global override active until the
    // next world draw. SmartBox::SetNormalMode restores this saved world value.
    const bool disabled = (sample.creature_mode != 0
        ? sample.saved_world_disabled : sample.current_disabled) != 0;
    out->fixed_level = sample.fixed_level;
    out->distance_offset_m = sample.distance_offset_m;
    out->effective_bias = bias;
    out->shared_distance_squared_m2 = sample.shared_distance_squared_m2;
    out->flags = AC_PARTICLE_RENDER_POLICY_VALID |
        (disabled ? AC_PARTICLE_RENDER_FORCE_HIGHEST : 0u);
    return true;
}

// Called on the existing frame-gather thread; no hooks, native calls, or cache.
// A false result leaves a fresh invalid (zeroed) payload, including on read fault.
bool AcBridge_GatherParticleRenderPolicy(
    uintptr_t base, bool inWorld, AcParticleRenderPolicy* out);
