// render_mode_policy.h -- ADR 0044: which client render mode applies this iteration.
//
// Pure functions of their inputs (no Win32, no client memory) so the policy is unit-testable
// in bridge/tests. The bridge assembles the inputs once per DoFrameSleep tick and applies the
// answer before the client's next SceneTool::StartFrame.
#pragma once

#include <stdint.h>

enum AcRenderMode {
    AC_RENDER_MODE_RENDER     = 0, // today's behavior: the client renders its own scene
    AC_RENDER_MODE_SIM_ONLY   = 1, // the render span is skipped; no D3D9 scene work at all
    // #1438: the world traversal (SmartBox::Draw) is skipped but SceneTool::StartFrame and
    // EndFrame still run, so the client's own EndScene happens: Decal draws its overlay inside
    // it and the ADR 0008 capture reads it back. #2856: only on iterations where the overlay
    // capture is due (AcWorldSkipDrawDue); the rest run like SIM_ONLY.
    AC_RENDER_MODE_WORLD_SKIP = 2
};

struct AcRenderModeInputs {
    // The bypass detours are installed and the FrameSleep tick (the publish owner in SIM_ONLY)
    // is live. Without both there is nothing that could carry the mirror while EndScene is gone.
    bool bypass_installed;
    bool frame_sleep_tick_live;
    // ADR 0006: the client window is ACTUALLY invisible and hidden by bridge policy. A host-death
    // safety re-show or a dev re-show clears this and the client renders again next tick.
    bool window_hidden_by_policy;
    // AC_BRIDGE_SIM_ONLY=1 for a visible dev client (the window shows a frozen last frame).
    bool dev_opt_in;
    // ADR 0022 Original View: the RAW control request (consumer ready + requested), not the
    // prewarm-gated admission predicate, which can never prime itself without EndScene.
    bool original_view_requested;
    // ADR 0022 producer recovery: a consumer is attached, the producer is RESETTING or still
    // PREWARMING, and its next capture attempt is due. UE admits no request before the producer
    // is ready, so without this a hidden client could never become ready after a device Reset.
    // True only on due iterations: ~16 rendered frames per recovery, then SIM_ONLY again.
    bool legacy_recovery_due;
    // ADR 0043 CAPTURE_FRAME is pending in the action mailbox; only a RENDER EndScene can
    // dispatch it (it needs the live device and a backbuffer).
    bool capture_pending;
    // ADR 0008: Decal (Inject.dll) is loaded; its plugins can only draw inside EndScene.
    bool decal_loaded;
    // #1438 opt-out: with Decal loaded, keep today's full RENDER where the policy would pick
    // WORLD_SKIP (AC_BRIDGE_DECAL_FULL_RENDER=1, or the exported setter). Measured 2026-09-17
    // against the packaged game at 16 fps: RENDER runs the client at 2-3 iterations/s,
    // WORLD_SKIP (then drawing every iteration, before #2856) at 106-120/s with the overlay
    // still captured.
    bool decal_full_render;
    // The unload path is running: it needs EndScene ticking for its rendezvous.
    bool teardown_pending;
};

inline AcRenderMode AcSelectRenderMode(const AcRenderModeInputs& in) {
    if (!in.bypass_installed || !in.frame_sleep_tick_live) return AC_RENDER_MODE_RENDER;
    if (in.teardown_pending || in.original_view_requested || in.capture_pending ||
        in.legacy_recovery_due)
        return AC_RENDER_MODE_RENDER;
    if (!in.window_hidden_by_policy && !in.dev_opt_in) return AC_RENDER_MODE_RENDER;
    // Decal can only draw inside the client's EndScene, so SIM_ONLY (no EndScene at all)
    // would silently drop every plugin overlay. WORLD_SKIP keeps EndScene and drops the world.
    if (in.decal_loaded) return in.decal_full_render ? AC_RENDER_MODE_RENDER : AC_RENDER_MODE_WORLD_SKIP;
    return AC_RENDER_MODE_SIM_ONLY;
}

// A consumer-requested AcClientRenderPolicy (protocol: SET_RENDER_POLICY, or the launch
// environment) resolved to the two inputs the bridge owns. Pure, so the mapping is testable;
// the caller applies `dev_opt_in` to the render bypass and `hide_window` to the window hide.
struct AcRenderPolicyRequest {
    bool dev_opt_in;
    bool hide_window;
};

// False for an unknown policy value (the request is rejected, nothing is applied).
inline bool AcResolveRenderPolicy(uint32_t policy, AcRenderPolicyRequest* out) {
    if (!out) return false;
    switch (policy) {
    case 0u: out->dev_opt_in = false; out->hide_window = false; return true; // VISIBLE_RENDER
    case 1u: out->dev_opt_in = true;  out->hide_window = false; return true; // VISIBLE_SIM_ONLY
    case 2u: out->dev_opt_in = true;  out->hide_window = true;  return true; // HIDDEN_SIM_ONLY
    default: return false;
    }
}

// Loop pacing in SIM_ONLY and WORLD_SKIP. With the render span (or the world) gone, DoFrameSleep (patched to Sleep(0) by
// fps_unthrottle) lets the loop spin past 1000 Hz. Pace to `target_period_ms` per iteration:
// the ms to sleep given how long the iteration already took. Never sleeps when the iteration
// was already at or past the target, and never more than the target (a stalled clock cannot
// park the client).
inline uint32_t AcSimOnlyPaceSleepMs(uint32_t elapsed_since_last_ms, uint32_t target_period_ms) {
    if (target_period_ms == 0u) return 0u;
    if (elapsed_since_last_ms >= target_period_ms) return 0u;
    return target_period_ms - elapsed_since_last_ms;
}

// ~250 iterations per second: well above the 100 Hz publish, far below the unpaced spin.
const uint32_t AC_SIM_ONLY_TARGET_PERIOD_MS = 4u;

// #2856: WORLD_SKIP draws its near-empty frame only at the Decal overlay's full capture rate.
// The other paced iterations skip StartFrame like SIM_ONLY, so the client submits ~30 EndScenes
// a second instead of ~250 at the REALTIME GPU class, each of which preempted the mirror. The
// draws themselves cost the mirror little; which of them are read back is
// overlay_capture_policy.h's call.
// 30 ms rather than 33: the 4 ms loop then lands each draw at 30-34 ms, about 30 Hz.
const uint32_t AC_WORLD_SKIP_DRAW_PERIOD_MS = 30u;

// Whether a WORLD_SKIP iteration draws. `has_drawn` is false until the client has started a
// frame since load; the first iteration then draws at once.
inline bool AcWorldSkipDrawDue(bool has_drawn, uint32_t elapsed_since_draw_ms) {
    return !has_drawn || elapsed_since_draw_ms >= AC_WORLD_SKIP_DRAW_PERIOD_MS;
}

// control.status bits published while SIM_ONLY / WORLD_SKIP is applied (bits 1/2/4/8/0x10 are
// taken by mapped / installed / failed / firing / fail-safe-release).
const uint32_t AC_STATUS_SIM_ONLY   = 0x20u;
const uint32_t AC_STATUS_WORLD_SKIP = 0x40u;
// #1438: the process runs at the REALTIME GPU scheduling class (gpu_priority.h).
const uint32_t AC_STATUS_GPU_REALTIME = 0x80u;
