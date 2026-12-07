"""Windowless-client exit guards and modal-dialog close helpers."""
import ctypes
import os
import time
from ctypes import wintypes

from stack_process import (
    PROC, client_pids, process_dialogs, is_acknowledgement,
    _same_session, _pid_windows, _pin_process, _game_window,
    _is_input_method_window, _kernel32, _user32,
)
from stack_status import _shmem_status


def _force_kill_windowless(pid):
    """TerminateProcess a client that provably owns NO top-level window.

    This is the ONLY sanctioned force-exit, and the predicate is the entire safety
    argument. A client with ANY top-level window -- hidden game window, modal
    dialog, anything -- has a message loop and (very likely) a live server-side
    session, so ending it is the account lock we refuse. With zero top-level
    windows there is nothing to PostMessage(WM_CLOSE) to, so graceful close is not
    merely failing, it is IMPOSSIBLE: the guard would be protecting nothing while
    leaving the operator no tool-based recovery.

    Note the claim is precisely "no window to WM_CLOSE", NOT "no message loop" and
    NOT "the session is dead". Message-only (HWND_MESSAGE) windows are invisible to
    EnumWindows, and a live acclient owns several, so zero top-level windows cannot
    prove a process has no pump. It does not need to: the justification is that the
    graceful path is unavailable, and the caller is told the session may still need
    to time out. Do not strengthen this comment into the message-loop claim -- it is
    false, and the safety of this function does not rest on it.

    The ordering below is the safety argument, not ceremony:

    1. OpenProcess FIRST. The handle pins the pid: Windows cannot recycle a pid
       while a handle to it is open. Every check after this point is therefore
       about the SAME process we terminate -- without it, the pid could exit and
       be reused between the checks and the kill, and we would terminate an
       innocent process that merely inherited the number.
    2. Verify the image really is acclient, through that pinned handle.
    3. Re-enumerate windows LAST, closest to the kill. A client mid-startup can
       have no window when the caller checks and a window a moment later; killing
       THAT one locks the account. (Window enumeration is the only step here that
       cannot be done via the handle, so it is also the only one that could go
       stale -- hence it goes last.)"""
    if _same_session(pid) is not True:
        return {"ok": False, "error": f"refusing force-exit: cannot prove pid {pid} "
                "is windowless -- it is not in this session (or the session could "
                "not be determined), and window enumeration only sees our own "
                "desktop. A client we cannot SEE is not a client without windows. "
                "Resolve from an interactive session on the client's desktop."}
    PROCESS_TERMINATE = 0x1
    PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
    h = _kernel32.OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION,
                              False, pid)
    if not h:
        err = ctypes.get_last_error()
        if pid not in client_pids():
            return {"ok": True, "forced": False,
                    "note": f"pid {pid} exited on its own before the force-exit"}
        return {"ok": False, "error": f"OpenProcess failed for pid {pid} "
                f"(err={err})"}
    try:
        # The handle pins the pid; confirm it is the process we think it is.
        buf = ctypes.create_unicode_buffer(32768)
        size = wintypes.DWORD(len(buf))
        if not _kernel32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size)):
            return {"ok": False, "error": f"refusing force-exit: could not read the "
                    f"image name of pid {pid} (err={ctypes.get_last_error()}) -- "
                    "cannot confirm it is still the client"}
        image = os.path.basename(buf.value).lower()
        if image != PROC:
            return {"ok": False, "error": f"refusing force-exit: pid {pid} is "
                    f"'{image}', not {PROC} -- the pid was recycled since the "
                    "check. Re-run restart_client to re-evaluate."}
        # Windows LAST: the only check that can go stale under us.
        try:
            wins = _pid_windows(pid)
        except OSError as e:
            return {"ok": False, "error": f"refusing force-exit: {e}"}
        if wins:
            return {"ok": False, "error": f"refusing force-exit: pid {pid} now owns "
                    f"{len(wins)} top-level window(s) -- it gained a window since "
                    "the check (client still starting?). A client WITH a window "
                    "must be closed gracefully; re-run restart_client(confirm=true)."}
        if not _kernel32.TerminateProcess(h, 1):
            return {"ok": False, "error": f"TerminateProcess failed for pid {pid} "
                    f"(err={ctypes.get_last_error()})"}
    finally:
        _kernel32.CloseHandle(h)
    deadline = time.monotonic() + 10.0
    while time.monotonic() < deadline and pid in client_pids():
        time.sleep(0.25)
    if pid in client_pids():
        return {"ok": False, "error": f"pid {pid} still present 10s after "
                "TerminateProcess -- investigate manually"}
    return {"ok": True, "forced": True,
            "note": f"FORCE-EXITED windowless pid {pid} (no top-level window, so "
                    "there was nothing to WM_CLOSE). This was not a clean exit -- "
                    "the server-side session may need to time out before the "
                    "account frees up; a relaunch/login may fail until it does."}


