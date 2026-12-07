#!/usr/bin/env python3
"""Stack-lifecycle facade for the AC bridge MCP server.

Wraps the repo's existing lifecycle scripts (re/tools/frida/ac_login.py,
bridge/tools/inject.py / eject.py, msbuild) as MCP tools so an agent can bring the
client stack up, check its health, and reload the bridge DLL without shelling out.
The scripts stay the single source of truth for HOW each step is done; this module
only orchestrates them and turns results into JSON dicts.

Tools built from these logic functions (registered in ac_mcp_server.py):
  preflight        ACE reachable + client process + shmem/bridge state, one call
  client_status    per-pid window state / cpu-delta / bridge frame progress
  launch_client    ac_login.py wrapper (credentials from env), returns player id
  rebuild_bridge   build injector -> eject -> build bridge -> inject -> verify
  restart_client   guarded graceful WM_CLOSE + relaunch (NEVER task-kill a
                   client that has a window: it keeps the account locked
                   server-side; see _force_kill_windowless for the ONE exception)

Design notes:
- No new dependencies: process enumeration and window probing are ctypes Win32,
  everything else is subprocess over the existing scripts.
- Credentials come from credential_store (ADR 0019): the AC_ACCOUNT/AC_PASSWORD/
  AC_CHAR environment, else the active profile whose password lives in the Windows
  Credential Manager. This module never stores, logs, or accepts them as tool args.
- The OS-level layer, the build/check runners, the cursor-cert runner, and the
  status/preflight/account diagnostics were split into stack_process / stack_build /
  stack_cursor_cert / stack_status; their public and lifecycle-
  used names are re-imported below so stack_tools.<name> callers and tests that
  mock.patch.object(stack_tools, ...) keep resolving unchanged.
"""
import base64
import ctypes
import json
import multiprocessing.connection
import os
import re
import subprocess
import sys
import threading
import time
import uuid
from ctypes import wintypes

import checkout_settings
import credential_store
from preworld_startup import STALL_ERROR_PREFIX

_STACK_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _STACK_TOOLS_DIR not in sys.path:
    sys.path.insert(0, _STACK_TOOLS_DIR)

# Foundational OS/process layer + shared config. Re-imported into this module's
# namespace (not just referenced) so that (a) callers reading stack_tools.<name>
# still resolve, and (b) the lifecycle functions below, which call these by bare
# name, see a mock.patch.object(stack_tools, "<name>", ...) -- the patch rebinds
# this module's global, which is exactly what those functions look up.
from stack_process import (
    HERE, ROOT, AC_LOGIN, INJECT, EJECT, BRIDGE_VCXPROJ, INJECTOR_VCXPROJ,
    BRIDGE_DLL, DECAL_LAUNCH_BROKER, PROC, WINDOW_CLASS, CERT_TOKEN_ENV, SCENE_AMBIENCE_ENV,
    LAUNCH_TIMEOUT, BUILD_TIMEOUT, STEP_TIMEOUT,
    client_pids, describe_dialogs, foreign_claims_without_lease, foreign_clients_without_lease,
    is_acknowledgement, own_instance_claimed,
    loaded_module_pids, process_dialogs,
    window_state,
    _run, _ping, _pid_windows, _same_session, _game_window, _is_input_method_window, _proc_cpu_seconds,
    _proc_creation_time, _pin_process, _kernel32, _user32,
)
from stack_build import (
    _find_msbuild, _build_bridge, compile_contract_logic,
    run_harness_logic, run_checks_logic, verify_lint_logic,
    _step_result, _timeout_error,
)
from stack_cursor_cert import cursor_certify_logic
# ADR 0044 render policy: the names and the pure launch-environment mapping live in
# render_policy (no Windows imports, so the offline harness can cover them).
from render_policy import (
    RENDER_POLICY_ENV, RENDER_POLICY_ENV_KEYS, normalize_policy,
    render_policy_environment,
)
from stack_status import (
    list_accounts_logic, select_account_logic,
    _shmem_status, _shmem_settle, _frames_delta, _window_warnings,
    client_status_logic, preflight_logic, FROZEN_CONFIRM_DWELL,
)
# #1443: the bridge's durable diagnostic log, which outlives the client process.
from bridge_diag import exit_report_logic

# Job queries and broker transport are a leaf; launch policy stays in this facade.
from stack_job_launch import (
    _is_process_in_job, _JOBOBJECT_BASIC_LIMIT_INFORMATION,
    JOB_OBJECT_LIMIT_BREAKAWAY_OK, JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK,
    CREATE_BREAKAWAY_FROM_JOB, CREATE_NO_WINDOW,
    _decal_job_launch_mode, _is_pid_in_job, _probe_job_escape,
    _broker_env_overrides, _start_process_via_wmi,
    _broker_python_executable, _run_outside_job,
)


# Close mechanics are a leaf; restart sequencing stays in this facade.
from stack_client_close import (
    _force_kill_windowless, _answer_client_dialogs, _is_startup_error,
    _close_startup_error, _CLOSE_WAIT_SECONDS, _CLOSE_WAIT_LIMIT_SECONDS,
)


# The lifecycle mutators (launch_client / rebuild_bridge / restart_client) run
# on concurrent MCP worker threads but drive ONE client through multi-step
# subprocess sequences -- two in flight would interleave eject/inject/login.
# Non-blocking acquire: the loser gets an error, not a queued surprise action.
_lifecycle_lock = threading.Lock()


def _exclusive(what, fn):
    if not _lifecycle_lock.acquire(blocking=False):
        return {"ok": False, "error": f"another stack lifecycle operation is "
                f"already in progress -- refusing to run {what} concurrently "
                "(retry when it finishes; check client_status/preflight)"}
    try:
        return fn()
    finally:
        _lifecycle_lock.release()


def _run_client_login(cmd, timeout, cwd=ROOT, env=None, decal=False):
    """Select the ordinary or out-of-job runner for one ac_login invocation."""
    if not decal:
        return _run(cmd, timeout, cwd=cwd, env=env)
    try:
        mode = _decal_job_launch_mode()
    except OSError:
        mode = "broker"
    if mode == "direct":
        return _run(cmd, timeout, cwd=cwd, env=env)
    if mode in ("silent", "breakaway"):
        flags = CREATE_NO_WINDOW
        if mode == "breakaway":
            flags |= CREATE_BREAKAWAY_FROM_JOB
        if _probe_job_escape(flags):
            try:
                return _run(cmd, timeout, cwd=cwd, env=env,
                            creationflags=flags)
            except OSError as exc:
                # Effective/nested job limits can change after the query/probe.
                # ERROR_ACCESS_DENIED is the CreateProcess refusal for a denied
                # breakaway, so no child exists and WMI is safe to attempt. Any
                # other OSError may be from communicate/wait after creation; do
                # not risk starting a second ac_login in that ambiguous state.
                if getattr(exc, "winerror", None) != 5:
                    return None, ("verified job-escape launch failed after process "
                                  "creation may have begun; refusing a duplicate "
                                  f"broker launch: {exc}")
    return _run_outside_job(cmd, timeout, cwd=cwd, env=env)


