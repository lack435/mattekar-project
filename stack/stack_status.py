#!/usr/bin/env python3
"""Status/preflight and account diagnostics for the AC bridge MCP server.

Split out of stack_tools.py: the secret-free account views (list/select), the
shmem status/settle polling, per-pid client health (window state + CPU delta +
bridge frame progress), and the one-call preflight. All read-only diagnostics --
no lifecycle mutation, so unlike the launch/rebuild cluster nothing here is patched
through the stack_tools module object. The OS-level dependencies (process
enumeration, window state, ping, the shared paths/timeouts) are imported downhill
from stack_process; the facade re-imports these names so stack_tools.<name> callers
and the tools registered in ac_mcp_server keep resolving unchanged.
"""
import os
import sys
import time

_STACK_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _STACK_TOOLS_DIR not in sys.path:
    sys.path.insert(0, _STACK_TOOLS_DIR)

import bridge_diag
import credential_store
from stack_process import (
    PROC, WINDOW_CLASS,
    client_pids, describe_dialogs, is_acknowledgement, window_state, _proc_cpu_seconds, _ping,
)


# ---- credentials: secrets in the OS vault, nothing secret on disk (ADR 0019) ----
# launch_client needs AC_ACCOUNT / AC_PASSWORD / AC_CHAR. They are resolved by
# stack/credential_store.py: the environment first (CI and one-off shells), then the
# active profile, whose password lives in the Windows Credential Manager and whose
# non-secret fields live in ~/.mattekar/accounts.json.
#
# There is deliberately no set_credentials tool any more. An MCP tool argument IS
# conversation content, so the old one put the password into every transcript that
# provisioned a machine -- a worse exposure than the file it was protecting. Adding a
# profile is now a terminal action (`py tools/ac_credentials.py add <profile>`) that
# prompts with getpass, so the secret reaches neither a transcript nor an argv.
def list_accounts_logic():
    """Secret-free view of the configured profiles, for MCP callers."""
    try:
        return {"ok": True, **credential_store.list_profiles()}
    except credential_store.CredentialError as exc:
        return {"ok": False, "error": str(exc)}


def select_account_logic(profile):
    """Make a profile active for this checkout's bridge instance. Refuses while a live
    client holds this instance's client slot, so two agents here cannot boot each
    other's character out of the world."""
    try:
        held = credential_store.client_lease_holder()
        if held and held.get("profile") == profile:
            return {"ok": False, "error":
                    f"profile {profile!r} is already the one in-world (client pid "
                    f"{held.get('client_pid')} on {held.get('host')}) -- nothing to "
                    "switch to", "in_use_by": held}
        if held:
            return {"ok": False, "error":
                    f"the client slot is held by {held.get('profile') or 'another session'} "
                    f"(client pid {held.get('client_pid')}, host {held.get('host')}). "
                    "Switching now would leave launch_client unable to start without "
                    "closing that character; use restart_client(confirm=true) instead.",
                    "in_use_by": held}
        entry = credential_store.select_profile(profile)
    except credential_store.CredentialError as exc:
        return {"ok": False, "error": str(exc)}
    return {"ok": True, "active": profile, "account": entry.get("account"),
            "char": entry.get("char"), "server": entry.get("server")}


# ---- shmem view (reuse the passive readers in ac_readers; imported late so this
# lifecycle module does not map shared memory at import time) ----
def _shmem_status():
    import ac_readers
    return ac_readers.status_logic()


def _shmem_settle(
        timeout=15.0, want_in_world=False,
        want_pre_world=False, want_hook_installed=False):
    """Poll shmem until the bridge publishes (connected, and optionally the
    in-world frame flag). A freshly injected DLL needs a few frames before its
    first buffer flip, so an immediate read races it and reports not-ready.

    want_hook_installed additionally waits for the D3D9 present-hook-installed
    status bit (status & 2). `connected` is only the magic word, which the bridge
    publishes BEFORE it installs the EndScene hook, so it is not proof the hook is
    live (#531): callers that must know EndScene is actually hooked pass this."""
    deadline = time.monotonic() + timeout
    import ac_readers
    shmem = _shmem_status()
    while time.monotonic() < deadline:
        pre_world_ready = False
        if want_pre_world and shmem.get("connected"):
            pre_world = ac_readers.read_pre_world_logic().get(
                "pre_world", {})
            pre_world_ready = (
                pre_world.get("valid") and
                pre_world.get("stable") and
                not pre_world.get("stale") and
                pre_world.get("mode") == "character_list"
            )
            shmem["pre_world_ready"] = bool(pre_world_ready)
            if pre_world:
                shmem["pre_world"] = pre_world
        if (shmem.get("connected") and
                (not want_in_world or shmem.get("in_world")) and
                (not want_pre_world or pre_world_ready) and
                (not want_hook_installed or ((shmem.get("status_bits", 0) or 0) & 2))):
            break
        if shmem.get("reader_mismatch"):
            break  # waiting cannot update this process's imported protocol layout
        time.sleep(0.5)
        shmem = _shmem_status()
    return shmem


