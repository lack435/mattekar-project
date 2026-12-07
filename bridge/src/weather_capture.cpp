// weather_capture.cpp -- read the retail GameSky after it realizes the current
// frame's time-dependent sky objects.

#include <windows.h>
#include <stdint.h>
#include "weather_capture.h"
#include "particle_capture.h"

namespace {
    // The fixed global holds the active LScape pointer. Its GameSky pointer is
    // live-verified at +0x20; GameSky begins with sky_obj_pos.
    constexpr uint32_t LSCAPE_PTR_RVA = 0x4456f0;
    constexpr uint32_t LSCAPE_GAME_SKY = 0x20;
    // CGameTime* global (the same one client_lighting_phase.cpp drives) and its
    // present_time_of_day: the day fraction GameSky::UseTime passes to
    // CRegionDesc::GetSky (re/offsets/weather.md; live-verified 2026-09-28 at phase
    // 0.0625 -> 0.06250).
    constexpr uint32_t GAMETIME_PTR_RVA = 0x4ee9c8;
    constexpr uint32_t GAMETIME_PRESENT_TIME_OF_DAY = 0x48;
}

static void ReadOriginalViewSky(uintptr_t module_base, uintptr_t game_sky,
    const AcClientCelestialPosition* positions, uint32_t count, AcOriginalViewSky& out,
    AcOriginalViewSkyParticleFrame& particles) {
    // The fields below are read together on the retail render thread. A fault in
    // these extra background fields does not invalidate the existing celestial cast.
    __try {
        if (!count || (positions[0].gfx_id >> 24) != 1u ||
            (positions[0].properties & 5u) != 0 ||
            *reinterpret_cast<const uint8_t*>(module_base + 0x4427a9)) return;
        const auto* objects = reinterpret_cast<const AcClientCelestialArray32*>(game_sky + 0x0c);
        const auto* physics_objects = reinterpret_cast<const uintptr_t*>(objects->data_address);
        if (!physics_objects || objects->count > objects->capacity ||
            objects->count > AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS || objects->count == 0 ||
            !physics_objects[0]) return;
        out.dome_gfx_id = positions[0].gfx_id;
        const uint32_t paired_count = count < objects->count ? count : objects->count;
        for (uint32_t index = 0; index < paired_count; ++index) {
            const AcClientCelestialPosition& position = positions[index];
            // The scrolling cloud is a before-landscape, non-weather GfxObj.
            if ((position.properties & 7u) != 2u || (position.gfx_id >> 24) != 1u ||
                !(position.transparent < 100.0f) ||
                (position.tex_velocity_x == 0.0f && position.tex_velocity_y == 0.0f)) continue;
            const uintptr_t object = physics_objects[index];
            if (!object) continue;
            const uintptr_t parts = *reinterpret_cast<const uintptr_t*>(object + 0x10);
            if (!parts || *reinterpret_cast<const uint32_t*>(parts + 0x58) != 1u) continue;
            const auto* part_list = *reinterpret_cast<const uintptr_t* const*>(parts + 0x5c);
            if (!part_list || !part_list[0]) continue;
            const auto* gfx_list = *reinterpret_cast<const uintptr_t* const*>(part_list[0] + 0x20);
            if (!gfx_list || !gfx_list[0]) continue;
            const uintptr_t gfx = gfx_list[0];
            if (*reinterpret_cast<const uint32_t*>(gfx + 0x28) != position.gfx_id) continue;
            const uintptr_t mesh = *reinterpret_cast<const uintptr_t*>(gfx + 0x6c);
            if (!mesh || !*reinterpret_cast<const uint8_t*>(mesh + 0x15)) continue;
            const float u = *reinterpret_cast<const float*>(mesh + 0x18);
            const float v = *reinterpret_cast<const float*>(mesh + 0x1c);
            if (!std::isfinite(u) || !std::isfinite(v)) continue;
            out.cloud_gfx_id = position.gfx_id;
            out.cloud_u = u;
            out.cloud_v = v;
            break;
        }
        for (uint32_t index = 0; index < paired_count; ++index) {
            const AcClientCelestialPosition& position = positions[index];
            // Admit scripted clear-sky roots in the before-landscape pass.
            if ((position.properties & 5u) != 0 || !physics_objects[index]) continue;
            if (!AcBridge_AppendOriginalViewSkyParticles(physics_objects[index], particles)) {
                particles.count = 0;
                break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = AcOriginalViewSky{};
        particles.count = 0;
    }
}

bool AcBridge_GetActiveRain(uintptr_t module_base, bool* out_raining) {
    if (out_raining) *out_raining = false;
    __try {
        if (!module_base) return false;
        const uintptr_t lscape = *reinterpret_cast<uint32_t*>(
            module_base + LSCAPE_PTR_RVA);
        if (!lscape) return false;
        const uintptr_t game_sky = *reinterpret_cast<uint32_t*>(
            lscape + LSCAPE_GAME_SKY);
        if (!game_sky) return false;
        const AcClientCelestialArray32* positions =
            reinterpret_cast<const AcClientCelestialArray32*>(game_sky);
        const AcClientCelestialPosition* data =
            reinterpret_cast<const AcClientCelestialPosition*>(
                static_cast<uintptr_t>(positions->data_address));
        return AcBridge_TryGetActiveRain(
            data, positions->capacity, positions->count, out_raining);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool AcBridge_CaptureSky(uintptr_t module_base, AcSky* out, AcOriginalViewSky& background,
    AcOriginalViewSkyParticleFrame& particles) {
    if (out) *out = AcSky{};
    background = AcOriginalViewSky{};
    particles.count = 0;
    __try {
        if (!module_base || !out) return false;
        const uintptr_t lscape = *reinterpret_cast<uint32_t*>(
            module_base + LSCAPE_PTR_RVA);
        if (!lscape) return false;
        const uintptr_t game_sky = *reinterpret_cast<uint32_t*>(
            lscape + LSCAPE_GAME_SKY);
        if (!game_sky) return false;
        const AcClientCelestialArray32* positions =
            reinterpret_cast<const AcClientCelestialArray32*>(game_sky);
        const AcClientCelestialPosition* data =
            reinterpret_cast<const AcClientCelestialPosition*>(
                static_cast<uintptr_t>(positions->data_address));
        if (!AcBridge_FillCelestialBodies(
                data, positions->capacity, positions->count, out)) {
            *out = AcSky{};
            return false;
        }
        // The day fraction is optional: an unreadable clock leaves the bodies valid.
        const uintptr_t game_time = *reinterpret_cast<uint32_t*>(
            module_base + GAMETIME_PTR_RVA);
        if (game_time) {
            AcBridge_SetSkyDayFraction(out, *reinterpret_cast<const float*>(
                game_time + GAMETIME_PRESENT_TIME_OF_DAY));
        }
        ReadOriginalViewSky(module_base, game_sky, data, positions->count, background, particles);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = AcSky{};
        return false;
    }
}
