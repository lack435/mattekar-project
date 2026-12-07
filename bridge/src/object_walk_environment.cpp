// object_walk_environment.cpp -- the per-frame camera, lighting, weather and sky gathers.
// Split from object_walk.cpp; the client layout and read helpers it uses are in
// object_walk_internal.h, and AcBridge_PublishFrame (object_walk.cpp) drives it.

#include <windows.h>
#include <float.h>
#include <math.h>
#include "weather_capture.h"
#include "object_walk_internal.h"

namespace ObjectWalkPrivate {
    uint32_t GatherObjectTextureDetail(uintptr_t base) {
        constexpr uintptr_t ShouldDropHighDetailRva = 0x14D310;
        constexpr uintptr_t DiskControllerRva = 0x437BAC;
        const uintptr_t function = base + ShouldDropHighDetailRva;
        __try {
            // Check the entry that loads the archive controller before calling it.
            if (U16(function) != 0x0D8B || U32(function + 2) != base + DiskControllerRva ||
                U16(function + 6) != 0x418B || U32(base + DiskControllerRva) == 0) {
                return 0u;
            }
            using ShouldDropHighDetail = bool(__cdecl*)();
            return reinterpret_cast<ShouldDropHighDetail>(function)() ? AC_FRAME_STANDARD_OBJECT_TEXTURES : 0u;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0u;
        }
    }

