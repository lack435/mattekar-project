#!/usr/bin/env python3
"""ADR 0044 client render policy: the names, and the pure logic around them.

Deliberately free of Windows imports. The two callers that own the policy at
runtime -- stack_tools (the launch environment) and editor_stack_control (the
editor toolbar's status) -- both reach the Win32 layer, which cannot even be
imported off Windows, so the offline harness could not cover them there. The
pure parts live here instead, and this is also the single source of the three
policy names that the MCP tool, the launch path, and the toolbar all share.

Names match AcClientRenderPolicy in shared/include/ac_bridge_protocol.h.
"""

# name -> AcClientRenderPolicy value (the mailbox payload for SET_RENDER_POLICY).
RENDER_POLICIES = {
    "visible-render": 0,
    "visible-sim-only": 1,
    "hidden-sim-only": 2,
}

# name -> the environment the injected bridge reads at init (the launch-time form
# of the same policy). window_hide.cpp reads AC_BRIDGE_HIDE, render_bypass.cpp
# reads AC_BRIDGE_SIM_ONLY.
RENDER_POLICY_ENV = {
    "visible-render": {},
    "visible-sim-only": {"AC_BRIDGE_SIM_ONLY": "1"},
    "hidden-sim-only": {"AC_BRIDGE_SIM_ONLY": "1", "AC_BRIDGE_HIDE": "1"},
}

# Every variable a named policy owns. A launch scrubs all of them before applying
# its own, so an ambient value in the launcher's environment cannot leak into a
# launch that asked for something else. AC_HOST_PID is the liveness watch
# (window_hide.cpp re-shows a hidden client if that process exits).
RENDER_POLICY_ENV_KEYS = ("AC_BRIDGE_SIM_ONLY", "AC_BRIDGE_HIDE", "AC_HOST_PID")


def normalize_policy(render_policy):
    """The canonical name for a caller-supplied one, or None if it is not a
    policy. Accepts underscores so hidden_sim_only works as well as the
    hyphenated spelling the tools print."""
    if render_policy is None:
        return None
    key = str(render_policy).strip().lower().replace("_", "-")
    return key if key in RENDER_POLICIES else None


def render_policy_environment(render_policy, requester_pid=None):
    """(env_overrides, error) for one launch. None means "leave the launch
    environment alone"; a named policy REPLACES every render-policy variable."""
    if render_policy is None:
        return None, None
    key = normalize_policy(render_policy)
    if key is None:
        return None, ("render_policy must be one of " + ", ".join(RENDER_POLICY_ENV)
                      + f", got {render_policy!r}")
    env = dict(RENDER_POLICY_ENV[key])
    if "AC_BRIDGE_HIDE" in env and requester_pid:
        env["AC_HOST_PID"] = str(int(requester_pid))
    return env, None


def observed_render_policy(render_mode, window_visible):
    """Fold the two live facts -- the published render mode and whether the game
    window is visible -- back into the policy name the toolbar dropdown shows.
    None when either fact is unknown.

    "hidden-render" is not a selectable policy: it is the transitional state
    where a render consumer (Original View, a capture, the Decal full-render
    opt-out) is forcing render
    on a client whose window is hidden."""
    if render_mode is None or window_visible is None:
        return None
    # world_skip (#1438) is what a sim-only policy resolves to with Decal loaded.
    if render_mode in ("sim_only", "world_skip"):
        return "visible-sim-only" if window_visible else "hidden-sim-only"
    return "visible-render" if window_visible else "hidden-render"
