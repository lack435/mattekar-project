// weather_capture.h -- read the retail client's realized, time-dependent sky.
#pragma once

#include <cmath>
#include <stddef.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"
#include "ac_weather_presentation.h"

// SkyDesc::GetSky writes this 44-byte value into GameSky::sky_obj_pos. The layout
// is live-verified byte-for-byte in re/offsets/weather.md (2026-09-17 raw-word dump
// cross-checked against the dat SkyObjectReplace record) and matches GameSky::UseTime's
// 0x2c stride. NOTE: an earlier revision of this struct mislocated the fields (it put
// tex_velocity at +0x04 and transparent at +0x20); the corrected offsets below put
// pes_id at +0x04, the arc angle at +0x0C, tex_velocity at +0x10/+0x14, and
// transparent at +0x1C. The rain gate keys on gfx_id/properties/transparent by name,
// so it follows the correction automatically.
struct AcClientCelestialPosition {
    uint32_t gfx_id;         // +0x00
    uint32_t pes_id;         // +0x04  PhysicsScript DID on cloud/weather rows, else 0
    float heading;           // +0x08  heading-ish angle (degrees)
    float rotation;          // +0x0C  sky-arc position (degrees); the body's placement
    float tex_velocity_x;    // +0x10
    float tex_velocity_y;    // +0x14
    float reserved_18;       // +0x18  (0 in all observed rows)
    float transparent;       // +0x1C  -1 opaque, [0,99) translucent, 100 hidden
    float luminosity;        // +0x20
    float max_bright;        // +0x24
    uint32_t properties;     // +0x28  weather gate bit 0x4
};
static_assert(sizeof(AcClientCelestialPosition) == 0x2c,
              "retail CelestialPosition ABI drifted");
static_assert(offsetof(AcClientCelestialPosition, transparent) == 0x1c,
              "transparent must sit at client +0x1C");
static_assert(offsetof(AcClientCelestialPosition, rotation) == 0x0c,
              "arc angle must sit at client +0x0C");
static_assert(offsetof(AcClientCelestialPosition, properties) == 0x28,
              "properties must sit at client +0x28");

struct AcClientCelestialArray32 {
    uint32_t data_address;
    uint32_t capacity;
    uint32_t count;
};
static_assert(sizeof(AcClientCelestialArray32) == 0x0c,
              "retail SmartArray ABI drifted");

constexpr uint32_t AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS = 64;

inline bool AcBridge_HasVisibleRetailRain(
    const AcClientCelestialPosition* positions, uint32_t count) {
    if (!positions) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const AcClientCelestialPosition& position = positions[i];
        if ((position.properties & 0x4u) != 0 &&
            AcIsVisibleRetailRain(position.gfx_id, position.transparent)) {
            return true;
        }
    }
    return false;
}

inline bool AcBridge_TryGetActiveRain(
    const AcClientCelestialPosition* positions, uint32_t capacity,
    uint32_t count, bool* out_raining) {
    if (out_raining) *out_raining = false;
    if (count > capacity || count > AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS ||
        (count != 0 && !positions)) {
        return false;
    }
    if (out_raining) {
        *out_raining = AcBridge_HasVisibleRetailRain(positions, count);
    }
    return true;
}

// Reads the retail GameSky array after GameSky::UseTime has realized the current
// frame. False means fail closed to dry/overcast; out_raining is always initialized.
bool AcBridge_GetActiveRain(uintptr_t module_base, bool* out_raining);

// Fill out->bodies/body_count/flags from the realized sky array, keeping only the
// non-weather celestial bodies (a GfxObj, no PhysicsScript, weather bit clear): the
// sun, the two moons, and the star backdrop. Fails closed (returns false, leaves the
// caller's zero snapshot) on a torn/oversized array or a null buffer with a nonzero
// count. Does NOT set sky_epoch -- the caller owns that (it must persist across frames).
// out must be zero-initialized by the caller.
inline bool AcBridge_FillCelestialBodies(
    const AcClientCelestialPosition* positions, uint32_t capacity,
    uint32_t count, AcSky* out) {
    if (!out) return false;
    if (count > capacity || count > AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS ||
        (count != 0 && !positions)) {
        return false;
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < count && n < AC_BRIDGE_MAX_CELESTIAL_BODIES; ++i) {
        const AcClientCelestialPosition& p = positions[i];
        // Non-weather celestial: has a GfxObj, no PhysicsScript, weather bit clear.
        if (p.gfx_id == 0 || p.pes_id != 0 || (p.properties & 0x4u) != 0) continue;
        // Fail closed on non-finite placement/visibility rather than publish garbage.
        if (!std::isfinite(p.heading) || !std::isfinite(p.rotation) ||
            !std::isfinite(p.transparent)) {
            continue;
        }
        AcCelestialBody& b = out->bodies[n++];
        b.gfx_id = p.gfx_id;
        b.heading = p.heading;
        b.arc_angle = p.rotation;
        b.transparent = p.transparent;
    }
    out->body_count = n;
    out->flags = AC_SKY_VALID;
    return true;
}

// Publish the client day fraction (v103, issue #1832) when it is a finite value in
// [0, 1); anything else leaves day_fraction 0 and the flag clear.
inline void AcBridge_SetSkyDayFraction(AcSky* out, float day_fraction) {
    if (!out) return;
    if (std::isfinite(day_fraction) && day_fraction >= 0.0f && day_fraction < 1.0f) {
        out->day_fraction = day_fraction;
        out->flags |= AC_SKY_DAY_FRACTION_VALID;
    } else {
        out->day_fraction = 0.0f;
        out->flags &= ~static_cast<uint32_t>(AC_SKY_DAY_FRACTION_VALID);
    }
}

// Reads the retail GameSky array after GameSky::UseTime has realized the current
// frame and fills the non-weather celestial cast. False means fail closed to an
// empty (zero) sky snapshot; *out is always initialized. sky_epoch is left 0 here --
// the frame producer stamps it from the visible-set change across frames.
bool AcBridge_CaptureSky(uintptr_t module_base, AcSky* out, AcOriginalViewSky& background,
    AcOriginalViewSkyParticleFrame& particles);
