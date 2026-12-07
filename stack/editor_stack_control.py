#!/usr/bin/env python3
"""Small JSON CLI used by the Unreal editor stack toolbar.

The editor deliberately delegates to stack_tools so its buttons use the same
build, login, injection, and graceful-close paths as the ac-bridge MCP server.
"""
import argparse
import json
import sys

import credential_store
import stack_tools
from render_policy import observed_render_policy


def _single_client_pid():
    pids = stack_tools.client_pids()
    if not pids:
        return None, {"ok": False, "error": "acclient.exe is not running"}
    if len(pids) != 1:
        return None, {"ok": False, "error":
                      f"{len(pids)} acclient.exe processes are running ({pids}); "
                      "refusing to guess which one to control"}
    return pids[0], None


def _game_window_visible(pid):
    """True/False for the single client's game window, None when unknown (no
    window yet, or the enumeration failed). Hidden-by-policy is the normal hosted
    state, so this is presentation only -- never a liveness signal."""
    try:
        hwnd = stack_tools._game_window(stack_tools._pid_windows(pid))
    except OSError:
        return None
    if hwnd is None:
        return None
    return bool(stack_tools._user32.IsWindowVisible(hwnd))


def status():
    server = credential_store.default_server()
    host = server.split(":")[0]
    try:
        pids = stack_tools.client_pids()
        bridge_pids = stack_tools.loaded_module_pids("acbridge.dll", pids)
        decal_pids = stack_tools.loaded_module_pids("Inject.dll", pids)
        process_error = None
    except OSError as exc:
        pids = []
        bridge_pids = []
        decal_pids = []
        process_error = str(exc)
    try:
        shmem = stack_tools._shmem_status()
    except Exception as exc:
        shmem = {"connected": False, "error": str(exc)}
    render_mode = shmem.get("client_render_mode") if shmem.get("connected") else None
    window_visible = _game_window_visible(pids[0]) if len(pids) == 1 else None
    try:
        ace_reachable = stack_tools._ping(host, timeout_ms=500)
        ping_error = None
    except Exception as exc:
        ace_reachable = None
        ping_error = str(exc)
    return {
        "ok": process_error is None,
        "ace_server": server,
        "ace_reachable": ace_reachable,
        "ping_error": ping_error,
        "client_running": bool(pids),
        "client_pids": pids,
        "multiple_clients": len(pids) > 1,
        "bridge_injected": bool(bridge_pids),
        "bridge_injected_pids": bridge_pids,
        "decal_injected": bool(decal_pids),
        "decal_injected_pids": decal_pids,
        "bridge_connected": bool(shmem.get("connected")),
        "in_world": bool(shmem.get("connected") and shmem.get("in_world")),
        # ADR 0044: what the live client is actually doing, for the toolbar dropdown.
        "render_mode": render_mode,
        "window_visible": window_visible,
        "render_policy": observed_render_policy(render_mode, window_visible),
        "protocol_version": shmem.get("protocol_version"),
        "process_error": process_error,
        "shmem_error": shmem.get("error"),
    }


def inject():
    pid, error = _single_client_pid()
    if error:
        return error
    if stack_tools.loaded_module_pids("acbridge.dll", [pid]):
        return {"ok": True, "note": f"acbridge.dll is already injected in pid {pid}"}
    rc, output = stack_tools._run(
        [sys.executable, stack_tools.INJECT, "--pid", str(pid)],
        stack_tools.STEP_TIMEOUT)
    loaded = stack_tools.loaded_module_pids("acbridge.dll", [pid])
    return {"ok": rc == 0 and bool(loaded), "returncode": rc,
            "output_tail": output, "pid": pid, "bridge_injected": bool(loaded)}


def eject():
    pid, error = _single_client_pid()
    if error:
        return error
    if not stack_tools.loaded_module_pids("acbridge.dll", [pid]):
        return {"ok": True, "note": f"acbridge.dll is already ejected from pid {pid}"}
    rc, output = stack_tools._run(
        [sys.executable, stack_tools.EJECT, "--pid", str(pid)],
        stack_tools.STEP_TIMEOUT)
    loaded = stack_tools.loaded_module_pids("acbridge.dll", [pid])
    return {"ok": rc == 0 and not loaded, "returncode": rc,
            "output_tail": output, "pid": pid, "bridge_injected": bool(loaded)}


def render_policy(policy, requester_pid):
    """Flip the live client's ADR 0044 render policy through the action mailbox
    (the same path the set_client_render_policy MCP tool uses)."""
    pid, error = _single_client_pid()
    if error:
        return error
    if not stack_tools.loaded_module_pids("acbridge.dll", [pid]):
        return {"ok": False, "error": f"acbridge.dll is not injected in pid {pid}; "
                                      "inject the bridge first"}
    import ac_actions
    result = ac_actions.set_client_render_policy_logic(policy, requester_pid)
    result["pid"] = pid
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=("status", "build", "inject", "eject",
                                             "start", "close", "render-policy"))
    parser.add_argument("--decal", action="store_true")
    parser.add_argument("--render-policy", default=None,
                        help="ADR 0044 policy: visible-render, visible-sim-only, "
                             "hidden-sim-only (start: for the launch; render-policy: "
                             "for the live client)")
    parser.add_argument("--requester-pid", type=int, default=None,
                        help="the editor's pid, watched so a hidden client is re-shown "
                             "if the editor exits")
    args = parser.parse_args()

    try:
        if args.command == "status":
            result = status()
        elif args.command == "build":
            result = stack_tools.build_bridge_logic()
        elif args.command == "inject":
            result = inject()
        elif args.command == "eject":
            result = eject()
        elif args.command == "start":
            # Bring the client in-world (currently-selected character). Entry now
            # goes through the bridge pre-world mailbox (native SelectCharacter +
            # EnterGame), which requires the bridge injected -- the character-list
            # mouse path was removed -- so this can no longer start bridge-less.
            # The separate "inject" toolbar action remains for re-injection after
            # an eject/rebuild. Decal must still be chosen at process creation.
            result = stack_tools.launch_client_logic(
                decal=args.decal, bridge=True,
                render_policy=args.render_policy, requester_pid=args.requester_pid)
        elif args.command == "render-policy":
            if not args.render_policy:
                result = {"ok": False, "error": "render-policy needs --render-policy <name>"}
            else:
                result = render_policy(args.render_policy, args.requester_pid)
        else:
            result = stack_tools.restart_client_logic(
                confirm=True, relaunch=False, force_windowless=False)
    except Exception as exc:
        result = {"ok": False, "error": f"{type(exc).__name__}: {exc}"}

    print(json.dumps(result, separators=(",", ":")))
    return 0 if result.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main())
