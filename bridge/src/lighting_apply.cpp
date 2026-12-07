// lighting_apply.cpp -- drive the client's world lighting from the UE developer menu
// (AcDebugControl in shared memory). Long-term replacement for the Frida stopgap
// re/tools/frida/ac_lighting_drive.py.
//
// Mechanism (the SetMotion pattern -- call the client's own function, verified live
// 2026-07-02 via Frida prototype): LScape::SetDayLight (RVA 0x105F30) is the entry
// point LScape::UseTime calls at day-group boundaries. Given (level, ambient_color,
// sun_dir, sun_color) it does EVERYTHING the pipeline needs:
//   * writes the inline LightParms global (sun dir/color),
//   * clears LightParms.m_bSunlightValid -- which is a RECOMPOSE request, not a
//     validity flag: the renderer rebuilds the composed m_Sunlight D3D light (the
//     one objects/buildings are actually lit by) when it sees 0,
//   * routes ambient through SmartBox::SetWorldAmbientLight (the client rewrites
//     LightParms.ambient from SmartBox every frame, so this is the real lever),
//   * relights every loaded landblock (terrain vertex colors).
// Writing the raw LightParms floats (the previous approach, and what the Frida
// stopgap did) changes NOTHING on screen: the renderer consumes the composed
// state, and setting m_bSunlightValid=1 actively suppressed the recompose.
//
// Because SetDayLight relights all landblocks it is NOT a per-frame call: we call
// it only when the override values change (or the client's own day-group tick
// overwrites ours), rate-limited to MIN_APPLY_MS.
//
// Restore (disable / stale heartbeat / teardown): zero the LScape day-group
// timers (next-update times, RVA 0x442798 / 0x4427A0) -- the next LScape::UseTime
// tick immediately re-queries the region's REAL lighting and reapplies it. The
// client restores itself; no snapshot to keep consistent.
//
// Like input_apply.cpp: POD-only locals, every game-memory access under __try,
// stale-heartbeat safety so a dead UE can't leave synthetic lighting stuck on.
// Runs on the render thread (EndScene hook), same thread as the client's own
// UseTime-driven calls.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <float.h>
#include <math.h>
#include "lighting_apply.h"

namespace {
    // Prologue-trust: SetDayLight was exercised live via NativeFunction before this
    // port (re/offsets/client-functions.md). Anchors match object_walk_environment.cpp.
    const uint32_t SETDAYLIGHT_RVA   = 0x105F30; // LScape::SetDayLight (thiscall)
    // Day-light "interpolation mode" flag (LScape::SetDay @ 0x105D40 sets it from its
    // arg). SetDayLight branches on it: NONZERO => IGNORE the passed sun_dir and
    // re-apply the staged/interpolated sun; ZERO => immediate-apply, writing our
    // sun_dir/color/ambient into LightParms and relighting all landblocks. Normal
    // gameplay leaves it 1, so without forcing it to 0 our SetDayLight call was a
    // silent no-op (live-verified 2026-07-05: flag=1 -> LightParms unchanged though
    // valid cleared; flag=0 -> our sun/color/ambient applied). This was THE override
    // bug. We restore it to 1 on teardown so the client resumes smooth interpolation.
    const uint32_t DAYLIGHT_MODE_RVA = 0x4427a8;
    const uint32_t SMARTBOX_RVA      = 0x43da58; // SmartBox* global
    const uint32_t COBJECTMAINT_RVA  = 0x442adc; // validation anchor
    const uint32_t PLAYER_OBJECT_RVA = 0x444d68; // validation anchor
    const uint32_t SB_OBJMAINT = 172, SB_PLAYER = 248, SB_LSCAPE = 176;
    const uint32_t WORLD_LIGHTS_RVA  = 0x4682B0; // inline LightParms (drift check)
    const uint32_t LP_SUN_DIR = 24;
    // LScape day-group state: next-update times (doubles vs Timer::cur_time) that
    // UseTime re-arms each tick; zeroing both forces an immediate real re-apply.
    const uint32_t NEXT_UPDATE_RVA = 0x442798;
    const uint32_t NEXT_LIGHT_RVA  = 0x4427a0;
    // SetWorldAmbientLight receives |sun_dir| * K_SUNLEN + level; K lives in
    // .rdata (VA 0x79a1e8, live-read 0.2). Read at runtime, used to back-compute
    // `level` so the resulting flat ambient matches the menu's ambient RGB.
    const uint32_t K_SUNLEN_RVA = 0x39a1e8;