def launch_client_logic(decal=False, bridge=True, character=None,
                        timeout=LAUNCH_TIMEOUT, cert_token=None,
                        render_policy=None, requester_pid=None, scene_ambience=False):
    return _exclusive("launch_client",
                       lambda: _launch_client(decal, bridge, timeout,
                                              cert_token=cert_token,
                                              character=character,
                                              render_policy=render_policy,
                                              requester_pid=requester_pid,
                                              scene_ambience=scene_ambience))


def launch_preworld_client_logic(
        decal=False, bridge=True, timeout=LAUNCH_TIMEOUT, cert_token=None,
        render_policy=None, requester_pid=None):
    return _exclusive(
        "launch_preworld_client",
        lambda: _launch_client(decal, bridge, timeout, preworld=True,
                               cert_token=cert_token,
                               render_policy=render_policy,
                               requester_pid=requester_pid),
    )


def _launch_client(
        decal=False, bridge=True, timeout=LAUNCH_TIMEOUT, preworld=False,
        cert_token=None, character=None, render_policy=None, requester_pid=None,
        scene_ambience=False):
    """Launch acclient and either stop at the roster or enter a character.

    character (in-world launches only) selects which roster identity to enter
    through the bridge pre-world mailbox: None enters the authoritative
    currently-selected character (the "last selected" default), a name enters
    that exact enter-eligible identity. It is forwarded to ac_login.py's
    --character; the preworld launch ignores it (it stops at the list).
    Credentials are resolved by credential_store (env, then the active profile's
    vault entry) and injected into the child environment -- never passed as tool
    args. Returns the player id parsed from the login output plus the post-launch
    preflight.

    cert_token is the ADR 0024 cursor-certification run token. When set, it is
    placed in the acclient child environment so the injected bridge can open the
    runner-created journal mapping. It is deliberately a launch-time-only input:
    the bridge reads the environment the client process was created with, so a
    client already running can never be made to join certification. Absent it,
    the journal producer is a no-op and writes no ring bytes.

    scene_ambience (#7255) is for stock scene takes: the bridge opens retail's
    ambient gate inside the ambient manager, so the recorder hears the terrain
    ambience the preference gate would otherwise keep from it. Launch-time only,
    like cert_token, and never inherited from this server's environment."""
    # Validate the requested character BEFORE launching, so a bad value never
    # leaves a live client behind. None means "the currently-selected character";
    # an empty/whitespace string is a caller mistake, rejected here rather than
    # silently falling back to the default (which enter_world would reject too).
    if character is not None and not str(character).strip():
        return {"ok": False, "error": "character must be a non-empty name"}
    # Same rule for the render policy: reject a bad name before a client exists.
    policy_env, policy_error = render_policy_environment(render_policy, requester_pid)
    if policy_error:
        return {"ok": False, "error": policy_error}

    try:
        creds, source = credential_store.resolve()
    except credential_store.CredentialError as exc:
        return {"ok": False, "error": str(exc)}

    # Claim THIS BRIDGE INSTANCE'S CLIENT SLOT, not the profile: each instance has
    # one shared section and so one client, and every checkout not configured with
    # its own instance shares instance 0's (#4718). Claiming unconditionally -- even
    # for env-sourced credentials -- is what stops a second agent silently replacing
    # the first agent's character. restart_client(confirm=true) remains the explicit
    # takeover: it closes the client first, which makes that lease stale.
    profile = source.split(":", 1)[1] if source.startswith("profile:") else None
    launch_name = "launch_preworld_client" if preworld else "launch_client"

    # An acclient running that NO lease accounts for is either someone's manual
    # launch or an orphan from a crashed launcher. ac_login.py would close it
    # without asking, and the session behind it is live, so refuse and make the
    # eviction explicit. An unreadable process list is treated as "unknown", not
    # as "nothing running" -- the same rule the rest of this module follows.
    try:
        already = client_pids()
    except OSError as exc:
        return {"ok": False, "error": f"cannot enumerate processes ({exc}) -- "
                "refusing to launch into an UNKNOWN client state"}
    if not already:
        # Nothing is running, so an unbound lease this process left behind -- a
        # failed launch that could not resolve a client pid -- provably does not
        # correspond to a live client. Clear it here, or the server would hold a
        # slot whose token nobody kept and refuse its own launches, including the
        # restart_client that is meant to be the way out. Narrow by construction:
        # only ours, only unbound, and only once the process list says empty.
        credential_store.release_own_unbound_lease()
    if already and credential_store.client_lease_holder() is None:
        return {"ok": False, "error":
                f"{len(already)} {PROC} process(es) running ({already}) that no "
                "session holds. Launching would gracefully close that client and "
                "end its live session. If it is yours, use "
                "restart_client(confirm=true) to replace it deliberately."}

    # resolve() already applied AC_SERVER and the chosen profile's server; anything else
    # is the local default.
    endpoint = creds.get("AC_SERVER") or credential_store.DEFAULT_SERVER
    account = creds.get("AC_ACCOUNT")
    presentation_scopes = {
        "MATTEKAR_ACCOUNT_SCOPE": credential_store.derive_account_presentation_scope(
            endpoint, account),
        # Legacy v1 recovery id only; UE derives writable v2 inventory scope from
        # the opaque account token plus the live authoritative player_object_id.
        "MATTEKAR_INVENTORY_SCOPE": credential_store.derive_inventory_presentation_scope(
            endpoint, account, creds.get("AC_CHAR")),
    }
    # Another checkout's client whose lease does not say which account it uses: the claim's
    # account check cannot see it, and a second login of that account would end its session.
    try:
        unaccounted = foreign_clients_without_lease() + [
            f"instance {n} (claimed, starting)" for n in foreign_claims_without_lease()]
        if own_instance_claimed():
            unaccounted.append(f"this checkout's own instance {checkout_settings.bridge_instance()} "
                               "(claimed by another process, e.g. a MattekarHost game)")
    except OSError as exc:
        return {"ok": False, "error": f"cannot tell which accounts other checkouts' clients use "
                f"({exc}) -- refusing to log in"}
    if unaccounted:
        return {"ok": False, "error":
                f"another bridge instance's client ({unaccounted}) has no client lease on record, "
                "so its account is unknown and logging in could disconnect it. Close it from the "
                "checkout that started it (or the game it belongs to), then launch again.",
                "unaccounted_clients": unaccounted}
    claimed, lease = credential_store.claim_client_lease(
        profile, account=account, what=launch_name,
        presentation_scopes=presentation_scopes)
    if not claimed:
        who = lease or {}
        if who.get("conflict") == "account" and not who.get("account"):
            return {"ok": False, "error":
                    f"another checkout's client (bridge instance {who.get('instance')}, client pid "
                    f"{who.get('client_pid')}) has a lease that does not say which account it "
                    "uses, so logging in could disconnect it. Close it from its own checkout, "
                    "then launch again.", "in_use_by": who}
        if who.get("conflict") == "account":
            return {"ok": False, "error":
                    f"account {who.get('account')!r} is already in-world in another checkout's "
                    f"client (bridge instance {who.get('instance')}, client pid "
                    f"{who.get('client_pid')}). A second login for it would disconnect that "
                    "session server-side; select_account another profile for this checkout"
                    + (" (this login came from AC_ACCOUNT in the environment; a profile this "
                       "checkout selects takes precedence over it)."
                       if source == "environment" and checkout_settings.bridge_instance()
                       else "."),
                    "in_use_by": who}
        return {"ok": False, "error":
                f"the client slot is in use by {who.get('profile') or who.get('account') or 'another session'} "
                f"(launcher pid {who.get('launcher_pid')}, client pid {who.get('client_pid')}, "
                f"host {who.get('host')}). Launching would close that character's client. "
                "Use restart_client(confirm=true) to take it over deliberately.",
                "in_use_by": who}

    # Re-check now that we hold the slot. The snapshot above and the launch below
    # are not atomic, and an externally started client landing in that window
    # would be closed by ac_login. Holding the slot excludes every cooperating
    # launcher, so anything that appears now came from outside our tooling and is
    # not ours to evict.
    try:
        appeared = client_pids()
    except OSError as exc:
        appeared, why = None, str(exc)
    else:
        why = None
    if appeared or appeared is None:
        credential_store.release_client_lease(lease["token"])
        return {"ok": False, "error":
                (f"cannot enumerate processes ({why}) after taking the client slot -- "
                 "refusing to launch into an UNKNOWN client state") if appeared is None
                else (f"{PROC} started outside this tool while the launch was starting "
                      f"({appeared}) -- refusing, because launching now would end that "
                      "session. Use restart_client(confirm=true) to replace it.")}

    cmd = [sys.executable, AC_LOGIN]
    # --no-close is deliberate. ac_login.py closes any running client by default,
    # which is right for a human at a terminal and wrong here: we have already
    # established that the slot is ours and nothing should be running, so a client
    # present at this point is one we must not silently end. restart_client is the
    # path that closes a client, and it does so itself before calling us.
    cmd.append("--no-close")
    # ...and a final gate inside ac_login itself, immediately before it creates the
    # process. Our re-check above is a process spawn earlier, which is a real window
    # on a machine where an agent might launch a client by hand.
    cmd.append("--refuse-if-running")
    if decal:
        cmd.append("--decal")
    if bridge:
        cmd.append("--bridge")
    if preworld:
        cmd.append("--preworld")
    elif character is not None:
        # In-world launch of a specific roster identity. Entry goes through the
        # bridge mailbox (ac_login.py --character), never the retired mouse path.
        cmd += ["--character", character]
    # ac_login.py reads the endpoint from AC_SERVER; pass the one the scopes above used.
    child_env = {**os.environ, **creds, "AC_SERVER": endpoint}
    # The client's bridge opens this checkout's instance, named explicitly even when it came
    # from the checkout setting rather than the environment (#4718); ac_login records the
    # client's pid in our lease as soon as the process exists, with the token.
    child_env["AC_BRIDGE_INSTANCE"] = str(checkout_settings.bridge_instance())
    child_env["MATTEKAR_CLIENT_LEASE_TOKEN"] = lease["token"]
    # Certification is opt-in per launch and never inherited by accident: an
    # ambient AC_CURSOR_CERT_TOKEN in this server's own environment would
    # otherwise silently enable the journal for every client we start.
    child_env.pop(CERT_TOKEN_ENV, None)
    if cert_token:
        child_env[CERT_TOKEN_ENV] = cert_token
    child_env.pop(SCENE_AMBIENCE_ENV, None)
    if scene_ambience:
        child_env[SCENE_AMBIENCE_ENV] = "1"
    # ADR 0044: a named render policy owns every render-policy variable for this
    # launch (acclient inherits ac_login.py's environment, which is this one).
    if policy_env is not None:
        for key in RENDER_POLICY_ENV_KEYS:
            child_env.pop(key, None)
        child_env.update(policy_env)
    elif (child_env.get("AC_BRIDGE_HIDE") == "1" and requester_pid
          and not child_env.get("AC_HOST_PID")):
        # No policy named, but the launcher inherited a hide: the client must still
        # be owned, or nothing re-shows it if this requester exits.
        child_env["AC_HOST_PID"] = str(int(requester_pid))
    rc, out = _run_client_login(cmd, timeout, env=child_env, decal=decal)
    # Defensively scrub the password out of captured output -- ac_login.py should
    # never print it, but a traceback that dumps env would otherwise leak it here.
    pw = creds.get("AC_PASSWORD")
    if pw and out:
        out = out.replace(pw, "***")
    result = {"ok": rc == 0, "returncode": rc, "output_tail": out,
              "cred_source": source}
    if rc != 0:
        error_lines = [line.removeprefix("ERROR: ") for line in out.splitlines()
                       if line.startswith("ERROR: ")]
        if error_lines and (preworld or error_lines[-1].startswith(STALL_ERROR_PREFIX)):
            result["error"] = error_lines[-1]
    if policy_env is not None:
        result["render_policy"] = normalize_policy(render_policy)
    m = re.search(r"IN-WORLD: player (0x[0-9A-Fa-f]+)", out)
    if m:
        result["player_id"] = m.group(1)
    m = re.search(r"PRE-WORLD: client pid (\d+)", out)
    if m:
        result["pid"] = int(m.group(1))
        result["pre_world"] = True
    # acinject prints "injected:" on a fresh load and "already loaded:" when the
    # DLL was in the process already (a re-login) -- both mean the bridge is up.
    m = re.search(r"(?:injected|already loaded): acbridge\.dll @ (0x[0-9A-Fa-f]+) \(pid (\d+)\)", out)
    if m:
        result["bridge_base"] = m.group(1)
        result["pid"] = int(m.group(2))
    # Hand the lease to acclient itself: the slot is busy for as long as THAT
    # process lives, not for the length of this call. Without the handoff the
    # lease would die with the MCP server while a character was still in-world,
    # and would outlive a client that had cleanly exited.
    # bridge=False (or a failed injection) prints no pid line, so ask the OS --
    # but only accept an unambiguous answer. Guessing between two clients is how
    # the slot gets handed to the wrong session.
    try:
        running = client_pids()
    except OSError:
        running = None                      # unknown, NOT empty
    client_pid = result.get("pid")
    if client_pid is None and running and len(running) == 1:
        client_pid = running[0]

    if rc == 0:
        credential_store.transfer_client_lease(lease["token"], client_pid, what="acclient")
        result["client_slot"] = {"profile": profile, "client_pid": client_pid}
        if profile:
            result["profile"] = profile
    elif running is None or running:
        # A FAILED login does not mean no client. ac_login.py starts a detached
        # process and can time out without closing it, so releasing here would let
        # the next launch close a client that is still up -- and still holding an
        # account slot server-side. Keep the lease and hand it to whatever survived.
        credential_store.transfer_client_lease(lease["token"], client_pid,
                                               what="acclient-after-failed-login")
        result["client_slot_retained"] = {
            "client_pid": client_pid, "running": running,
            "why": "the launch failed but a client is (or may be) still running; the "
                   "slot stays held so the next launch cannot close it. Use "
                   "restart_client(confirm=true) to clear it."}
    else:
        # Provably nothing running: release so a bad attempt strands nothing.
        # Token-checked, so a losing racer cannot delete the winner's lock.
        credential_store.release_client_lease(lease["token"])
    if rc == 0:
        # ac_login.py returns right after injecting; give the bridge a few
        # frames to publish before the preflight or it reports not-ready.
        if bridge and not preworld:
            _shmem_settle(timeout=20.0, want_in_world=True)
        result["preflight"] = preflight_logic(endpoint)
    return result