# ---- logic functions ----
# Dwell used to CONFIRM a suspected frozen render thread. Matches the default
# bridge/tools/hide_probe.py uses to ask this same question -- a legitimate stall
# (zone load, a portal transition, fps_unthrottle not started yet) can eat a short
# sample, and this warning clears preflight's ready flag, so it must not fire on a
# hiccup. Only paid on the suspicious path.
FROZEN_CONFIRM_DWELL = 1.5


def _with_last_exit(out):
    """Attach how the previous client ended, when the bridge left a record of it.

    Never fails the caller: this is a diagnostic garnish on a status view, and a broken
    or absent log must not turn a working client_status into an error."""
    try:
        summary = bridge_diag.last_exit_summary()
    except Exception as exc:                      # noqa: BLE001 - diagnostics only
        out["last_exit_error"] = str(exc)
        return out
    if summary:
        out["last_exit"] = summary
    return out


def _frames_delta(f0, f1):
    """Frames published between two shmem reads, or None if unknowable.

    Negative -> None, not 0: g_frame is a DLL static that resets on a bridge
    reload while the shmem section SURVIVES, so a reload makes f1 < f0. That is a
    reload, not a freeze, and 'frozen' is the one conclusion it must never yield."""
    if f0 is None or f1 is None:
        return None
    d = f1 - f0
    return None if d < 0 else d


def _window_warnings(pid, win):
    """Operator-actionable warnings from ONE pid's window state. Each names the
    action, because the three states need OPPOSITE ones."""
    if win.get("has_window") is None:
        return [f"pid {pid}: could not enumerate windows ({win.get('window_probe_error')})"
                " -- client state UNKNOWN; do NOT force-exit on this."]
    if win.get("dialogs"):
        # Checked before the game-window states: the window still answers, so nothing
        # else here would say why the frames stopped (#3937).
        choices = [d for d in win["dialogs"] if not is_acknowledgement(d)]
        return [f"pid {pid} is BLOCKED on a native dialog ({describe_dialogs(win['dialogs'])})"
                " -- its frame is stopped until the dialog is answered. "
                + ("It is not an OK box, so answer it yourself (restart_client leaves it); "
                   if choices else
                   "restart_client(confirm=true) answers it and closes the client; ")
                + "do NOT force-exit."]
    if not win["has_window"]:
        return [f"pid {pid} is alive but owns NO top-level window (ZOMBIE) -- there "
                "is no window to WM_CLOSE, so graceful close is impossible; recover "
                "with restart_client(confirm=true, force_windowless=true). Its "
                "server-side session may need to time out before the account frees up."]
    if not win["has_game_window"]:
        return [f"pid {pid} owns {win['window_count']} top-level window(s) but NO "
                f"'{WINDOW_CLASS}' game window -- likely a modal dialog. It still has "
                "a live message pump and session: dismiss the dialog, do NOT force-exit."]
    if win["window_responding"] is False:
        return [f"pid {pid}: game window is HUNG (did not answer a WM_NULL within 1s) -- "
                "client likely frozen"]
    return []


def client_status_logic(cpu_sample_s=0.5):
    """_client_status_logic, plus which bridge instance this checkout is and the clients other
    checkouts on the machine own (#4718), which every other field leaves out."""
    out = _client_status_logic(cpu_sample_s)
    try:
        import checkout_settings
        from stack_process import other_instance_client_pids
        out["bridge_instance"] = checkout_settings.bridge_instance()
        others = sorted(other_instance_client_pids())
        if others:
            out["other_instance_clients"] = others
    except (OSError, ValueError) as exc:
        out["bridge_instance_error"] = str(exc)
    return out