# How long restart_client waits for a WM_CLOSEd client to exit, and the most it waits when
# the client keeps raising dialogs (each answered one restarts the wait, up to the limit).
_CLOSE_WAIT_SECONDS = 30.0
_CLOSE_WAIT_LIMIT_SECONDS = 120.0


def _answer_client_dialogs(pid, state):
    """Answer the acknowledgement dialogs pid has up; return whether any newly appeared.

    A client blocked in a modal dialog cannot act on WM_CLOSE to its game window (#3937):
    retail's frame, which would run the close, is stopped inside it. Answering it lets retail
    carry on -- the display-reset dialog retries the old presentation, then either recovers
    or exits (re/offsets/display-reset.md). Only an OK-only dialog is answered (see
    stack_process.is_acknowledgement): its answer is WM_CLOSE, which an OK-only box returns
    as IDOK, while a posted WM_COMMAND IDOK is ignored (what #1726 took for a stuck client).
    Any other dialog is left up and reported. Resent every ~2 s while the dialog stays
    up. Never a kill.

    `state` carries across calls: "present" maps each dialog seen on the last call (hwnd ->
    passes) -- a handle that disappears and comes back is a new dialog, since Windows recycles
    handles -- and "answered" / "left" accumulate the report."""
    WM_CLOSE = 0x0010
    present = state.setdefault("present", {})
    answered = state.setdefault("answered", [])
    left = state.setdefault("left", [])
    now = {}
    new = False
    for dialog in process_dialogs([pid]):
        report = {"title": dialog["title"], "text": dialog["text"]}
        passes = present.get(dialog["hwnd"])
        if passes is None:
            new = True
            passes = 0
            if is_acknowledgement(dialog):
                answered.append(report)
            else:
                choice = {**report, "buttons": dialog["buttons"]}
                if choice not in left:
                    left.append(choice)
        if is_acknowledgement(dialog) and passes % 4 == 0:
            _user32.PostMessageW(dialog["hwnd"], WM_CLOSE, 0, 0)
        now[dialog["hwnd"]] = passes + 1
    state["present"] = now
    return new


def _is_startup_error(dialog):
    # Retail raises this from its single-instance check before starting a session.
    return (dialog["title"] == "Game Error"
            and dialog["text"] in ("There is a client already running on this machine",
                                   "There is a client already running on this machine.")
            and is_acknowledgement(dialog))


def _close_startup_error(pid):
    """Acknowledge a positively identified pre-login modal, then close any game window."""
    handle, _ = _pin_process(pid)
    if not handle:
        return {"ok": False, "error": f"cannot verify the identity of client pid {pid}"}
    try:
        dialogs = process_dialogs([pid])
        if len(dialogs) != 1 or not _is_startup_error(dialogs[0]):
            return None
        dialog = dialogs[0]
        status = _shmem_status()
        if status.get("writer_pid") == pid and status.get("in_world", True):
            return None
        # Count owned windows too, and require a complete, fresh enumeration before posting.
        windows = [hwnd for hwnd in _pid_windows(pid, include_owned=True)
                   if not _is_input_method_window(hwnd)]
        if windows != [dialog["hwnd"]]:
            return None
        close_message = 0x0010
        # WM_CLOSE is IDOK to this one-button Windows message box (see #3937).
        if not _user32.PostMessageW(dialog["hwnd"], close_message, 0, 0):
            return {"ok": False, "error": f"could not acknowledge the startup error for pid {pid}"}
        answered = [{"title": dialog["title"], "text": dialog["text"]}]
        game_window_closed = False
        deadline = time.monotonic() + _CLOSE_WAIT_SECONDS
        while time.monotonic() < deadline and pid in client_pids():
            if not game_window_closed:
                hwnd = _game_window(_pid_windows(pid))
                if hwnd:
                    game_window_closed = bool(_user32.PostMessageW(hwnd, close_message, 0, 0))
            time.sleep(0.5)
        if pid in client_pids():
            return {"ok": False, "error": f"client pid {pid} did not exit after acknowledging "
                    "its startup error; inspect it with client_status", "dialogs_answered": answered}
        return {"ok": True, "dialogs_answered": answered}
    except (OSError, RuntimeError) as exc:
        return {"ok": False, "error": f"could not verify or close the startup dialog for pid {pid}: {exc}"}
    finally:
        _kernel32.CloseHandle(handle)