def _begin_frida_rebuild():
    """Quiesce the persistent frida action session before the bridge DLL is
    churned (issue #531): pause new frida attaches and revert existing EndScene
    trampolines so none survives the eject+reinject. Lazily imported so this
    lifecycle module keeps no hard dependency on the optional RE toolchain, and
    never raises. Returns a lease dict; `clean` is True only when frida is
    confirmed quiesced (the caller must not eject otherwise), and `blocked` marks
    that a gate was raised and _end_frida_rebuild() is required."""
    try:
        import frida_actions
    except Exception as e:
        # No frida => no trampolines to churn; nothing to quiesce and nothing to lift.
        return {"skipped": f"frida action layer unavailable: {e}",
                "clean": True, "blocked": False}
    try:
        return frida_actions.begin_rebuild_logic()
    except Exception as e:
        # An unexpected error means we could not confirm quiescence: fail closed
        # (clean=False aborts the churn) and assume the gate may be up (lift it).
        return {"ok": False, "clean": False, "blocked": True,
                "error": f"frida rebuild lease failed: {e}"}


def _end_frida_rebuild():
    """Lift the transient frida rebuild gate raised by _begin_frida_rebuild so
    actions resume on the freshly-reinjected chain. Lazily imported, idempotent,
    never raises. Does NOT clear a dirty quarantine. Returns a status dict so the
    caller can SURFACE a failed release -- swallowing it would let a rebuild report
    success while `_rebuilding` stays set and every later action is refused."""
    try:
        import frida_actions
    except ImportError as e:
        # No frida action layer (a checkout without mcp/): no gate was ever raised.
        return {"ok": True, "skipped": f"frida action layer unavailable: {e}"}
    try:
        frida_actions.end_rebuild_logic()
        return {"ok": True}
    except Exception as e:
        return {"ok": False, "error": f"could not lift the frida rebuild gate: {e} "
                "-- frida actions may be stuck paused; restart_client to recover"}