    typedef void(__thiscall* SetDayLightFn)(void* lscape, float level,
                                            uint32_t amb_color, float* sun_dir,
                                            uint32_t sun_color);

    uint32_t g_lastSeq = 0;
    DWORD    g_lastSeqTick = 0;
    bool     g_overrideOn = false;   // we have applied an override (restore owed)
    float    g_applied[9] = { 0 };   // dir, sun rgb, amb rgb we last passed
    DWORD    g_lastApplyTick = 0;
    const DWORD STALE_MS = 500;      // UE must heartbeat (bump seq) faster than this
    const DWORD MIN_APPLY_MS = 250;  // SetDayLight relights all landblocks -- rate-limit

    uintptr_t ModBase() { return reinterpret_cast<uintptr_t>(AcClientModule()); }

    bool IsFinite3(const AcVec3& v) {
        return _finite(v.x) && _finite(v.y) && _finite(v.z);
    }

    // Clamp a 0..1 float to a color byte (NaN-safe; same as object_walk_environment.cpp).
    uint32_t ColorByte(float v) {
        if (!(v > 0.0f)) return 0;
        if (v >= 1.0f) return 255;
        return (uint32_t)(v * 255.0f + 0.5f);
    }
    uint32_t PackArgb(float r, float g, float b) {
        return 0xFF000000u | (ColorByte(r) << 16) | (ColorByte(g) << 8) | ColorByte(b);
    }

    // The validated LScape instance (or null). POD-only; caller guards faults.
    void* GetLScape(uintptr_t base) {
        uintptr_t sb = *reinterpret_cast<uintptr_t*>(base + SMARTBOX_RVA);
        if (!sb) return nullptr;
        // Same aliasing anchors GatherCamera/GatherLighting use: this really is
        // the SmartBox, fields where we think they are.
        if (*reinterpret_cast<uint32_t*>(sb + SB_OBJMAINT) !=
            *reinterpret_cast<uint32_t*>(base + COBJECTMAINT_RVA)) return nullptr;
        if (*reinterpret_cast<uint32_t*>(sb + SB_PLAYER) !=
            *reinterpret_cast<uint32_t*>(base + PLAYER_OBJECT_RVA)) return nullptr;
        return *reinterpret_cast<void**>(sb + SB_LSCAPE);
    }

