#include <cassert>
#include <climits>
#include <limits>

#include "particle_policy.h"

static AcParticlePolicySample Normal() {
    AcParticlePolicySample sample = {};
    sample.fixed_level = -1;
    sample.auto_degrades = 1;
    sample.adaptive_bias = 1.0f;
    sample.distance_offset_m = 50.0f;
    sample.shared_distance_squared_m2 = 625.0f;
    return sample;
}

static void ExpectInvalid(const AcParticlePolicySample& sample) {
    AcParticleRenderPolicy out = {~0u, 17, 11.0f, 12.0f, 13.0f};
    assert(!AcBridge_ResolveParticleRenderPolicy(sample, &out));
    assert(out.flags == 0 && out.fixed_level == 0 && out.distance_offset_m == 0.0f &&
        out.effective_bias == 0.0f && out.shared_distance_squared_m2 == 0.0f);
}

int main() {
    assert(AcBridge_ParticlePolicyAnchorsValid(true, 1, 2, 2, 3, 3));
    assert(!AcBridge_ParticlePolicyAnchorsValid(false, 1, 2, 2, 3, 3));
    assert(!AcBridge_ParticlePolicyAnchorsValid(true, 0, 2, 2, 3, 3));
    assert(!AcBridge_ParticlePolicyAnchorsValid(true, 1, 0, 0, 3, 3));
    assert(!AcBridge_ParticlePolicyAnchorsValid(true, 1, 2, 2, 0, 0));
    assert(!AcBridge_ParticlePolicyAnchorsValid(true, 1, 2, 4, 3, 3));
    assert(!AcBridge_ParticlePolicyAnchorsValid(true, 1, 2, 2, 3, 4));

    AcParticlePolicySample sample = Normal();
    AcParticleRenderPolicy out = {};
    assert(AcBridge_ResolveParticleRenderPolicy(sample, &out));
    assert(out.flags == AC_PARTICLE_RENDER_POLICY_VALID && out.fixed_level == -1);
    assert(out.effective_bias == 1.0f && out.distance_offset_m == 50.0f);
    assert(out.shared_distance_squared_m2 == 625.0f);

    // The observed UI-preview case must not disable normal-world degradation.
    sample.creature_mode = 1;
    sample.current_disabled = 1;
    assert(AcBridge_ResolveParticleRenderPolicy(sample, &out));
    assert(out.flags == AC_PARTICLE_RENDER_POLICY_VALID);
    sample.saved_world_disabled = 7;
    sample.current_disabled = 0;
    assert(AcBridge_ResolveParticleRenderPolicy(sample, &out));
    assert(out.flags & AC_PARTICLE_RENDER_FORCE_HIGHEST);
    sample.creature_mode = 0;
    assert(AcBridge_ResolveParticleRenderPolicy(sample, &out));
    assert(out.flags == AC_PARTICLE_RENDER_POLICY_VALID);
    sample.current_disabled = 1;
    assert(AcBridge_ResolveParticleRenderPolicy(sample, &out));
    assert(out.flags & AC_PARTICLE_RENDER_FORCE_HIGHEST);

    // Preserve finite raw preferences and the separately sampled shared threshold.
    sample = Normal();
    sample.auto_degrades = 0;
    sample.manual_bias = -2.0f;
    sample.adaptive_bias = std::numeric_limits<float>::quiet_NaN();
    sample.fixed_level = INT_MAX;
    sample.distance_offset_m = -5.0f;
    sample.shared_distance_squared_m2 = 0.0f;
    assert(AcBridge_ResolveParticleRenderPolicy(sample, &out));
    assert(out.effective_bias == -2.0f && out.fixed_level == INT_MAX);
    assert(out.distance_offset_m == -5.0f && out.shared_distance_squared_m2 == 0.0f);
    sample.auto_degrades = 2;
    ExpectInvalid(sample); // Nonzero byte selects the invalid adaptive value.
    sample = Normal();
    sample.manual_bias = std::numeric_limits<float>::infinity();
    assert(AcBridge_ResolveParticleRenderPolicy(sample, &out)); // Unselected bias is irrelevant.
    sample.auto_degrades = 0;
    ExpectInvalid(sample);

    sample = Normal();
    sample.fixed_level = -2;
    ExpectInvalid(sample);
    sample = Normal();
    sample.distance_offset_m = std::numeric_limits<float>::infinity();
    ExpectInvalid(sample);
    sample = Normal();
    sample.shared_distance_squared_m2 = -1.0f;
    ExpectInvalid(sample);
    sample.shared_distance_squared_m2 = std::numeric_limits<float>::quiet_NaN();
    ExpectInvalid(sample);
    assert(!AcBridge_ResolveParticleRenderPolicy(Normal(), nullptr));
    return 0;
}