def _clear_frida_quarantine():
    """Lift both the frida rebuild gate and the sticky dirty quarantine. Only
    called by restart_client once no client remains (the frida target, and its
    trampolines, are gone) or a relaunched bridge is verified live -- the moments
    this is safe. Lazily imported, idempotent. Returns a status dict (ok True on
    success) rather than swallowing failure, so a recoverable quarantine is never
    left silently wedged."""
    try:
        import frida_actions
    except ImportError as e:
        # No frida action layer (a checkout without mcp/): nothing is quarantined.
        return {"ok": True, "skipped": f"frida action layer unavailable: {e}"}
    try:
        return {"ok": True, **frida_actions.clear_quarantine_logic()}
    except Exception as e:
        return {"ok": False, "error": f"could not clear frida quarantine: {e}"}


def _bridge_hook_installed(timeout=10.0, expect_pid=None, expect_ct=None):
    """True iff the live bridge's D3D9 present hook is installed AND actively
    pumping: status bit 2 set, bit 4 clear, and the frame_index observed to
    ADVANCE. Freshness is the point (#531): after a same-process eject+reinject the
    old shared section stays pinned (same writer pid, same name for a same-version
    rebuild), so a bare `connected`/status read can be STALE from the PREVIOUS
    bridge instance until the new InitThread resets status and re-installs the hook.
    The magic word is also published before the hook installs. A frozen (dead or
    pre-init) section never advances its frame, so requiring frame progress proves
    the NEW hook is live.

    Identity binding: when `expect_pid` is given, the shmem writer_pid MUST match it
    -- a section written by a DIFFERENT client (or a reused PID) whose advancing
    frame would otherwise make a FAILED injection look healthy and wrongly lift the
    frida gate. A numeric PID is not an identity on its own (Windows recycles PIDs),
    so when `expect_ct` (the target's creation FILETIME, captured earlier) is also
    given, the process at expect_pid must STILL have that creation time -- a
    replacement process that reused the PID has a different one and is rejected.
    Best-effort; False on any read error, a pid/identity mismatch, or timeout."""
    deadline = time.monotonic() + timeout
    prev = None
    while time.monotonic() < deadline:
        try:
            s = _shmem_status()
        except Exception:
            return False
        # A section written by another process (or a reused PID) is never proof OUR
        # reinjected bridge is live -- require the writer to be the expected target,
        # AND (when given) that the target is still the SAME process instance, so a
        # PID recycled to a different process cannot be mistaken for ours.
        if expect_pid is not None and s.get("writer_pid") != expect_pid:
            time.sleep(0.25)
            continue
        if expect_ct is not None and _proc_creation_time(expect_pid) != expect_ct:
            return False  # the target PID was recycled to a different process

        if s.get("connected"):
            bits = s.get("status_bits", 0) or 0
            frame = s.get("frame_index")
            if frame is not None:
                if prev is None or frame < prev:
                    # (Re)anchor. `frame < prev` is a counter RESET, which is
                    # exactly what a freshly (re)loaded DLL does: its g_frame global
                    # restarts near zero while the shared mapping still holds the old
                    # instance's high value. Anchoring to the new low value means the
                    # stale-high pre-reset value can never be mistaken for progress
                    # (the round-6 bug: `frame > prev` against a stale baseline never
                    # fired, quarantining a healthy rebuild). Any real advance from
                    # here is necessarily the NEW bridge -- the old DLL is ejected and
                    # no longer pumps -- so it proves the new present hook is live.
                    prev = frame
                elif frame > prev and (bits & 2) and not (bits & 4):
                    return True
        time.sleep(0.25)
    return False


