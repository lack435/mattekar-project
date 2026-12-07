#!/usr/bin/env python3
"""Win32 process/window probing and the shared subprocess runner for the stack tools.

Split out of stack_tools.py (the lifecycle facade, ADR 0010-style decomposition) so
the OS-level probing layer lives in one cohesive, dependency-free module: the ctypes
Win32 handles and structs, process/window/module enumeration, per-process CPU/creation
-time reads, the shared subprocess runner (_run) and ICMP probe (_ping), plus the
shared path/timeout configuration every lifecycle step reads. Every other stack_*
module imports downhill from here; this module imports nothing from them.

The job-object / WMI broker plumbing that launches Decal outside a constraining job
lives in stack_job_launch.py, where implementation-level tests patch its inter-calls.
Launch orchestration and its policy-level test patch points stay in stack_tools.py.
"""
import ctypes
import os
import subprocess
import sys
from ctypes import wintypes

_STACK_PROCESS_DIR = os.path.dirname(os.path.abspath(__file__))
if _STACK_PROCESS_DIR not in sys.path:
    sys.path.insert(0, _STACK_PROCESS_DIR)

# Re-exported: see the note where the old local copy used to live.
from win32_support import _proc_creation_time  # noqa: F401


HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
AC_LOGIN = os.path.join(ROOT, "re", "tools", "frida", "ac_login.py")
INJECT = os.path.join(ROOT, "bridge", "tools", "inject.py")
EJECT = os.path.join(ROOT, "bridge", "tools", "eject.py")
BRIDGE_VCXPROJ = os.path.join(ROOT, "bridge", "acbridge.vcxproj")
INJECTOR_VCXPROJ = os.path.join(ROOT, "bridge", "acinject.vcxproj")
BRIDGE_DLL = os.path.join(ROOT, "bridge", "Release", "acbridge.dll")
DECAL_LAUNCH_BROKER = os.path.join(HERE, "decal_launch_broker.py")

PROC = "acclient.exe"
WINDOW_CLASS = "Turbine Device Class"   # ac_login.py's visible D3D game window

# ADR 0024: the cursor-certification run token reaches the injected bridge only
# through the client's launch-time environment (mirrors AC_CURSOR_CERT_TOKEN_ENV
# in shared/include/ac_bridge_protocol.h).
CERT_TOKEN_ENV = "AC_CURSOR_CERT_TOKEN"

# #7255: a scene take's stock client opens retail's ambient gate inside the ambient manager, so
# the recorder hears the terrain ambience a player's client would. Opt-in per launch only
# (bridge/src/sound_hook.cpp reads it); a player's client never has it.
SCENE_AMBIENCE_ENV = "AC_BRIDGE_SCENE_AMBIENCE"


# Backstop for the ac_login.py subprocess. It MUST exceed that child's worst-case
# wall clock, or the wrapper kills a client that is still legitimately entering.
# The in-world enter path stacks: phase-1 character-list window wait (its
# --timeout, default 150s) + pre-world roster wait (~30s) + the mailbox ENTER wait
# (PREWORLD_ENTER_TIMEOUT_SECONDS = 135s, itself > the bridge's 120s ENTER
# deadline) + phase-4 in-world reconfirm (20s) ~= 335s. 360s keeps a margin above
# that so ac_login.py always finishes or fails on its own terms first.
LAUNCH_TIMEOUT = 360.0
BUILD_TIMEOUT = 300.0
STEP_TIMEOUT = 60.0
# How long a timed-out step's output may take to drain after the step is killed.
_TIMEOUT_DRAIN_SECONDS = 5.0


_kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
_user32 = ctypes.WinDLL("user32", use_last_error=True)

# Full restype/argtypes on every Win32 call: without them ctypes truncates
# handle returns to c_int on 64-bit Python, which breaks failure sentinels
# (INVALID_HANDLE_VALUE compares) and is UB for pointer-sized returns.
_kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
_kernel32.CreateToolhelp32Snapshot.argtypes = (wintypes.DWORD, wintypes.DWORD)
_kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
_kernel32.OpenProcess.restype = wintypes.HANDLE
_kernel32.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
_kernel32.GetProcessTimes.restype = wintypes.BOOL
_kernel32.TerminateProcess.restype = wintypes.BOOL
_kernel32.TerminateProcess.argtypes = (wintypes.HANDLE, wintypes.UINT)
_kernel32.ProcessIdToSessionId.restype = wintypes.BOOL
_kernel32.ProcessIdToSessionId.argtypes = (wintypes.DWORD,
                                           ctypes.POINTER(wintypes.DWORD))
_kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
_kernel32.QueryFullProcessImageNameW.argtypes = (wintypes.HANDLE, wintypes.DWORD,
                                                 wintypes.LPWSTR,
                                                 ctypes.POINTER(wintypes.DWORD))
_kernel32.GetCurrentProcess.restype = wintypes.HANDLE
_kernel32.IsProcessInJob.restype = wintypes.BOOL
_kernel32.IsProcessInJob.argtypes = (wintypes.HANDLE, wintypes.HANDLE,
                                     ctypes.POINTER(wintypes.BOOL))
_kernel32.QueryInformationJobObject.restype = wintypes.BOOL
_kernel32.QueryInformationJobObject.argtypes = (
    wintypes.HANDLE, ctypes.c_int, wintypes.LPVOID, wintypes.DWORD,
    ctypes.POINTER(wintypes.DWORD))
_kernel32.GetNamedPipeServerProcessId.restype = wintypes.BOOL
_kernel32.GetNamedPipeServerProcessId.argtypes = (
    wintypes.HANDLE, ctypes.POINTER(wintypes.ULONG))
_WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
_user32.EnumWindows.restype = wintypes.BOOL
_user32.EnumWindows.argtypes = (_WNDENUMPROC, wintypes.LPARAM)
_user32.GetWindow.restype = wintypes.HWND
_user32.GetWindow.argtypes = (wintypes.HWND, wintypes.UINT)
_user32.GetClassNameW.restype = ctypes.c_int
_user32.GetClassNameW.argtypes = (wintypes.HWND, wintypes.LPWSTR, ctypes.c_int)
_user32.SendMessageTimeoutW.restype = ctypes.c_size_t
_user32.SendMessageTimeoutW.argtypes = (wintypes.HWND, wintypes.UINT, wintypes.WPARAM,
                                        wintypes.LPARAM, wintypes.UINT, wintypes.UINT,
                                        ctypes.POINTER(ctypes.c_size_t))
_WM_NULL, _SMTO_BLOCK = 0x0000, 0x0001
# (No FindWindowW: window lookup is pid-bound via EnumWindows now -- a global
# class lookup could describe a different acclient than the pid beside it.)
_user32.PostMessageW.restype = wintypes.BOOL
_user32.PostMessageW.argtypes = (wintypes.HWND, wintypes.UINT, wintypes.WPARAM,
                                 wintypes.LPARAM)
_user32.GetWindowThreadProcessId.restype = wintypes.DWORD
_user32.GetWindowThreadProcessId.argtypes = (wintypes.HWND,
                                             ctypes.POINTER(wintypes.DWORD))
_user32.IsWindowVisible.restype = wintypes.BOOL
_user32.IsWindowVisible.argtypes = (wintypes.HWND,)
_user32.GetWindowTextW.restype = ctypes.c_int
_user32.GetWindowTextW.argtypes = (wintypes.HWND, wintypes.LPWSTR, ctypes.c_int)
_user32.EnumChildWindows.restype = wintypes.BOOL
_user32.EnumChildWindows.argtypes = (wintypes.HWND, _WNDENUMPROC, wintypes.LPARAM)
INVALID_HANDLE_VALUE = wintypes.HANDLE(-1).value

# ---- Win32 process/window probes (ctypes; no psutil dependency) ----
TH32CS_SNAPPROCESS = 0x2
TH32CS_SNAPMODULE = 0x8
TH32CS_SNAPMODULE32 = 0x10


class _PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD),
                ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
                ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD),
                ("pcPriClassBase", ctypes.c_long), ("dwFlags", wintypes.DWORD),
                ("szExeFile", ctypes.c_wchar * 260)]