def _client_status_logic(cpu_sample_s=0.5):
    """Client process health: window state and CPU delta for EVERY acclient, plus
    bridge frame progress (a frozen render loop shows ~0 CPU delta and a static
    frame_index).

    'alive' means only that a process exists. A process can be alive, own a
    window, and pump messages while its RENDER thread is dead -- that is the
    zombie this once reported as healthy, because a message-pump check
    (WM_NULL) says nothing about the render loop. frames_delta is the
    signal that actually catches it, sampled over the interval the CPU delta
    already used (free) rather than as a separate probe.

    EVERY pid is inspected, not just pids[0]: toolhelp order is arbitrary, and the
    state this incident produces is precisely two clients (a lingering zombie plus
    a fresh one). Reporting only pids[0] could hide the zombie behind the healthy
    client -- the same false-healthy bug in a new place. Top-level window/cpu
    fields describe pids[0] for back-compat; per-pid detail is in 'clients'."""
    try:
        pids = client_pids()
    except OSError as e:
        return {"alive": None, "pids": None, "error": str(e)}
    if not pids:
        # #1443: "not running" used to be the end of the story, which is exactly why a
        # silent exit cost a manual reproduction attempt. The bridge's durable log
        # outlives the process, so say HOW the last one ended.
        out = {"alive": False, "pids": [], "note": f"{PROC} is not running"}
        return _with_last_exit(out)

    wins = {p: window_state(p) for p in pids}
    c0 = {p: _proc_cpu_seconds(p) for p in pids}
    f0 = _shmem_status().get("frame_index")
    time.sleep(max(0.0, min(cpu_sample_s, 5.0)))
    c1 = {p: _proc_cpu_seconds(p) for p in pids}
    frames = _frames_delta(f0, _shmem_status().get("frame_index"))

    def cpu_delta(p):
        a, b = c0[p], c1[p]
        return None if a is None or b is None else round(b - a, 4)

    warnings = []
    for p in pids:
        warnings.extend(_window_warnings(p, wins[p]))

    # Suspected freeze -> CONFIRM over a longer dwell before reporting it. A short
    # sample that catches a legitimate stall would otherwise clear preflight's
    # ready flag on a healthy client.
    frames_confirm_s = None
    if frames == 0:
        frames_confirm_s = FROZEN_CONFIRM_DWELL
        g0 = _shmem_status().get("frame_index")
        time.sleep(FROZEN_CONFIRM_DWELL)
        frames = _frames_delta(g0, _shmem_status().get("frame_index"))
        if frames == 0:
            writer = _shmem_status().get("writer_pid")
            warnings.append(
                f"bridge frame_index did not advance in {FROZEN_CONFIRM_DWELL:g}s "
                f"(writer pid {writer}) -- the RENDER thread is FROZEN. The window "
                "may still pump messages and look healthy, so window state alone "
                "will NOT show this.")

    clients = []
    for p in pids:
        entry = {"pid": p, "cpu_delta_s": cpu_delta(p)}
        entry.update(wins[p])
        clients.append(entry)

    pid = pids[0]
    out = {"alive": True, "pids": pids, "pid": pid, "clients": clients,
           "cpu_delta_s": cpu_delta(pid), "cpu_sample_s": cpu_sample_s,
           "frames_delta": frames, "frames_confirm_s": frames_confirm_s,
           "warnings": warnings,
           # Back-compat scalar: the first (most severe) warning, if any.
           "warning": warnings[0] if warnings else None}
    out.update(wins[pid])
    return out


# How a recorded exit reads in preflight's next_steps.
_EXIT_STEP = {
    "clean": "the previous client called ExitProcess ({ago}) -- it CHOSE to exit; "
             "the bridge phase at the time was: {phase}",
    "crash": "the previous client CRASHED ({ago}): {detail}",
    "vanished": "the previous client was terminated from outside ({ago}) -- no exit "
                "path ran at all; the log's last live line is {when}",
    "unloaded": "the last bridge was EJECTED ({ago}), so nothing recorded what the client "
                "did afterwards -- this is not evidence about how it ended",
}


def preflight_logic(server=None):
    """One-call stack preflight: ACE host reachable (ICMP), client process
    state, bridge shmem state (with protocol-version diagnosis). `server` defaults to
    the current active-profile / AC_SERVER endpoint, resolved now."""
    server = server or credential_store.default_server()
    host = server.split(":")[0]
    out = {"server": server}
    try:
        out["ace_reachable_icmp"] = _ping(host)
    except Exception as e:
        out["ace_reachable_icmp"] = None
        out["ping_error"] = str(e)
    status = client_status_logic(cpu_sample_s=0.2)
    out["client"] = status
    out["shmem"] = _shmem_status()
    out["bridge_injected"] = bool(out["shmem"].get("connected"))
    # A client with warnings is NOT ready, however green the rest of the stack
    # looks: a zombie or frozen render thread satisfied every other condition
    # here and still reported ready=true, which is what sent an operator hunting
    # a phantom modal dialog.
    client_warnings = status.get("warnings") or []
    ready = (out["ace_reachable_icmp"] is True and status["alive"]
             and not client_warnings
             and out["bridge_injected"] and out["shmem"].get("in_world"))
    out["ready"] = bool(ready)
    if not ready:
        steps = []
        if out["ace_reachable_icmp"] is not True:
            steps.append(f"ACE host {host} unreachable -- start/check the server")
        if status["alive"] is None:
            steps.append("process enumeration failed -- client state UNKNOWN "
                         "(see client.error); do not assume it is down")
        elif not status["alive"]:
            steps.append("client not running -- launch_client")
            # #1443: name the exit instead of leaving an operator to guess. The
            # orphaned-section warning below says the client is gone; this says how.
            exit_info = status.get("last_exit") or {}
            template = _EXIT_STEP.get(exit_info.get("reason"))
            if template:
                steps.append(template.format(
                    ago=exit_info.get("ago", "unknown"),
                    when=exit_info.get("when", "unknown"),
                    detail=exit_info.get("detail", ""),
                    phase=exit_info.get("phase") or "(none recorded)")
                    + " -- read_exit_report has the full trace")
        elif client_warnings:
            steps.extend(client_warnings)
        elif not out["bridge_injected"]:
            steps.append("bridge shmem absent/mismatched -- rebuild_bridge (or "
                         "launch_client bridge=true if just launched)")
        elif not out["shmem"].get("in_world"):
            steps.append("client running but not in-world -- launch_client handles login")
        out["next_steps"] = steps
    return out