def rebuild_bridge_logic(inject_after=True):
    return _exclusive("rebuild_bridge", lambda: _rebuild_bridge(inject_after))


def _verify_rebuilt_bridge(target_pid, target_ct):
    """Prove the injected hook pumps in the pinned process, using this reader."""
    shmem = _shmem_settle(timeout=15.0, want_hook_installed=True)
    if shmem.get("reader_mismatch"):
        return {"ok": False, **shmem, "hook_live": False}
    # A pinned old section can still say connected after eject. Require frame
    # progress from this exact process, not just magic or hook-installed bits.
    healthy = _bridge_hook_installed(timeout=10.0, expect_pid=target_pid,
                                     expect_ct=target_ct)
    shmem = _shmem_status()
    bits = shmem.get("status_bits", 0) or 0
    ok = (bool(shmem.get("connected")) and bool(bits & 2) and not (bits & 4)
          and healthy and shmem.get("writer_pid") == target_pid
          and target_ct is not None
          and _proc_creation_time(target_pid) == target_ct)
    return {"ok": ok, **shmem, "hook_live": healthy}


def _verify_with_fresh_reader(target_pid, target_ct):
    """Load the on-disk reader after a protocol bump without reloading MCP modules.

    Keep the same identity/freshness checks as the normal path. An injector exit
    code alone cannot prove its asynchronous hook installation succeeded.
    """
    code = ("import json, sys; sys.path.insert(0, sys.argv[1]); "
            "import stack_tools; "
            "print(json.dumps(stack_tools._verify_rebuilt_bridge("
            "int(sys.argv[2]), int(sys.argv[3]))))")
    try:
        rc, out = _run([sys.executable, "-B", "-c", code, _STACK_TOOLS_DIR,
                        str(target_pid), str(target_ct)], 35.0, output_limit=16000)
        if rc == 0:
            result = json.loads(out)
            if isinstance(result, dict) and isinstance(result.get("ok"), bool):
                return result
        return {"ok": False, "error": "fresh reader verification failed",
                "output_tail": out[-1200:]}
    except (OSError, ValueError) as exc:
        return {"ok": False, "error": f"fresh reader verification failed: {exc}"}