    // One guarded SetDayLight call. Returns false on fault / no instance.
    bool CallSetDayLight(uintptr_t base, const AcVec3& dir, const AcVec3& sun,
                         const AcVec3& amb) {
        __try {
            void* ls = GetLScape(base);
            if (!ls) return false;
            // SetDayLight computes flat ambient = amb_color_rgb * (|dir| * k + level).
            // Split the menu's ambient RGB into (chroma color, level) and subtract
            // the |dir|*k term so the result matches the sliders.
            float maxA = amb.x;
            if (amb.y > maxA) maxA = amb.y;
            if (amb.z > maxA) maxA = amb.z;
            uint32_t ambColor;
            if (maxA > 1e-4f) ambColor = PackArgb(amb.x / maxA, amb.y / maxA, amb.z / maxA);
            else { ambColor = 0xFFFFFFFFu; maxA = 0.0f; }
            float k = *reinterpret_cast<float*>(base + K_SUNLEN_RVA);
            if (!(k > 0.0f && k < 10.0f)) k = 0.2f; // sanity vs a layout drift on some
                                                    // other build (live value is 0.2)
            float len = sqrtf(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
            float level = maxA - len * k;
            if (level < 0.0f) level = 0.0f; // when |dir|*k exceeds maxA the resulting
                                            // ambient lands BRIGHTER than the sliders
                                            // asked (floor is |dir|*k) -- a client-side
                                            // coupling the menu cannot remove

            float d[3] = { dir.x, dir.y, dir.z };
            // Force immediate-apply mode (see DAYLIGHT_MODE_RVA): otherwise the setter
            // ignores our sun_dir and re-applies the client's own interpolated sun.
            *reinterpret_cast<volatile uint8_t*>(base + DAYLIGHT_MODE_RVA) = 0;
            SetDayLightFn fn = reinterpret_cast<SetDayLightFn>(base + SETDAYLIGHT_RVA);
            fn(ls, level, ambColor, d, PackArgb(sun.x, sun.y, sun.z));
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    // Did the client's own day-group tick overwrite our sun direction?
    bool LightParmsDrifted(uintptr_t base) {
        __try {
            const float* lp = reinterpret_cast<const float*>(base + WORLD_LIGHTS_RVA + LP_SUN_DIR);
            float dx = lp[0] - g_applied[0], dy = lp[1] - g_applied[1], dz = lp[2] - g_applied[2];
            return dx * dx + dy * dy + dz * dz > 1e-6f;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
}

void AcBridge_RestoreLighting() {
    if (!g_overrideOn) return;
    uintptr_t base = ModBase();
    if (!base) return; // can't restore now: keep the state so a later call retries
    __try {
        // Only hand control back when the world is actually up (same anchors the
        // apply path validates): mid-teleport/logout the LScape landblock set is
        // being torn down and forcing an immediate re-apply against it is exactly
        // the kind of half-loaded call we must not make. Keeping g_overrideOn set
        // retries next frame; if the character never comes back, the client's own
        // next real day-group boundary re-applies true lighting anyway.
        if (!GetLScape(base)) return;
        // Force the next LScape::UseTime tick (runs every frame the world is
        // loaded; the zeroed "next update at" times make it act immediately) to
        // re-apply the region's real lighting. Both doubles are 8-aligned
        // (RVA 0x442798 / 0x4427A0), so each is one atomic 8-byte store on x86 --
        // UseTime on the client thread can never see a torn time.
        *reinterpret_cast<double*>(base + NEXT_UPDATE_RVA) = 0.0;
        *reinterpret_cast<double*>(base + NEXT_LIGHT_RVA)  = 0.0;
        // Restore smooth-interpolation mode (we forced it to 0 to apply the override);
        // with the timers zeroed above, the next UseTime tick re-interpolates the
        // region's real lighting normally.
        *reinterpret_cast<volatile uint8_t*>(base + DAYLIGHT_MODE_RVA) = 1;
        g_overrideOn = false;
    } __except (EXCEPTION_EXECUTE_HANDLER) { }
}

void AcBridge_ApplyLighting(AcBridgeShared* shared) {
    if (!shared) return;
    uintptr_t base = ModBase();
    if (!base) return;

    // Heartbeat: same policy as input -- if UE stops writing, drop the override.
    DWORD now = GetTickCount();
    uint32_t seq = shared->debug.seq;
    if (seq != g_lastSeq) { g_lastSeq = seq; g_lastSeqTick = now; }
    bool enabled = (shared->debug.flags & AC_DBG_LIGHT_OVERRIDE) != 0;
    bool stale = (now - g_lastSeqTick) > STALE_MS;

    if (!enabled || stale) { AcBridge_RestoreLighting(); return; }

    // Sanitize: a non-finite or zero-length sun direction would blow up the
    // client's lighting math (its length IS the intensity factor). Hold the
    // previous state this frame; the UE menu clamps these anyway.
    AcVec3 dir = shared->debug.sun_direction;
    AcVec3 sun = shared->debug.sun_color;
    AcVec3 amb = shared->debug.ambient_color;
    if (!IsFinite3(dir) || !IsFinite3(sun) || !IsFinite3(amb)) return;
    if (dir.x * dir.x + dir.y * dir.y + dir.z * dir.z < 1e-9f) return;

    // SetDayLight relights every loaded landblock -- call it only when needed:
    // on the enable edge, when the menu values moved, or when the client's own
    // day-group tick overwrote ours. Never more often than MIN_APPLY_MS.
    float vals[9] = { dir.x, dir.y, dir.z, sun.x, sun.y, sun.z, amb.x, amb.y, amb.z };
    bool changed = !g_overrideOn;
    for (int i = 0; i < 9 && !changed; ++i) {
        float d = vals[i] - g_applied[i];
        if (d > 1e-4f || d < -1e-4f) changed = true;
    }
    if (!changed && !LightParmsDrifted(base)) return;
    if (g_overrideOn && (now - g_lastApplyTick) < MIN_APPLY_MS) return;

    if (CallSetDayLight(base, dir, sun, amb)) {
        for (int i = 0; i < 9; ++i) g_applied[i] = vals[i];
        g_lastApplyTick = now;
        g_overrideOn = true;
    }
}