class _MODULEENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("th32ModuleID", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD), ("GlblcntUsage", wintypes.DWORD),
                ("ProccntUsage", wintypes.DWORD),
                ("modBaseAddr", ctypes.POINTER(ctypes.c_byte)),
                ("modBaseSize", wintypes.DWORD), ("hModule", wintypes.HMODULE),
                ("szModule", ctypes.c_wchar * 256),
                ("szExePath", ctypes.c_wchar * 260)]


_kernel32.Module32FirstW.restype = wintypes.BOOL
_kernel32.Module32FirstW.argtypes = (wintypes.HANDLE,
                                     ctypes.POINTER(_MODULEENTRY32W))
_kernel32.Module32NextW.restype = wintypes.BOOL
_kernel32.Module32NextW.argtypes = (wintypes.HANDLE,
                                    ctypes.POINTER(_MODULEENTRY32W))


def all_client_pids():
    """Every running acclient.exe pid on the machine, whichever checkout started it."""
    return pids_named(PROC)


def other_instance_client_pids(leases=None, writers=None):
    """acclient pids that belong to ANOTHER bridge instance (#4718): the client its live lease
    names, and the writer of its live shared section. A second checkout's client, never ours to
    close, restart, inject or attach to. Empty when only one instance is in use. `leases` and
    `writers` let a caller judge several things against one snapshot."""
    import checkout_settings
    import credential_store
    import win32_support
    mine = checkout_settings.bridge_instance()
    if leases is None:
        leases = credential_store.other_instance_leases()
    if writers is None:
        writers = win32_support.section_writers_by_instance()
    pids = set()
    for data in leases.values():
        if isinstance(data.get("client_pid"), int):
            pids.add(data["client_pid"])
    for instance, instance_writers in writers.items():
        if instance != mine:
            pids |= instance_writers
    return pids


def foreign_clients_without_lease():
    """Another instance's clients (live section writers) that no live lease of theirs names: their
    account is unknown, so a launch here cannot tell whether it would log the same account in
    again (#4718). A packaged game MattekarHost started on another instance is one, and so is a
    client whose lease predates the account field."""
    import checkout_settings
    import credential_store
    import win32_support
    mine = checkout_settings.bridge_instance()
    leased = {data.get("client_pid") for data in credential_store.other_instance_leases().values()
              if str(data.get("account") or "").strip()}
    return sorted(pid for instance, writers in win32_support.section_writers_by_instance().items()
                  if instance != mine for pid in writers if pid not in leased)


def foreign_claims_without_lease():
    """Other instances that are claimed (AC1Bridge.Instance.v<N>.<n>) with neither a live lease nor
    a live section: a client starting there whose account is unknown -- MattekarHost claims its
    instance before it even starts its client (#4718)."""
    import checkout_settings
    import credential_store
    import win32_support
    mine = checkout_settings.bridge_instance()
    leases = credential_store.other_instance_leases()
    writers = win32_support.section_writers_by_instance()
    return sorted(instance for instance in win32_support.claimed_instances()
                  if instance != mine and instance not in leases and not writers.get(instance))


def own_instance_claimed():
    """Is this checkout's own instance claimed right now? Asked at launch time, when this checkout
    has no client of its own (the launch refuses earlier otherwise), so a claim then is someone
    else's: MattekarHost takes the first free instance -- often 0 -- before it starts its client
    (#4718), and a dev client beside it would share that instance's one shared section."""
    import checkout_settings
    import win32_support
    return checkout_settings.bridge_instance() in win32_support.claimed_instances()


def client_pids():
    """The running acclient.exe pids this checkout may act on (usually 0 or 1): every client
    except another bridge instance's. With one checkout on the machine that is every client, as
    it always was; a client nobody accounts for (a manual launch) stays visible, so the launch
    and restart guards still see it.

    Raises OSError -- "unknown", which every caller already treats as a reason to refuse --
    while another instance is starting a client it has not yet named: its live lease has no
    client pid, or (a MattekarHost game before its bridge loads) its instance is claimed with
    neither a lease nor a live section. A client that is neither attributed nor provably not
    that one could be it."""
    pids = all_client_pids()
    if not pids:
        return pids
    import checkout_settings
    import credential_store
    import win32_support
    # One snapshot for every question: a handoff landing between two reads could otherwise
    # be missed by both (not yet bound in one, no longer unbound in the other).
    mine_instance = checkout_settings.bridge_instance()
    leases = credential_store.other_instance_leases()
    writers = win32_support.section_writers_by_instance()
    others = other_instance_client_pids(leases=leases, writers=writers)
    mine = [pid for pid in pids if pid not in others]
    starting = {instance for instance, data in leases.items() if not data.get("client_pid")}
    starting |= {instance for instance in win32_support.claimed_instances()
                 if instance != mine_instance and instance not in leases and not writers.get(instance)}
    starting = sorted(starting)
    if mine and starting:
        raise OSError(f"bridge instance(s) {starting} are starting a client that is not on record "
                      f"yet, so {mine} may be theirs; retry once that launch has finished")
    return mine