def _rebuild_bridge(inject_after=True):
    """The bridge reload loop as one call: build the ejector, eject the
    (possibly stale) DLL from the live client, rebuild acbridge.vcxproj,
    reinject, and verify the shmem protocol version matches this server.
    Client keeps running throughout when unload preparation is supported."""
    steps = {}
    try:
        pids = client_pids()
        client_up = bool(pids)
        bridge_loaded = bool(loaded_module_pids("acbridge.dll", pids))
    except OSError as e:
        return {"ok": False, "error": str(e)}

    # #531: the rebuild quiesces the frida action session on THIS checkout's one client
    # and reinjects that same client; with two of this checkout's clients running (other
    # checkouts' are already left out) it is ambiguous which one to churn. Refuse rather
    # than churn blind.
    if len(pids) > 1:
        return {"ok": False, "error": f"{len(pids)} {PROC} processes are this checkout's "
                f"({pids}) -- refusing to rebuild: it quiesces frida on and reinjects one "
                "client, and it cannot tell which (#531). Close the extra client(s), or use "
                "restart_client(confirm=true, pid=<n>), then rebuild."}

    # PIN the target's process IDENTITY at the EARLIEST single-client snapshot -- open
    # a handle (kept open across the whole eject/inject) and read its creation time.
    # Holding the handle stops Windows recycling the pid, so the pid cannot become a
    # different process mid-rebuild (closes the check-then-use race); the creation time
    # is the identity the verify compares against. Capturing this later would let a
    # client that exits and is replaced (recycled pid) become the trusted baseline.
    # A LIVE client that cannot be pinned is fail-closed: refuse before touching
    # anything, so nothing is churned and no gate is raised.
    baseline_pid = pids[0] if pids else None
    baseline_handle, baseline_ct = _pin_process(baseline_pid)
    if client_up and baseline_handle is None:
        return {"ok": False, "steps": steps, "error": f"could not open/pin the client "
                f"process (pid {baseline_pid}) to establish its identity -- refusing to "
                "rebuild, because without a pinned identity a recycled pid could be "
                "churned. Retry, or restart_client."}

    # Everything past the pin runs under a guard that ALWAYS releases the handle --
    # the pre-lease steps (_find_msbuild, the injector build) can raise types this
    # code does not catch (e.g. OSError from the subprocess), and the handle must not
    # leak on any of them. The normal returns below close it explicitly too; this
    # except covers the exceptional escape. (The lease-setup + eject/inject/verify
    # region has its own try/finally that also closes the handle.)
    try:
        try:
            msbuild = _find_msbuild()
        except (FileNotFoundError, subprocess.TimeoutExpired) as e:
            if baseline_handle:
                _kernel32.CloseHandle(baseline_handle)
            return {"ok": False, "steps": steps, "error": f"cannot locate MSBuild: {e}"}

        # The ejector and bridge implement one unload handshake. Build the ejector
        # before using it so a stale local binary can never bypass a newly added
        # preparation contract and jump directly to FreeLibrary.
        rc, out = _run([msbuild, INJECTOR_VCXPROJ, "/p:Configuration=Release",
                        "/p:Platform=Win32", "/nologo", "/v:m"], BUILD_TIMEOUT)
        steps["injector_build"] = {"ok": rc == 0, "output_tail": out[-1200:]}
        if rc != 0:
            if baseline_handle:
                _kernel32.CloseHandle(baseline_handle)
            return {"ok": False, "steps": steps, "error": "acinject.exe build failed "
                    "before eject (see steps.injector_build.output_tail)"}
        # Hardening (surfaced by #531; the fault itself was frida's exceptor and was
        # fixed natively in #556). The MCP server's persistent frida action session
        # (frida_actions.BRIDGE) can hold cast.js's EndScene trampoline stacked on the
        # bridge's OWN EndScene MinHook. The eject+reinject below frees and re-creates
        # that MinHook; a frida trampoline left in place across the churn points into a
        # freed/replaced hook body and can corrupt the hook chain. Quiesce frida NOW --
        # before the DLL touches EndScene -- reverting its trampolines while the
        # prologue is still the bridge-only hook, and hold a gate across the whole churn
        # so no concurrent action can re-attach mid-rebuild; the next action then
        # re-attaches onto the pristine freshly-reinjected chain. Only a LIVE client has
        # an EndScene hook to corrupt, so the lease is engaged only when the client is up.
        lease = None
        if client_up:
            lease = _begin_frida_rebuild()
            steps["frida_reset"] = lease
    except BaseException:
        # An UNEXPECTED escape from the pre-lease steps OR the lease setup -- release
        # the handle, re-raise. (_begin_frida_rebuild catches Exception but not
        # BaseException, e.g. KeyboardInterrupt, so cover it here too.)
        if baseline_handle:
            _kernel32.CloseHandle(baseline_handle)
        raise

    # The gate is lifted ONLY when we finish with EndScene in a known-good state
    # for a fresh frida hook: either the bridge is reinstalled (reinject ok) or
    # nothing was churned. Any exit that leaves the live client's bridge hook
    # ejected/absent keeps the gate UP (quarantine) so a later frida action cannot
    # hook the raw EndScene and have a subsequent injection stack under it -- the
    # #531 hazard. restart_client (or a later successful rebuild) lifts the gate.
    recovered = False
    result = None  # holds the success-path dict so the finally can flip ok if the
                   # gate release fails (a rebuild that leaves frida paused is NOT ok)
    try:
        # Fail closed: if a live client's frida session could not be CONFIRMED
        # quiesced, ejecting under a surviving trampoline risks corrupting the hook
        # chain (a trampoline into a freed hook body). Abort and leave the bridge
        # untouched; the gate stays up (quarantine) until restart_client gives a
        # guaranteed-clean state.
        if lease is not None and not lease.get("clean", False):
            return {"ok": False, "steps": steps,
                    "error": "refusing to churn the bridge: the frida action "
                             "session could not be confirmed quiesced (see "
                             "steps.frida_reset) -- ejecting under a live frida "
                             "EndScene trampoline risks corrupting the hook chain. "
                             "Frida actions are now quarantined; restart_client for "
                             "a guaranteed-clean state, then rebuild."}

        # Finding: the running-client set can change between the initial snapshot and
        # the eject/inject below (an external launch, or the client exiting and being
        # replaced) -- the lifecycle lock only serializes cooperating MCP ops, not
        # manual/external launches. Re-check immediately before touching EndScene; if
        # the pid set moved OR the target pid was recycled to a DIFFERENT process
        # (same pid, new creation time), abort. Nothing was churned yet, so the bridge
        # hook is still intact and frida is safe to resume.
        try:
            now_pids = client_pids()
        except OSError:
            now_pids = None
        if now_pids != pids or _proc_creation_time(pids[0] if pids else None) != baseline_ct:
            recovered = True
            return {"ok": False, "steps": steps,
                    "error": f"the running client changed during the rebuild "
                             f"({pids} -> {now_pids}, identity may have been recycled) "
                             "-- aborting before eject to avoid churning a different "
                             "client than the frida session targets (#531); retry."}

        # Target the exact verified PID (single client, re-checked just above), pinned
        # to the process's creation-time IDENTITY captured at the initial snapshot --
        # eject/inject act on THIS pid or fail (not whatever "acclient.exe" resolves to
        # at exec time), and the verify below proves the SAME process is still there.
        # None when no client is running (build-only path: eject is skipped and the
        # function returns before inject, so target_pid is never used).
        target_pid = pids[0] if pids else None
        target_ct = baseline_ct  # identity from the earliest snapshot, not re-captured
        if bridge_loaded:
            rc, out = _run([sys.executable, EJECT, "--pid", str(target_pid)], STEP_TIMEOUT)
            # 800, not 400: a refused eject now prints the bridge's refusal reason
            # (#1414), and that line plus its header must survive the tail cut.
            steps["eject"] = {"ok": rc == 0, "output_tail": out[-800:]}
            if rc != 0:
                # A nonzero eject is NOT proof the old hook is intact: the native
                # ejector also fails after a PARTIAL teardown (EndScene disabled but
                # not re-enabled, MinHook half-removed). We cannot tell a clean
                # refusal from a partial churn, so leave the gate up (recovered
                # stays False) and let restart_client recover.
                return {"ok": False, "steps": steps, "error": "bridge eject refused or "
                        "failed; the existing DLL was left loaded and was not rebuilt"}
        else:
            steps["eject"] = {"skipped": "acbridge.dll not loaded"}

        rc, out = _run([msbuild, BRIDGE_VCXPROJ, "/p:Configuration=Release",
                        "/p:Platform=Win32", "/nologo", "/v:m"], BUILD_TIMEOUT)
        steps["msbuild"] = _step_result(rc, out, 1200)
        if rc != 0:
            # If we ejected a live bridge, EndScene now has NO bridge hook: keep the
            # gate up until a coordinated reinject. If nothing was ejected, resume.
            recovered = not bridge_loaded
            return {"ok": False, "steps": steps, "error": (
                f"the acbridge.dll build {_timeout_error()}" if rc is None else
                "acbridge.dll build failed (see steps.msbuild.output_tail)")}

        if not (inject_after and client_up):
            # Built but not injected. If a live bridge was ejected the client is now
            # bridge-less; frida must stay quarantined until the DLL is reinjected
            # (Finding 3). If nothing was ejected, EndScene is unchanged -- resume.
            recovered = not bridge_loaded
            result = {"ok": True, "steps": steps,
                      "note": "built but not injected (client not running or "
                              "inject_after=false); launch_client injects on login"
                              + ("" if recovered else " -- frida actions quarantined "
                                 "until the bridge is reinjected (rebuild with "
                                 "inject_after=true, or restart_client)")}
            return result
        rc, out = _run([sys.executable, INJECT, "--pid", str(target_pid)], STEP_TIMEOUT)
        steps["inject"] = {"ok": rc == 0, "output_tail": out[-400:]}
        if rc != 0:
            # Ejected then failed to reinject: bridge-less client, keep gate up.
            return {"ok": False, "steps": steps, "error": "inject failed -- frida "
                    "actions quarantined until the bridge is reinjected; retry the "
                    "rebuild or restart_client"}

        reader = _verify_rebuilt_bridge(target_pid, target_ct)
        if reader.get("reader_mismatch"):
            # The DLL changed under a long-lived MCP process. Its imported layout
            # must stay pinned, but a fresh process can load the matching disk code.
            steps["reader"] = reader
            steps["verify"] = _verify_with_fresh_reader(target_pid, target_ct)
        else:
            steps["verify"] = reader
        ok = steps["verify"]["ok"]
        recovered = ok
        result = {"ok": ok, "steps": steps,
                  "error": None if ok else "bridge injected but did not come up healthy "
                           "(needs shmem magic + present-hook-installed status bit + an "
                           "advancing frame index from the target pid) within the timeout "
                           "(see steps.verify)"}
        if reader.get("reader_mismatch"):
            result["warning"] = reader["error"]
            result["refresh_required" if os.environ.get("MATTEKAR_MCP_OWNER_PID")
                   else "reconnect_required"] = True
        return result
    finally:
        # Release the pinned-process handle now the pid no longer needs protecting --
        # covers every exit from the main try (success and all churn-path returns).
        if baseline_handle:
            _kernel32.CloseHandle(baseline_handle)
        # Resume frida only when EndScene is known-good (recovered); otherwise the
        # gate stays up so no action hooks a churned/absent bridge hook (#531).
        if lease is not None and lease.get("blocked") and recovered:
            resume = _end_frida_rebuild()
            if not resume.get("ok"):
                # Surface the stuck-paused state AND fail the whole rebuild: a caller
                # checking only top-level ok must not read success while every frida
                # action remains refused. (result is set on the ok=True exits; the
                # ok=False exits already report failure.)
                steps["frida_resume"] = resume
                if result is not None and result.get("ok"):
                    result["ok"] = False
                    result["error"] = ("bridge rebuilt, but the frida rebuild gate "
                                       "could not be lifted -- frida actions remain "
                                       "paused; restart_client to recover "
                                       "(see steps.frida_resume)")


