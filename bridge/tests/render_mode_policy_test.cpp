#include "../src/render_mode_policy.h"
#include <assert.h>

static AcRenderModeInputs Hosted()
{
    // A hosted launch: hooks up, tick live, window hidden by policy, nothing forcing RENDER.
    AcRenderModeInputs in = {};
    in.bypass_installed = true;
    in.frame_sleep_tick_live = true;
    in.window_hidden_by_policy = true;
    return in;
}

int main()
{
    // The hosted default is SIM_ONLY.
    assert(AcSelectRenderMode(Hosted()) == AC_RENDER_MODE_SIM_ONLY);

    // Ordinary dev injection into a visible client stays RENDER unless opted in.
    { AcRenderModeInputs in = Hosted(); in.window_hidden_by_policy = false;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER);
      in.dev_opt_in = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_SIM_ONLY); }

    // A re-shown window (host death, dev re-show) returns to RENDER on the next tick.
    { AcRenderModeInputs in = Hosted(); in.window_hidden_by_policy = false;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER); }

    // Every render consumer forces RENDER, whatever the window state.
    { AcRenderModeInputs in = Hosted(); in.original_view_requested = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER); }
    { AcRenderModeInputs in = Hosted(); in.capture_pending = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER); }
    // ADR 0022 producer recovery (Reset / re-hide while hidden) needs EndScene before UE will
    // ever raise the request above; it forces RENDER on due iterations and nothing else.
    { AcRenderModeInputs in = Hosted(); in.legacy_recovery_due = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER);
      in.decal_loaded = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER);
      in.legacy_recovery_due = false;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_WORLD_SKIP); }
    // Decal (#1438): its overlay needs the client's EndScene, so it takes WORLD_SKIP wherever
    // SIM_ONLY would otherwise apply -- and only there. The opt-out keeps today's full RENDER.
    { AcRenderModeInputs in = Hosted(); in.decal_loaded = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_WORLD_SKIP);
      in.decal_full_render = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER);
      in.decal_full_render = false;
      in.window_hidden_by_policy = false;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER);
      in.dev_opt_in = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_WORLD_SKIP);
      in.original_view_requested = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER);
      in.original_view_requested = false; in.capture_pending = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER);
      in.capture_pending = false; in.teardown_pending = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER); }
    // The opt-out changes nothing without Decal.
    { AcRenderModeInputs in = Hosted(); in.decal_full_render = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_SIM_ONLY); }
    { AcRenderModeInputs in = Hosted(); in.teardown_pending = true;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER); }

    // Without the detours or without the tick that carries the mirror, never SIM_ONLY.
    { AcRenderModeInputs in = Hosted(); in.bypass_installed = false;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER); }
    { AcRenderModeInputs in = Hosted(); in.frame_sleep_tick_live = false;
      assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER); }

    // Pacing: sleep the remainder of the period, never past it, never when already late.
    assert(AcSimOnlyPaceSleepMs(0u, 4u) == 4u);
    assert(AcSimOnlyPaceSleepMs(1u, 4u) == 3u);
    assert(AcSimOnlyPaceSleepMs(4u, 4u) == 0u);
    assert(AcSimOnlyPaceSleepMs(400u, 4u) == 0u);
    assert(AcSimOnlyPaceSleepMs(0u, 0u) == 0u);
    assert(AC_SIM_ONLY_TARGET_PERIOD_MS * 100u <= 1000u); // at least 2x the 100 Hz publish

    // #2856: WORLD_SKIP draws the first iteration, then only once the draw period has passed.
    assert(AcWorldSkipDrawDue(false, 0u));
    assert(!AcWorldSkipDrawDue(true, 0u));
    assert(!AcWorldSkipDrawDue(true, AC_WORLD_SKIP_DRAW_PERIOD_MS - 1u));
    assert(AcWorldSkipDrawDue(true, AC_WORLD_SKIP_DRAW_PERIOD_MS));
    assert(AcWorldSkipDrawDue(true, 5000u));
    // The paced loop lands a draw within one iteration of the period: about the 30 Hz capture.
    assert(AC_WORLD_SKIP_DRAW_PERIOD_MS + AC_SIM_ONLY_TARGET_PERIOD_MS <= 34u);
    assert(AC_WORLD_SKIP_DRAW_PERIOD_MS > AC_SIM_ONLY_TARGET_PERIOD_MS);

    // The status bit is distinct from every bit the bridge already publishes.
    assert((AC_STATUS_SIM_ONLY & (1u | 2u | 4u | 8u | 0x10u)) == 0u);
    assert((AC_STATUS_WORLD_SKIP & (1u | 2u | 4u | 8u | 0x10u | AC_STATUS_SIM_ONLY)) == 0u);
    assert((AC_STATUS_GPU_REALTIME & (1u | 2u | 4u | 8u | 0x10u | AC_STATUS_SIM_ONLY | AC_STATUS_WORLD_SKIP)) == 0u);

    // SET_RENDER_POLICY resolves each AcClientRenderPolicy to the two bridge-owned inputs, and
    // those inputs then select the mode the policy name promises (with nothing forcing RENDER).
    { AcRenderPolicyRequest want = {};
      assert(AcResolveRenderPolicy(0u, &want) && !want.dev_opt_in && !want.hide_window);   // VISIBLE_RENDER
      { AcRenderModeInputs in = Hosted(); in.window_hidden_by_policy = want.hide_window; in.dev_opt_in = want.dev_opt_in;
        assert(AcSelectRenderMode(in) == AC_RENDER_MODE_RENDER); }
      assert(AcResolveRenderPolicy(1u, &want) && want.dev_opt_in && !want.hide_window);    // VISIBLE_SIM_ONLY
      { AcRenderModeInputs in = Hosted(); in.window_hidden_by_policy = want.hide_window; in.dev_opt_in = want.dev_opt_in;
        assert(AcSelectRenderMode(in) == AC_RENDER_MODE_SIM_ONLY); }
      assert(AcResolveRenderPolicy(2u, &want) && want.dev_opt_in && want.hide_window);     // HIDDEN_SIM_ONLY
      { AcRenderModeInputs in = Hosted(); in.window_hidden_by_policy = want.hide_window; in.dev_opt_in = want.dev_opt_in;
        assert(AcSelectRenderMode(in) == AC_RENDER_MODE_SIM_ONLY); }
      // Unknown values are rejected without touching the request.
      want.dev_opt_in = true; want.hide_window = true;
      assert(!AcResolveRenderPolicy(3u, &want) && want.dev_opt_in && want.hide_window);
      assert(!AcResolveRenderPolicy(0u, nullptr)); }
    return 0;
}