    // Read the camera straight from SmartBox.viewer (the client's authoritative
    // viewpoint) instead of decoding the D3D9 VIEW -- robust across render passes, so
    // no multi-pass gating / tooltip rejection / reconstruction. Returns false (and
    // leaves *out untouched) on a bad/pre-login read. POD-only locals so __try is safe.
    bool GatherCamera(uintptr_t base, AcCamera* out) {
        __try {
            uintptr_t sb = *reinterpret_cast<uintptr_t*>(base + SMARTBOX_RVA);
            if (!sb) return false;
            // Validate: SmartBox must hold the same obj-maint + player as the known
            // globals, so we never read a stale/garbage viewer (e.g. pre-login).
            // (COBJECTMAINT_RVA 0x442adc is an alias of SmartBox.m_pObjMaint's 0x444d64
            // anchor in client-functions.md -- same CObjectMaint*, not a wrong constant.)
            if (U32(sb + SB_OBJMAINT) != U32(base + COBJECTMAINT_RVA)) return false;
            if (U32(sb + SB_PLAYER)   != U32(base + PLAYER_OBJECT_RVA)) return false;

            out->origin.x = F32(sb + SB_VIEWER_ORIGIN);
            out->origin.y = F32(sb + SB_VIEWER_ORIGIN + 4);
            out->origin.z = F32(sb + SB_VIEWER_ORIGIN + 8);
            out->rotation.w = F32(sb + SB_VIEWER_QUAT);       // AC native quat (w,x,y,z);
            out->rotation.x = F32(sb + SB_VIEWER_QUAT + 4);   // camera forward = local +Y.
            out->rotation.y = F32(sb + SB_VIEWER_QUAT + 8);   // UE applies the object
            out->rotation.z = F32(sb + SB_VIEWER_QUAT + 12);  // C=(x,-y,z) convention.
            // m_fGameFOV is HORIZONTAL radians; publish VERTICAL degrees (UE expects
            // vertical). Client renders 1024x768 (4:3): vfov = 2*atan(tan(hfov/2)*0.75).
            float hfov = F32(sb + SB_FOV);
            out->fov_degrees = 2.0f * atanf(tanf(hfov * 0.5f) * 0.75f) * (180.0f / 3.14159265f);
            out->mode = 1; // valid camera
            out->cell_id = U32(sb + SB_VIEWER_CELL); // origin is local to this landblock
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // World lighting globals (re/offsets/globals.md "World lighting globals",
    // live-verified 2026-07-02): Render::world_lights is an INLINE LightParms at
    // RVA 0x4682B0 (ambient rgb 3f @+0, sunlight rgb 3f @+12, sunlight dir 3f
    // @+24 NOT unit length, m_bSunlightValid dword @+36); Timer::cur_time is a
    // double at RVA 0x4379a8; SmartBox carries game_ambient_level (float, +204)
    // and game_ambient_color (ARGB u32, +208). m_bSunlightValid is NOT a
    // snapshot-valid bit: zero requests renderer recomposition, while nonzero
    // means the composed RenderLight is current.
    const uint32_t WORLD_LIGHTS_RVA = 0x4682B0;
    const uint32_t CUR_TIME_RVA     = 0x4379a8;
    const uint32_t LP_AMBIENT = 0, LP_SUN_COLOR = 12, LP_SUN_DIR = 24, LP_SUN_VALID = 36;
    const uint32_t SB_AMBIENT_LEVEL = 204, SB_AMBIENT_COLOR = 208;

    // Clamp a 0..1 float to a color byte.
    uint32_t ColorByte(float v) {
        if (!(v > 0.0f)) return 0;          // NaN-safe: NaN fails the compare
        if (v >= 1.0f) return 255;
        return (uint32_t)(v * 255.0f + 0.5f);
    }
    uint32_t PackArgb(float r, float g, float b) {
        return 0xFF000000u | (ColorByte(r) << 16) | (ColorByte(g) << 8) | ColorByte(b);
    }

    // Read the live lighting state (direct global reads, no client calls). Guarded
    // like GatherCamera: on any bad read *out keeps its zero-init (flags 0), which
    // the UE side treats as "no lighting yet" and falls back to fixed daylight.
    // The SmartBox validation anchors gate the ambient fields the same way the
    // camera is gated, so pre-login garbage is never published. POD-only (SEH).
    void GatherLighting(uintptr_t base, AcLighting* out) {
        __try {
            uintptr_t lp = base + WORLD_LIGHTS_RVA; // inline struct, not a pointer
            const double gameTime = *reinterpret_cast<double*>(base + CUR_TIME_RVA);
            const AcVec3 sunDir = { F32(lp + LP_SUN_DIR), F32(lp + LP_SUN_DIR + 4),
                                    F32(lp + LP_SUN_DIR + 8) };
            const AcVec3 sunColor = { F32(lp + LP_SUN_COLOR), F32(lp + LP_SUN_COLOR + 4),
                                      F32(lp + LP_SUN_COLOR + 8) };
            const AcVec3 ambient = { F32(lp + LP_AMBIENT), F32(lp + LP_AMBIENT + 4),
                                     F32(lp + LP_AMBIENT + 8) };
            if (!_finite(gameTime) || gameTime < 0.0 ||
                !_finite(sunDir.x) || !_finite(sunDir.y) || !_finite(sunDir.z) ||
                !_finite(sunColor.x) || !_finite(sunColor.y) || !_finite(sunColor.z) ||
                !_finite(ambient.x) || !_finite(ambient.y) || !_finite(ambient.z)) {
                *out = AcLighting{};
                return;
            }

            out->game_time = gameTime;
            out->sun_direction = sunDir;
            out->sun_color = PackArgb(sunColor.x, sunColor.y, sunColor.z);
            out->ambient_color = PackArgb(ambient.x, ambient.y, ambient.z);
            uint32_t flags = AC_LIGHTING_STATE_VALID;
            if (U32(lp + LP_SUN_VALID) == 0) flags |= AC_LIGHTING_RECOMPOSE_PENDING;

            uintptr_t sb = *reinterpret_cast<uintptr_t*>(base + SMARTBOX_RVA);
            if (sb &&
                U32(sb + SB_OBJMAINT) == U32(base + COBJECTMAINT_RVA) &&
                U32(sb + SB_PLAYER)   == U32(base + PLAYER_OBJECT_RVA)) {
                const float ambientLevel = F32(sb + SB_AMBIENT_LEVEL);
                if (_finite(ambientLevel) && ambientLevel >= 0.0f && ambientLevel <= 1.0f) {
                    out->ambient_level = ambientLevel;
                    out->ambient_source_color = U32(sb + SB_AMBIENT_COLOR);
                    flags |= AC_LIGHTING_AMBIENT_VALID;
                }
            }
            out->flags = flags;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            *out = AcLighting{}; // partial write discarded; flags 0 = invalid
        }
    }

    AcOriginalViewEntityFog GatherOriginalViewEntityFog(uintptr_t base) {
        constexpr uintptr_t RenderDeviceRva = 0x470340;
        constexpr uintptr_t SetFogPropertiesRva = 0x1a4080;
        constexpr uintptr_t FogColorOffset = 0x4ac;
        constexpr uintptr_t FogEnabledOffset = 0x4bc;
        constexpr uintptr_t FogFarOffset = 0x4c0;
        constexpr uintptr_t FogNearOffset = 0x4c4;
        constexpr uint8_t SetFogPropertiesEntry[] = {
            0x56, 0x8b, 0xf1, 0x8a, 0x86, 0x70, 0x04, 0x00, 0x00, 0x84, 0xc0, 0x57
        };
        __try {
            const uintptr_t device = U32(base + RenderDeviceRva);
            if (!device || !U32(device + 0x468) ||
                memcmp(reinterpret_cast<const void*>(base + SetFogPropertiesRva),
                    SetFogPropertiesEntry, sizeof(SetFogPropertiesEntry)) != 0) {
                return {};
            }
            const auto nearMeters = F32(device + FogNearOffset);
            const auto farMeters = F32(device + FogFarOffset);
            const AcVec3 color = { F32(device + FogColorOffset), F32(device + FogColorOffset + 4),
                                  F32(device + FogColorOffset + 8) };
            const uint8_t enabled = U8(device + FogEnabledOffset);
            if (!_finite(nearMeters) || !_finite(farMeters) || enabled > 1 ||
                !(color.x >= 0.0f && color.x <= 1.0f && color.y >= 0.0f && color.y <= 1.0f &&
                  color.z >= 0.0f && color.z <= 1.0f)) {
                return {};
            }
            const auto red = static_cast<uint32_t>(static_cast<double>(color.x) * 255.0);
            const auto green = static_cast<uint32_t>(static_cast<double>(color.y) * 255.0);
            const auto blue = static_cast<uint32_t>(static_cast<double>(color.z) * 255.0);
            const uint32_t flags = AC_ORIGINAL_VIEW_ENTITY_FOG_VALID |
                (enabled ? AC_ORIGINAL_VIEW_ENTITY_FOG_ENABLED : 0u);
            return { nearMeters, farMeters, 0xff000000u | (red << 16) | (green << 8) | blue, flags };
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return {};
        }
    }

    AcWeatherPublication g_weatherPublication;
    uint32_t g_skyEpoch = 0;
    uint32_t g_skyLastVisibleHash = 0xffffffffu; // FNV-1a of the visible gfx_id set; 0xffffffff = unset

    // Read the validated selected SkyDesc day group. The 20-profile semantics
    // below are generated from the same abandoned retail Dereth DAT as
    // weather_profiles.json. Any other region/profile shape fails closed.
    void GatherWeather(uintptr_t base, AcWeather* out) {
        __try {
            const uintptr_t region = U32(base + REGION_DESC_RVA);
            if (!region) return;
            const uintptr_t sky = U32(region + REGION_SKY);
            if (!sky) return;

            const uint32_t group = U32(sky + SKY_PRESENT_DAY_GROUP);
            const uint32_t count = U32(sky + SKY_DAY_GROUP_COUNT);
            if (count != AcDerethWeatherDayGroupCount || group >= count) return;

            const bool enabled = U8(base + WEATHER_GATE_RVA) != 0;
            bool rain = false;
            if (enabled && AcIsStormCapableDayGroup(group) && !AcBridge_GetActiveRain(base, &rain)) {
                // The landscape can be briefly absent on a portal or landblock transition.
                rain = g_weatherPublication.WasRaining(group, enabled);
            }
            *out = g_weatherPublication.Publish(group, enabled, rain);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            *out = AcWeather{};
        }
    }

    // Publish the client-authored celestial cast (v94, issue #1437) and stamp its
    // epoch. sky_epoch bumps only when the visible set of celestial gfx_ids changes
    // (a body rises or sets); arc_angle advances every frame and is deliberately not
    // part of the signature. The signature is an order-independent sum so a slot
    // reshuffle by the client does not manufacture a spurious epoch edge.
    void GatherSky(uintptr_t base, AcSky* out, AcOriginalViewSky& background,
        AcOriginalViewSkyParticleFrame& particles) {
        if (!AcBridge_CaptureSky(base, out, background, particles)) {
            // Fail closed: AcBridge_CaptureSky already zeroed *out. Preserve the last
            // epoch so a transient LScape clear on a portal transition is not an edge.
            out->sky_epoch = g_skyEpoch;
            return;
        }
        uint32_t signature = 0;
        for (uint32_t i = 0; i < out->body_count; ++i) {
            const AcCelestialBody& b = out->bodies[i];
            const bool visible = b.transparent == -1.0f ||
                (b.transparent >= 0.0f && b.transparent < 99.0f);
            if (!visible) continue;
            signature += b.gfx_id * 2654435761u; // commutative -> order-independent
        }
        if (signature != g_skyLastVisibleHash) {
            ++g_skyEpoch;
            if (g_skyEpoch == 0) ++g_skyEpoch;
            g_skyLastVisibleHash = signature;
        }
        out->sky_epoch = g_skyEpoch;
    }
}