def build_bridge_logic(platform="Win32", configuration="Release"):
    # Serialize with rebuild_bridge and any concurrent build_bridge: both msbuild the
    # SAME acbridge.vcxproj into the SAME bridge/Release output, so two in flight can
    # interleave (a sharing-violation build error, or rebuild_bridge injecting a DLL
    # this build overwrote mid-flight). Uses the lock rebuild_bridge/launch_client take.
    return _exclusive("build_bridge", lambda: _build_bridge(platform, configuration))


def restart_client_logic(confirm=False, relaunch=True, decal=False, bridge=True,
                         force_windowless=False, pid=None, cert_token=None):
    return _exclusive("restart_client",
                      lambda: _restart_client(confirm, relaunch, decal, bridge,
                                              force_windowless, pid, cert_token))


def _restart_client(confirm=False, relaunch=True, decal=False, bridge=True,
                    force_windowless=False, pid=None, cert_token=None):
    """Gracefully close the client (WM_CLOSE -- NEVER task-kill a client that has
    a window: it keeps the account locked server-side) and optionally relaunch.
    Destructive for the session, so it requires confirm=true. force_windowless is
    the narrow escape hatch for a windowless zombie -- see _force_kill_windowless.

    pid picks WHICH client to act on. It is required when more than one acclient
    is running rather than silently taking pids[0]: toolhelp order is arbitrary,
    and the state this whole feature exists for -- a lingering zombie beside a
    healthy client -- is exactly when guessing would either miss the zombie or
    close the wrong session."""
    if not confirm:
        return {"ok": False, "error": "refusing without confirm=true (closes the "
                "live game session; unsaved in-game state and the account slot "
                "are affected)"}
    try:
        pids = client_pids()
    except OSError as e:
        return {"ok": False, "error": str(e)}
    forced = None
    dialogs_answered = []
    if pids:
        if pid is not None:
            if pid not in pids:
                return {"ok": False, "error": f"pid {pid} is not a running {PROC} "
                        f"(running: {pids})"}
            target_pid = pid
        elif len(pids) > 1:
            return {"ok": False, "error": f"{len(pids)} {PROC} processes are running "
                    f"({pids}) -- pass pid=<n> to say which one to act on. Refusing "
                    "to guess: the wrong choice either closes a healthy session or "
                    "leaves the broken client behind. Check client_status "
                    "('clients' lists each pid's window state)."}
        else:
            target_pid = pids[0]
        try:
            wins = _pid_windows(target_pid)
        except OSError as e:
            return {"ok": False, "error": f"cannot enumerate windows for pid "
                    f"{target_pid} ({e}) -- refusing to act on an UNKNOWN state"}
        hwnd = _game_window(wins)
        if not hwnd:
            if wins:
                startup = _close_startup_error(target_pid)
                if startup is not None and not startup["ok"]:
                    return startup
                if startup is not None:
                    dialogs_answered = startup["dialogs_answered"]
                else:
                    shown = process_dialogs([target_pid])
                    return {"ok": False, "error": f"{PROC} pid {target_pid} owns "
                            f"{len(wins)} top-level window(s) but no '{WINDOW_CLASS}' "
                            "game window -- likely a MODAL DIALOG"
                            + (f" ({describe_dialogs(shown)})" if shown else "")
                            + ". Dismiss the dialog (or close the client by hand), then retry."}
            elif not force_windowless:
                return {"ok": False, "error": f"{PROC} pid {target_pid} is running "
                        "but owns NO top-level window (ZOMBIE) -- nothing to "
                        "WM_CLOSE, so graceful close is IMPOSSIBLE. Re-run with "
                        "force_windowless=true to TerminateProcess it (allowed "
                        "only because it is provably windowless; the window state "
                        "is re-checked immediately before the kill). Note the exit "
                        "will not be clean: the server session may need to time out."}
            else:
                forced = _force_kill_windowless(target_pid)
                if not forced.get("ok"):
                    return forced
            closed = True
        else:
            # Close and wait on the WINDOW'S OWN pid, not "any acclient": a second/
            # stale client process must not make the targeted close look failed.
            dialog_state = {}
            deadline = time.monotonic() + _CLOSE_WAIT_SECONDS
            _answer_client_dialogs(target_pid, dialog_state)
            WM_CLOSE = 0x0010
            _user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
            hard_deadline = time.monotonic() + _CLOSE_WAIT_LIMIT_SECONDS
            while time.monotonic() < deadline and target_pid in client_pids():
                time.sleep(0.5)
                # Retail's retry after OK can raise the next dialog up to ~20 s later.
                if _answer_client_dialogs(target_pid, dialog_state):
                    deadline = min(hard_deadline, time.monotonic() + _CLOSE_WAIT_SECONDS)
            dialogs_answered = dialog_state.get("answered") or []
            dialogs_left = dialog_state.get("left") or []
            if target_pid in client_pids():
                report = {}
                if dialogs_answered:
                    report["dialogs_answered"] = dialogs_answered
                if dialogs_left:
                    report["dialogs_left"] = dialogs_left
                return {"ok": False, "error": f"client pid {target_pid} did not exit "
                        "after WM_CLOSE -- NOT force-killing (it HAS a "
                        "window, so the account would stay locked server-side); "
                        "investigate with client_status"
                        + (". It is waiting on a dialog with a choice, left for you to "
                           f"answer: {describe_dialogs(dialogs_left)}" if dialogs_left else "")
                        + (f". It raised: {describe_dialogs(dialogs_answered)}"
                           if dialogs_answered else ""),
                        **report}
            closed = True
    else:
        closed = False
    # A windowless force-kill is never silent: surface it on every return path so
    # a failed relaunch downstream is read as "the session may still be held",
    # not as a mystery.
    extra = {"force_killed": forced} if forced else {}
    if dialogs_answered:
        # The client was blocked on these (#3937); closing it meant answering them.
        extra["dialogs_answered"] = dialogs_answered
    if not relaunch:
        # No new client will exist. Once no acclient remains -- the one we closed,
        # OR a client that had already died (the permanent-wedge escape: a client
        # that crashed mid-rebuild leaves _rebuilding set and reaches here with
        # closed=False) -- the old trampolines are gone and a #531 quarantine no
        # longer applies. Clear it. Safe from a mid-rebuild race: restart_client and
        # rebuild_bridge share the lifecycle lock, so no rebuild holds the gate here.
        try:
            remaining = client_pids()
        except OSError as e:
            remaining = None
            enum_error = str(e)
        out = {"ok": True, "closed": closed, "relaunched": False, **extra}
        if remaining is not None and not remaining:
            cleared = _clear_frida_quarantine()
            out["frida_quarantine_cleared"] = cleared
            if not cleared.get("ok"):
                # The client is gone but the quarantine could not be lifted -- actions
                # stay paused, so this is NOT a clean success.
                out["ok"] = False
                out["error"] = ("client closed, but the frida quarantine could not be "
                                "cleared -- frida actions remain paused (see "
                                "frida_quarantine_cleared)")
        elif remaining is None:
            # Could not confirm the client is gone, so we did NOT clear -- surface it
            # rather than leave a recoverable quarantine looking permanently wedged.
            out["frida_quarantine"] = {"ok": False, "error": "could not enumerate "
                f"clients to confirm the quarantine is safe to lift ({enum_error}); "
                "retry restart_client or check client_status"}
        return out
    # Call the impl, not the public wrapper: we already hold the lifecycle lock.
    out = _launch_client(decal=decal, bridge=bridge, cert_token=cert_token)
    result = {"ok": bool(out.get("ok")), "closed": closed, "relaunched": True,
              "launch": out, **extra}
    # Clear the #531 quarantine only after the relaunch reaches a KNOWN-GOOD state:
    # a fresh client whose bridge is proven LIVE (present hook installed AND pumping,
    # freshness-checked), so a later frida hook stacks on it exactly as in normal
    # operation. Clearing earlier -- or after a bridge-less relaunch -- would let a
    # concurrent action hook the raw EndScene before the bridge injects, recreating
    # the ordering hazard. If it did not reach that state, leave the quarantine; a
    # later successful rebuild or restart lifts it.
    if out.get("ok") and bridge:
        # Bind freshness to the launcher's AUTHORITATIVE pid (the exact process
        # acinject injected into, from _launch_client), plus its creation-time
        # identity -- not a re-enumeration that can be ambiguous or hit a recycled
        # pid. FAIL CLOSED if that pid is unknown: an unbound freshness check must
        # never lift the quarantine.
        new_pid = out.get("pid")
        new_ct = _proc_creation_time(new_pid)
        if (new_pid is not None and new_ct is not None
                and _bridge_hook_installed(expect_pid=new_pid, expect_ct=new_ct)):
            cleared = _clear_frida_quarantine()
            result["frida_quarantine_cleared"] = cleared
            if not cleared.get("ok"):
                # Bridge is live but the quarantine could not be lifted -- actions
                # stay paused, so this is NOT a clean success.
                result["ok"] = False
                result["error"] = ("relaunched with a live bridge, but the frida "
                                   "quarantine could not be cleared -- frida actions "
                                   "remain paused (see frida_quarantine_cleared)")
        else:
            # Relaunch did not reach a verifiable bridge-live state (unknown pid, or
            # the bridge never came up -- ac_login ignores injection failure, so
            # `out` can be ok while the bridge is absent), so any #531 quarantine was
            # NOT lifted. Surface it rather than return a bare ok that hides it.
            result["frida_quarantine"] = {"ok": False, "error": "relaunched client's "
                "bridge did not verify live from the launched pid (needs a known pid "
                "+ present-hook-installed + an advancing frame from that exact "
                "process); any frida quarantine was NOT lifted -- retry "
                "restart_client, or rebuild once the client is in-world"}
    return result
