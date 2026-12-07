#include "particle_policy.h"

#include <windows.h>

namespace {
    // Supported acclient.exe: fixed image base 0x400000. RVAs below were checked
    // against the executable; SmartBox anchors match GatherCamera's read path.
    const uintptr_t SMARTBOX_RVA = 0x43DA58;
    const uintptr_t OBJECT_MAINT_RVA = 0x442ADC;
    const uintptr_t PLAYER_RVA = 0x444D68;
    const uintptr_t DISABLE_DEGRADES_RVA = 0x4452F4;
    const uintptr_t FIXED_LEVEL_RVA = 0x41FC7C;
    const uintptr_t AUTO_DEGRADES_RVA = 0x41FC78;
    const uintptr_t MANUAL_BIAS_RVA = 0x467318;
    const uintptr_t ADAPTIVE_BIAS_RVA = 0x46731C;
    const uintptr_t DISTANCE_OFFSET_RVA = 0x41FC68;
    const uintptr_t PARTICLE_SHARED_DISTANCE_SQUARED_RVA = 0x46C208;
}

bool AcBridge_GatherParticleRenderPolicy(
    uintptr_t base, bool inWorld, AcParticleRenderPolicy* out) {
    if (out == nullptr) return false;
    *out = AcParticleRenderPolicy{};
    if (!inWorld || base == 0) return false;

    __try {
        const uintptr_t smartbox = *reinterpret_cast<const uint32_t*>(base + SMARTBOX_RVA);
        if (smartbox == 0) return false;
        if (!AcBridge_ParticlePolicyAnchorsValid(inWorld, smartbox,
            *reinterpret_cast<const uint32_t*>(smartbox + 0xAC),
            *reinterpret_cast<const uint32_t*>(base + OBJECT_MAINT_RVA),
            *reinterpret_cast<const uint32_t*>(smartbox + 0xF8),
            *reinterpret_cast<const uint32_t*>(base + PLAYER_RVA))) return false;

        AcParticlePolicySample sample = {};
        sample.creature_mode = *reinterpret_cast<const int32_t*>(smartbox + 0xBC);
        sample.saved_world_disabled = *reinterpret_cast<const int32_t*>(smartbox + 0xD4);
        sample.current_disabled = *reinterpret_cast<const int32_t*>(base + DISABLE_DEGRADES_RVA);
        sample.fixed_level = *reinterpret_cast<const int32_t*>(base + FIXED_LEVEL_RVA);
        sample.auto_degrades = *reinterpret_cast<const uint8_t*>(base + AUTO_DEGRADES_RVA);
        sample.manual_bias = *reinterpret_cast<const float*>(base + MANUAL_BIAS_RVA);
        sample.adaptive_bias = *reinterpret_cast<const float*>(base + ADAPTIVE_BIAS_RVA);
        sample.distance_offset_m = *reinterpret_cast<const float*>(base + DISTANCE_OFFSET_RVA);
        // This cached threshold is updated from adaptive tuning independently of
        // the manual/automatic bias selector. Do not derive it from effective_bias.
        sample.shared_distance_squared_m2 =
            *reinterpret_cast<const float*>(base + PARTICLE_SHARED_DISTANCE_SQUARED_RVA);
        return AcBridge_ResolveParticleRenderPolicy(sample, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = AcParticleRenderPolicy{};
        return false;
    }
}