def pids_named(image):
    """Every running pid whose executable name is `image` (case-insensitive)."""
    image = image.lower()
    pids = []
    snap = _kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if not snap or snap == INVALID_HANDLE_VALUE:
        raise OSError(f"CreateToolhelp32Snapshot failed "
                      f"(err={ctypes.get_last_error()}) -- cannot enumerate "
                      "processes; treating as unknown, NOT as 'not running'")
    try:
        entry = _PROCESSENTRY32W()
        entry.dwSize = ctypes.sizeof(entry)
        ok = _kernel32.Process32FirstW(snap, ctypes.byref(entry))
        while ok:
            if entry.szExeFile.lower() == image:
                pids.append(int(entry.th32ProcessID))
            ok = _kernel32.Process32NextW(snap, ctypes.byref(entry))
    finally:
        _kernel32.CloseHandle(snap)
    return pids


def loaded_module_pids(module_name, pids=None):
    """Return client pids that currently have module_name loaded.

    This is the authoritative injected/ejected signal. Shared memory cannot be
    used for this check because another reader (including the editor) may keep
    the named section alive after acbridge.dll unloads.
    """
    if pids is None:
        pids = client_pids()
    wanted = module_name.lower()
    loaded = []
    for pid in pids:
        snap = _kernel32.CreateToolhelp32Snapshot(
            TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
        if not snap or snap == INVALID_HANDLE_VALUE:
            raise OSError(f"CreateToolhelp32Snapshot(modules) failed for pid "
                          f"{pid} (err={ctypes.get_last_error()})")
        try:
            entry = _MODULEENTRY32W()
            entry.dwSize = ctypes.sizeof(entry)
            ok = _kernel32.Module32FirstW(snap, ctypes.byref(entry))
            while ok:
                if entry.szModule.lower() == wanted:
                    loaded.append(pid)
                    break
                ok = _kernel32.Module32NextW(snap, ctypes.byref(entry))
        finally:
            _kernel32.CloseHandle(snap)
    return loaded


GW_OWNER = 4


def _pid_windows(pid, *, include_owned=False):
    """Every top-level (by default unowned) window belonging to pid, of ANY class, REGARDLESS
    of visibility. Raises OSError if the windows CANNOT be enumerated -- an empty
    list must mean "looked, found none", never "could not look" (see below).

    Visibility is deliberately NOT a filter, and this is the load-bearing part.
    The bridge hides the client's own window on purpose (AC_BRIDGE_HIDE=1 --
    achost.exe sets it for every hosted client; see bridge/src/window_hide.cpp and
    ADR 0006), and .NET's Process.MainWindowHandle reports 0 for a process whose
    top-level windows are all hidden. So "MainWindowHandle == 0" / "no visible
    window" is the NORMAL state of a healthy hosted client, not evidence of a
    zombie. A hidden window still pumps messages and still takes WM_CLOSE; keying
    anything destructive on visibility would force-exit a live client and lock the
    account. ac_login.py's _windows_for_pid skips the visibility filter for the
    same reason (its docstring records the same finding from the close path).

    The GW_OWNER filter is safe for the windowless proof even though it drops
    owned windows (e.g. a modal dialog owned by the game window): an owner chain
    must terminate in an UNOWNED window, and destroying an owner destroys the
    windows it owns -- so an owned window can never be the only thing a pid has.
    A dialog with no owner is itself unowned and is counted.

    NOTE what this does NOT see: message-only (HWND_MESSAGE) windows are never
    enumerated by EnumWindows. A live acclient owns several (OleMainThreadWndClass
    etc.). So an empty list does NOT prove "no message loop anywhere" -- it proves
    only that there is no window to WM_CLOSE, which is the claim the force-exit
    actually rests on."""
    hwnds = []

    def cb(hwnd, _):
        p = wintypes.DWORD()
        _user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value == pid and (include_owned or not _user32.GetWindow(hwnd, GW_OWNER)):
            hwnds.append(hwnd)
        return True

    # Fail UNKNOWN, never "windowless". EnumWindows only enumerates the calling
    # thread's desktop, and returns FALSE on error -- so a probe that cannot see
    # the client's desktop would otherwise return [] and read as a zombie, which
    # ARMS the force-exit against a perfectly healthy client. client_pids() takes
    # the same stance one function up ("treating as unknown, NOT as 'not
    # running'"); the dangerous default belongs here even more. Our callback never
    # returns FALSE, so a FALSE return with a real error code is always a failure.
    ctypes.set_last_error(0)
    ok = _user32.EnumWindows(_WNDENUMPROC(cb), 0)
    err = ctypes.get_last_error()
    if not ok and (err or include_owned):
        raise OSError(f"EnumWindows failed (err={err}) -- cannot enumerate windows "
                      f"for pid {pid}; treating as UNKNOWN, NOT as 'windowless'")
    return hwnds


def _same_session(pid):
    """True/False if pid is in OUR session, None if that cannot be determined.

    Guards the same hazard as the EnumWindows error check, but for the case where
    the API SUCCEEDS and honestly reports nothing: EnumWindows sees only the
    caller's desktop, so a client in another session (MCP server started as a
    service / scheduled task / PsExec -s) owns windows we simply cannot see and
    would read as windowless. Never conclude "windowless" across that boundary."""
    ours, theirs = wintypes.DWORD(), wintypes.DWORD()
    if not _kernel32.ProcessIdToSessionId(os.getpid(), ctypes.byref(ours)):
        return None
    if not _kernel32.ProcessIdToSessionId(pid, ctypes.byref(theirs)):
        return None
    return ours.value == theirs.value


def _game_window(hwnds):
    """The game window (WINDOW_CLASS) among hwnds, or None. Hidden counts."""
    for hwnd in hwnds:
        buf = ctypes.create_unicode_buffer(256)
        if _user32.GetClassNameW(hwnd, buf, 256) and buf.value == WINDOW_CLASS:
            return hwnd
    return None


def _is_input_method_window(hwnd):
    # Windows can create hidden text-input infrastructure alongside a bare MessageBox.
    # It has no game UI or session, so it does not disqualify an otherwise lone dialog.
    if _user32.IsWindowVisible(hwnd):
        return False
    name = ctypes.create_unicode_buffer(64)
    return (_user32.GetClassNameW(hwnd, name, 64) != 0
            and name.value in ("IME", "MSCTFIME UI", "CicLoaderWndClass"))


# A native message box ("Game Error" and the like). The client raises one from deep inside its
# frame (the display-reset path, re/offsets/display-reset.md), and it blocks that frame until
# it is answered: frames stop, CPU drops to 0, yet the window still answers messages, and a
# WM_CLOSE to the game window cannot act until the box is gone (#3937). A hidden client's box
# may be the only thing on screen that says so, or no one may see it at all.
DIALOG_CLASS = "#32770"


def _window_text(hwnd):
    text = ctypes.create_unicode_buffer(512)
    _user32.GetWindowTextW(hwnd, text, 512)
    return text.value


def _all_top_level_windows(pid):
    """Every top-level window of pid, OWNED ones included: a modal dialog is usually owned by
    the window it blocks (_pid_windows drops owned windows on purpose). Best effort: an
    enumeration error just returns what was found."""
    found = []

    def each(hwnd, _):
        owner = wintypes.DWORD()
        _user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            found.append(hwnd)
        return True

    _user32.EnumWindows(_WNDENUMPROC(each), 0)
    return found


def process_dialogs(pids):
    """The visible native dialogs (#32770) of `pids`: pid, hwnd, title, message (its static
    text) and buttons (their captions).

    GetWindowTextW reads another process's control only when the text is the control's own
    caption -- which a Static's is -- and it does so without sending that process a message,
    so a stuck client cannot block it (verified on a live "Game Error" dialog)."""
    dialogs = []
    for pid in pids:
        for hwnd in _all_top_level_windows(pid):
            name = ctypes.create_unicode_buffer(64)
            if not (_user32.IsWindowVisible(hwnd) and _user32.GetClassNameW(hwnd, name, 64)
                    and name.value == DIALOG_CLASS):
                continue
            lines = []
            buttons = []

            def child(child_hwnd, _):
                child_name = ctypes.create_unicode_buffer(64)
                _user32.GetClassNameW(child_hwnd, child_name, 64)
                if child_name.value == "Static" and _window_text(child_hwnd).strip():
                    lines.append(_window_text(child_hwnd).strip())
                elif child_name.value == "Button":
                    buttons.append(_window_text(child_hwnd).replace("&", "").strip())
                return True

            _user32.EnumChildWindows(hwnd, _WNDENUMPROC(child), 0)
            dialogs.append({"pid": pid, "hwnd": hwnd, "title": _window_text(hwnd),
                            "text": " ".join(lines), "buttons": buttons})
    return dialogs


def is_acknowledgement(dialog):
    """Whether closing the dialog only acknowledges it: its one button is OK (retail's
    "Game Error" box), so WM_CLOSE is that OK. Anything else -- a choice (Yes/No,
    Retry/Cancel) or a lone Cancel -- would take WM_CLOSE as a cancel answer, which is not
    ours to give."""
    return [button.upper() for button in dialog.get("buttons") or []] == ["OK"]


def describe_dialogs(dialogs):
    """'Title: text' for each dialog, joined for a one-line message."""
    return "; ".join(f"{d['title']}: {d['text']}" if d.get("text") else d["title"]
                     for d in dialogs)


def window_responds(hwnd, timeout_ms=1000):
    """Whether the window's thread answers a WM_NULL within `timeout_ms`. Not IsHungAppWindow:
    it reported a game hung for 20 s+ while its thread ticked and pumped messages (#6604)."""
    answer = ctypes.c_size_t(0)
    return bool(_user32.SendMessageTimeoutW(hwnd, _WM_NULL, 0, 0, _SMTO_BLOCK, timeout_ms,
                                            ctypes.byref(answer)))


def window_state(pid):
    """Window facts for ONE pid: whether it owns any top-level window at all,
    whether it owns the game window, and whether that window pumps messages.

    Bound to a pid on purpose. This replaced a global FindWindowW(WINDOW_CLASS,
    None), which matched the game window of ANY acclient -- so with two clients
    (or a dying one) it could describe a different process than the pid reported
    beside it, which is exactly how a zombie once read as healthy.

    ONE enumeration sweep, and every field is derived from it: two sweeps could
    straddle a window being created and report the contradictory (has_window=
    False, has_game_window=True), i.e. a false zombie during startup.

    has_window is None (not False) when the probe could not look, and
    window_responding is None -- never a vacuous True -- when there is no game
    window: with no message pump there is nothing for a hung-check to mean."""
    try:
        wins = _pid_windows(pid)
    except OSError as e:
        return {"has_window": None, "window_count": None, "has_game_window": None,
                "window_responding": None, "window_probe_error": str(e)}
    game = _game_window(wins)
    return {"has_window": bool(wins), "window_count": len(wins),
            "has_game_window": game is not None,
            "window_responding": None if game is None else window_responds(game),
            "dialogs": [{"title": d["title"], "text": d["text"], "buttons": d["buttons"]}
                        for d in process_dialogs([pid])]}


def _proc_cpu_seconds(pid):
    """Total user+kernel CPU seconds for pid, or None if unopenable."""
    PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
    h = _kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        return None
    try:
        times = (ctypes.c_ulonglong * 4)()  # creation, exit, kernel, user
        if not _kernel32.GetProcessTimes(h, ctypes.byref(times, 0),
                                         ctypes.byref(times, 8),
                                         ctypes.byref(times, 16),
                                         ctypes.byref(times, 24)):
            return None
        return (times[2] + times[3]) / 1e7  # 100ns units
    finally:
        _kernel32.CloseHandle(h)


# _proc_creation_time now lives in win32_support (imported at the top and re-exported
# here, so stack_tools.* callers are unchanged). The bridge's log reader needs the same
# (pid, creation_time) pairing and has to import on Linux for the CI harness job, which
# this module cannot do -- it binds WinDLL at import.


def _pin_process(pid):
    """Open a handle to pid and read its creation FILETIME, returning (handle, ct).
    Holding the handle PINS the pid: Windows will not recycle a PID while any handle
    to that process remains open, so the pid cannot become a DIFFERENT process for as
    long as the caller keeps the handle. This closes the check-then-use race an
    eject/inject would otherwise have (the process exiting and its pid being reused
    between the identity check and the pid-pinned tool). The caller MUST
    _kernel32.CloseHandle(handle) when done. Returns (None, None) if it cannot be
    opened/queried -- a live client that cannot be pinned must be treated as fail-closed."""
    if pid is None:
        return None, None
    PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
    h = _kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        return None, None
    times = (ctypes.c_ulonglong * 4)()  # creation, exit, kernel, user
    if not _kernel32.GetProcessTimes(h, ctypes.byref(times, 0),
                                     ctypes.byref(times, 8),
                                     ctypes.byref(times, 16),
                                     ctypes.byref(times, 24)):
        _kernel32.CloseHandle(h)
        return None, None
    return h, times[0]


def _ping(host, timeout_ms=1000):
    """ICMP reachability (the game port is UDP -- a TCP probe always fails).
    Windows ping exits 0 even on 'Destination host unreachable' (the router
    replied), so require an actual echo reply (TTL= in the output)."""
    r = subprocess.run(["ping", "-n", "1", "-w", str(timeout_ms), host],
                       stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       errors="replace", timeout=10)
    return r.returncode == 0 and "TTL=" in (r.stdout or "").upper()


def _run(cmd, timeout, cwd=ROOT, env=None, output_limit=2000, creationflags=0):
    """Run a step, returning (rc, tail-of-combined-output). env=None inherits the
    parent environment; pass a dict to override it (e.g. to inject credentials).

    stdin=DEVNULL keeps the child off this process's stdin. A stdin that is a
    synchronous pipe with a blocking ReadFile pending on it (an MCP stdio transport,
    awaiting the next request) hangs a child that inherits it during Python interpreter
    startup -- Py_InitializeFromConfig does an lseek on fd0 (SetFilePointerEx ->
    NtQueryInformationFile), and on a synchronous file object that call SERIALIZES
    behind the pending read until it completes. The MCP processes now keep their
    transport off the standard handles (mcp/private_stdio.py, #4865); DEVNULL keeps
    this safe under any other host that reads its stdin that way. (Children of this
    child -- acclient, acinject -- then inherit DEVNULL too.)"""
    def _text(x):
        if x is None:
            return ""
        return x if isinstance(x, str) else x.decode("utf-8", errors="replace")
    process = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, text=True, errors="replace", cwd=cwd,
                               env=env, creationflags=creationflags)
    try:
        stdout, stderr = process.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        process.kill()
        note = f"\n<timed out after {timeout:g}s>"
        # subprocess.run would now wait, without limit, for the pipes to close. A process
        # the step started that outlives it (a pool worker, #3900) holds them open, so the
        # caller would hang well past its timeout. Read what arrives in a short grace and
        # then give up on the pipes; their reader threads are daemons.
        try:
            stdout, stderr = process.communicate(timeout=_TIMEOUT_DRAIN_SECONDS)
        except subprocess.TimeoutExpired as held:
            process.wait()
            # Whatever was captured so far (POSIX keeps it; Windows reads only at EOF).
            partial = _text(held.stdout) + _text(held.stderr)
            return None, (partial[-output_limit:] + note + "\n<output cut short: a process the "
                          "step started still holds its output pipe>")
        return None, ((stdout or "") + (stderr or ""))[-output_limit:] + note
    except BaseException:
        process.kill()
        process.wait()
        raise
    return process.returncode, ((stdout or "") + (stderr or ""))[-output_limit:]
