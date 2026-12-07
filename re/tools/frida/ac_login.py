#!/usr/bin/env python3
"""Fully autonomous launch + enter-world for the AC client (no manual GUI, no
physical-cursor hijack). Frida-free (ADR 0009 P4): in-world detection is a native
ReadProcessMemory probe (ac_worldstate), process control is native Win32.

Pipeline:
  1. gracefully close any running client (WM_CLOSE) AND confirm it exits before
     relaunching (a still-connected client locks the account server-side),
  2. launch acclient.exe with -user <char> (connects + pre-selects the character),
   3. wait for the native roster, with one graceful retry for a silent cookie
      exchange, then inject acbridge.dll and wait for its roster snapshot,
  4. enter the world through the ADR 0020 pre-world mailbox -- the bridge runs the
     client-owned SelectCharacter + EnterGame from its EndScene pump. This is the
     real, versioned entry path; it replaced the old character-list mouse
     double-click, which only ever entered whatever the client already had
     selected and could not actually choose a character (see
     re/offsets/pre-world-character-flow.md),
  5. confirm in-world natively (ac_worldstate reads CObjectMaint for a player-range
     GUID in the object table -- no frida, no injected agent).

--character <name> enters that exact enter-eligible roster identity; with none
given, the currently-selected character is entered (the "last selected" default).
--preworld stops at step 3 (character list), entering nothing. Entering the world
now requires the bridge (--bridge), because the mailbox is the only entry path.

Config via env:
  AC_ACCOUNT, AC_PASSWORD, AC_CHAR are REQUIRED -- no default, so a run with a
  forgotten env var fails fast instead of silently logging into the wrong account.
  AC_EXE, AC_SERVER are optional (LAN-emulator defaults).
"""
import argparse
import ctypes
import os
import subprocess
import sys
import time
from ctypes import wintypes

import ac_intro_skip  # native intro-movie skip at the launch boundary (same dir)
import ac_worldstate  # native in-world probe (same dir; replaces ac_inspect.js)

CREATE_NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0x08000000)

# ---- config (AC_ACCOUNT/AC_PASSWORD/AC_CHAR required -- no default; wrong-account
# mixups happened when a run silently fell back to a placeholder) ----
def _require_env(name):
    val = os.environ.get(name)
    if not val:
        sys.exit(f"{name} is required (no default) -- set it explicitly, e.g. "
                  f"AC_ACCOUNT=... AC_PASSWORD=... AC_CHAR=... python {sys.argv[0]}")
    return val

EXE = os.environ.get("AC_EXE", r"C:\Turbine\Asheron's Call\acclient.exe")
CWD = os.path.dirname(EXE)
SERVER = os.environ.get("AC_SERVER", "127.0.0.1:9000")  # launch_client always passes it


def login_config():
    """(character, client args) from the environment, exiting when a credential is missing.

    Read by main() before it closes or launches anything, never at import: the stack and its
    tests import this module for its process helpers (client_pids, reserve_instance) with
    credentials that live in a profile, not the environment (#4746)."""
    account = _require_env("AC_ACCOUNT")
    password = _require_env("AC_PASSWORD")
    character = _require_env("AC_CHAR")
    # -rodat on makes acclient open the .dat files READ-ONLY. This matters for Decal:
    # decaldat.dll opens the SAME dats read-WRITE, and with -rodat off acclient's own
    # read-write handle collides with Decal's, so Decal's cDatLibrary::load throws
    # ("Unknown exception" -- the classic dat-load error box). With -rodat on acclient
    # holds the dats read-only, Decal gets its write handle, and it loads. Verified live:
    # -rodat on + Decal reaches in-world with no error; the dats stay structurally valid.
    # (Do NOT chmod the dats read-only to "protect" them -- Decal REQUIRES write access and
    # reproduces the same crash if denied. Keep this "on".)
    return character, ["-a", account, "-v", password, "-h", SERVER, "-rodat", "on",
                       "-user", character]


WINDOW_CLASS = "Turbine Device Class"   # the visible D3D game window
PROC = "acclient.exe"
HERE = os.path.dirname(os.path.abspath(__file__))

# Optional Decal + bridge injection (--decal / --bridge). acinject.exe is our own
# 32-bit native injector (ADR 0006); Decal is brought up by loading its Inject.dll
# and then calling its DecalStartup export (LoadLibrary alone runs DllMain but not
# the plugin-container boot -- see acinject --call).
ACINJECT = os.path.normpath(os.path.join(HERE, "..", "..", "..", "bridge", "Release", "acinject.exe"))
BRIDGE_DLL = os.path.normpath(os.path.join(HERE, "..", "..", "..", "bridge", "Release", "acbridge.dll"))

# Decal's registry home (32-bit hive). The installer writes AgentPath (install dir)
# and PortalPath (the client install Decal was configured against). Use the
# canonical key name + KEY_WOW64_32KEY rather than spelling out WOW6432Node:
# a 32-bit Python would get the literal path re-redirected by the WOW64
# registry reflector (WOW6432Node\WOW6432Node\...) and miss the key.
DECAL_REG_KEY = r"SOFTWARE\Decal\Agent"


def _decal_reg_value(name):
    """Read a string value from Decal's HKLM agent key (32-bit view, correct
    from both 32- and 64-bit Python); None if absent."""
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, DECAL_REG_KEY, 0,
                            winreg.KEY_READ | winreg.KEY_WOW64_32KEY) as k:
            val, _ = winreg.QueryValueEx(k, name)
            return val
    except OSError:
        return None


def decal_inject_path():
    """Resolve Decal's Inject.dll: AC_DECAL_INJECT env override, else the install
    dir from the registry (AgentPath), else the stock install location."""
    env = os.environ.get("AC_DECAL_INJECT")
    if env:
        return env
    agent = _decal_reg_value("AgentPath")
    if agent:
        return os.path.join(agent, "Inject.dll")
    return r"C:\Program Files (x86)\Decal 3.0\Inject.dll"


def decal_preflight(inject_dll):
    """Verify everything the suspended-launch Decal injection needs BEFORE the
    client is created. Each of these otherwise fails silently inside the remote
    LoadLibraryW and surfaces only as acinject's opaque 'Inject.dll not present in
    target after LoadLibraryW'. Returns a list of fatal error strings (empty = go)."""
    errors = []

    # 1) Decal install / Inject.dll present.
    if not os.path.isfile(inject_dll):
        agent = _decal_reg_value("AgentPath")
        if agent is None and not os.environ.get("AC_DECAL_INJECT"):
            errors.append(
                "Decal does not appear to be installed: registry key "
                f"HKLM\\{DECAL_REG_KEY} not found and no AC_DECAL_INJECT override. "
                "Install Decal 3.0 (https://www.decaldev.com/) or set AC_DECAL_INJECT.")
        else:
            errors.append(
                f"Decal Inject.dll not found: {inject_dll}\n"
                "  (resolved from AC_DECAL_INJECT / registry AgentPath -- reinstall "
                "Decal or fix the override)")

    # 2) d3dx9_30.dll in SysWOW64. Inject.dll statically imports this legacy
    # June-2006 D3DX (never shipped with Windows); if it is missing, the remote
    # LoadLibraryW fails import resolution inside the client with no error we can
    # see. PATH does not help -- the 32-bit loader resolves it from SysWOW64.
    syswow64 = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "SysWOW64")
    d3dx = os.path.join(syswow64, "d3dx9_30.dll")
    if not os.path.isfile(d3dx):
        errors.append(
            f"{d3dx} is missing. Decal's Inject.dll statically imports this legacy "
            "D3DX DLL, so injection will fail silently inside the client.\n"
            "  Fix: install the DirectX End-User Runtime (June 2010), "
            "https://www.microsoft.com/en-us/download/details.aspx?id=8109")

    return errors


def decal_portal_warning(client_exe):
    """Non-fatal: warn when Decal's configured PortalPath is a different install
    than the client we are about to launch (plugins may misbehave)."""
    portal = _decal_reg_value("PortalPath")
    if not portal:
        return None
    want = os.path.normcase(os.path.normpath(os.path.dirname(client_exe)))
    got = os.path.normcase(os.path.normpath(portal))
    if got != want:
        return (f"Decal PortalPath ({portal}) does not match the client install "
                f"({os.path.dirname(client_exe)}) -- Decal plugins may not load "
                "correctly. Fix it in Decal's agent (DenAgent) options.")
    return None

# ---- Win32 (declare argtypes so 64-bit Python doesn't truncate HWND/LPARAM) ---
user32 = ctypes.WinDLL("user32", use_last_error=True)
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumWindows.argtypes = [WNDENUMPROC, wintypes.LPARAM]
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetClassNameW.restype = ctypes.c_int
user32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
user32.GetWindow.restype = wintypes.HWND
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.PostMessageW.restype = wintypes.BOOL

GW_OWNER = 4
WM_CLOSE = 0x0010

# Native process enumeration (toolhelp) -- replaces the old `powershell Get-Process`.
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
TH32CS_SNAPPROCESS = 0x00000002
ERROR_NO_MORE_FILES = 18   # the normal end of a toolhelp walk
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD), ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
                ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", ctypes.c_long),
                ("dwFlags", wintypes.DWORD), ("szExeFile", ctypes.c_wchar * 260)]


kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
kernel32.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
kernel32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
kernel32.WaitForSingleObject.restype = wintypes.DWORD
SYNCHRONIZE = 0x00100000
WAIT_OBJECT_0 = 0
ACCOUNT_COOLDOWN_SECONDS = 5.0


def _stack():
    """The stack modules (stdlib + ctypes), for the bridge-instance and lease helpers."""
    stack_dir = os.path.normpath(os.path.join(HERE, "..", "..", "..", "stack"))
    if stack_dir not in sys.path:
        sys.path.insert(0, stack_dir)


def client_pids(strict=False):
    """PIDs of the running acclient.exe processes this checkout may act on: every client except
    another bridge instance's (#4718; stack_process.other_instance_client_pids), so a second
    checkout's client is never closed or counted here. Native toolhelp snapshot.

    A failed snapshot returns [] by default, which is what the close/poll paths
    want: they retry, and "cannot tell yet" is not worth aborting on. `strict=True`
    raises instead, for the one caller where an unreadable process list must NOT
    read as "nothing running" -- the pre-launch refusal, where failing open would
    start a second login and disconnect a live session.
    """
    pids = []
    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if not snap or snap == INVALID_HANDLE_VALUE:
        if strict:
            raise OSError("CreateToolhelp32Snapshot failed -- cannot enumerate "
                          "processes; treating as UNKNOWN, not as 'none running'")
        return pids
    try:
        e = PROCESSENTRY32W()
        e.dwSize = ctypes.sizeof(PROCESSENTRY32W)
        ctypes.set_last_error(0)
        ok = kernel32.Process32FirstW(snap, ctypes.byref(e))
        if not ok and strict:
            # A snapshot that opens but will not walk is still "unknown", and in
            # strict mode unknown must never be reported as "nothing running".
            raise OSError(f"Process32FirstW failed (err={ctypes.get_last_error()}) "
                          "-- cannot enumerate processes; treating as UNKNOWN")
        while ok:
            if e.szExeFile.lower() == PROC.lower():
                pids.append(e.th32ProcessID)
            ctypes.set_last_error(0)
            ok = kernel32.Process32NextW(snap, ctypes.byref(e))
        if strict:
            err = ctypes.get_last_error()
            if err not in (0, ERROR_NO_MORE_FILES):
                # The loop ends on the first false, which is normally just the end
                # of the list. Any OTHER error means the walk was cut short, so the
                # list is partial -- and a partial list can miss the one client the
                # refusal exists to find.
                raise OSError(f"Process32NextW failed (err={err}) -- process "
                              "enumeration ended early; treating as UNKNOWN")
    finally:
        kernel32.CloseHandle(snap)
    if not pids:
        return pids
    # Which of them are this checkout's is the stack's one rule (stack_process.client_pids):
    # other instances' clients are left out, and a client that could be another instance's
    # starting one makes the answer unknown.
    try:
        _stack()
        import stack_process
        return stack_process.client_pids()
    except Exception as exc:  # noqa: BLE001 -- unknown ownership is never "ours" nor "none"
        if strict:
            raise OSError(f"cannot tell which clients belong to another checkout ({exc}); "
                          "treating as UNKNOWN") from exc
        # The poll paths retry; reporting every client would let a close reach another
        # checkout's, so report none and let the strict callers decide.
        return []


def record_client_in_lease(pid):
    """Write the new client's pid into the launching instance's lease the moment it exists, when
    the MCP launcher handed over its lease token (#4718). Until then the client belongs to no
    instance on record, and another checkout would count it as a stray one it may act on."""
    token = os.environ.get("MATTEKAR_CLIENT_LEASE_TOKEN")
    if not token:
        return True
    try:
        _stack()
        import credential_store
        what = "acclient-starting" if pid else "launch_client-retrying"
        if credential_store.transfer_client_lease(token, pid, what=what):
            return True
        print("  note: the client slot's lease was not ours to update")
    except Exception as exc:  # noqa: BLE001 -- the launcher re-records it after login
        print(f"  note: could not record the client in its lease yet ({exc})")
    return False


ERROR_ALREADY_EXISTS = 183
kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.LPCWSTR]
kernel32.CreateMutexW.restype = wintypes.HANDLE


def reserve_instance():
    """Claim this checkout's bridge instance BEFORE its client exists and hold the claim until this
    script exits (#4718). The bridge takes the same claim when it loads at the character list;
    until then nothing else would hold it, and MattekarHost, which takes the first free instance,
    could take ours meanwhile and share its shared section. Created the way the bridge creates it
    (AcBridgeInstance_Open: Global, else Local). Returns (handle, None), or (None, reason) when the
    instance is already claimed -- by someone else, since our client does not exist yet -- or the
    claim cannot be made."""
    _stack()
    import checkout_settings
    import win32_support
    instance = checkout_settings.bridge_instance()
    for scope in ("Global", "Local"):
        name = win32_support.CLAIM_NAME_TEMPLATE.format(
            scope=scope, version=win32_support.LAYOUT_VERSION, instance=instance)
        ctypes.set_last_error(0)
        handle = kernel32.CreateMutexW(None, False, name)
        if handle:
            if ctypes.get_last_error() == ERROR_ALREADY_EXISTS:
                kernel32.CloseHandle(handle)
                return None, (f"bridge instance {instance} is already claimed by another process "
                              "(a MattekarHost game, or another checkout set to the same instance)")
            # The client (plain launch or acinject --launch) inherits this environment, so its
            # bridge opens the instance reserved here even when ac_login runs from a terminal.
            os.environ[checkout_settings.INSTANCE_ENV] = str(instance)
            return handle, None
    return None, f"could not claim bridge instance {instance} (err {ctypes.get_last_error()})"


def _windows_for_pid(pid):
    """Top-level (no-owner) windows for pid, used to WM_CLOSE the client. Deliberately
    does NOT require IsWindowVisible: at close time the main frame can be transiently
    hidden (patcher/splash/minimized) yet still needs the close, or graceful_close would
    time out and main() would refuse to relaunch -- the exact account-lock we avoid."""
    hwnds = []

    def cb(hwnd, _):
        p = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value == pid and not user32.GetWindow(hwnd, GW_OWNER):
            hwnds.append(hwnd)
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return hwnds


def find_game_window(pid, include_hidden=False):
    """Return the visible top-level game window (class WINDOW_CLASS, no owner)
    for pid -- deterministic, never a hidden helper or unrelated window.
    include_hidden also accepts it hidden: a hidden launch never shows it (#1939)."""
    found = []

    def cb(hwnd, _):
        p = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        visible = include_hidden or user32.IsWindowVisible(hwnd)
        if p.value == pid and visible and not user32.GetWindow(hwnd, GW_OWNER):
            buf = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, buf, 256)
            if buf.value == WINDOW_CLASS:
                found.append(hwnd)
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found[0] if found else None


def enter_world_via_bridge(character):
    """Drive the ADR 0020 pre-world ENTER (client-owned SelectCharacter +
    EnterGame) through the injected bridge's operation mailbox.

    The mailbox operation logic is owned by stack/ac_preworld.py and its exact
    shared-memory offset math by stack/protocol_layout.py -- the single source of
    truth for the protocol layout -- so this reuses that logic rather than
    re-deriving the fragile offset chain here. Importing it is side-effect-free: its
    shared-memory reader opens lazily. The bridge (32-bit, in acclient) consumes
    what this (64-bit Python) writes; no frida and no same-process constraint."""
    stack_dir = os.path.normpath(os.path.join(HERE, "..", "..", "..", "stack"))
    if stack_dir not in sys.path:
        sys.path.insert(0, stack_dir)
    import ac_preworld  # deferred: only in-world logins need it
    return ac_preworld.preworld_enter_operation_logic(character)


def clients_running():
    return len(client_pids()) > 0


def graceful_close(timeout=20):
    """WM_CLOSE every client's top-level window, then CONFIRM all exit before returning.
    Returns True if none remain. Native (no PowerShell). Never task-kills (that locks the
    account server-side). Only this checkout's clients: another bridge instance's is never
    closed, and when ownership cannot be told nothing is closed and this reports failure."""
    try:
        pids = client_pids(strict=True)
    except OSError as exc:
        print(f"  {exc}")
        return False
    if not pids:
        return True
    for pid in pids:
        for hwnd in _windows_for_pid(pid):
            user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
    deadline = time.time() + timeout
    while time.time() < deadline:
        if not client_pids():
            return True
        time.sleep(1)
    return False


def display_adapter_count():
    """The Direct3D 9 adapters this session has now: what the client's device creation sees.

    0 in a disconnected RDP session, where the client fails to create its device and exits
    (re/offsets/display-reset.md); there is nothing to do but wait for a display.
    """
    d3d9 = ctypes.WinDLL("d3d9")
    d3d9.Direct3DCreate9.restype = ctypes.c_void_p
    d3d9.Direct3DCreate9.argtypes = [ctypes.c_uint]
    direct3d = d3d9.Direct3DCreate9(32)  # D3D_SDK_VERSION
    if not direct3d:
        return 0
    vtable = ctypes.cast(ctypes.cast(direct3d, ctypes.POINTER(ctypes.c_void_p))[0],
                         ctypes.POINTER(ctypes.c_void_p))
    # IDirect3D9: IUnknown's three slots, RegisterSoftwareDevice, then GetAdapterCount.
    get_adapter_count = ctypes.WINFUNCTYPE(ctypes.c_uint, ctypes.c_void_p)(vtable[4])
    release = ctypes.WINFUNCTYPE(ctypes.c_ulong, ctypes.c_void_p)(vtable[2])
    count = get_adapter_count(direct3d)
    release(direct3d)
    return count


DISPLAY_SETTLE_S = 3.0  # an RDP connect's adapter appears ~1 s before devices can be created


class _WTSINFOW(ctypes.Structure):
    _fields_ = [("State", ctypes.c_int), ("SessionId", wintypes.DWORD),
                ("IncomingBytes", wintypes.DWORD), ("OutgoingBytes", wintypes.DWORD),
                ("IncomingFrames", wintypes.DWORD), ("OutgoingFrames", wintypes.DWORD),
                ("IncomingCompressedBytes", wintypes.DWORD), ("OutgoingCompressedBytes", wintypes.DWORD),
                ("WinStationName", ctypes.c_wchar * 32), ("Domain", ctypes.c_wchar * 17),
                ("UserName", ctypes.c_wchar * 21), ("ConnectTime", ctypes.c_longlong),
                ("DisconnectTime", ctypes.c_longlong), ("LastInputTime", ctypes.c_longlong),
                ("LogonTime", ctypes.c_longlong), ("CurrentTime", ctypes.c_longlong)]


def seconds_since_session_connect():
    """Seconds since this session last connected (an RDP connect or reconnect, or the console
    logon); infinity when Windows does not say, which counts as settled."""
    wtsapi = ctypes.WinDLL("wtsapi32")
    buffer = ctypes.c_void_p()
    size = wintypes.DWORD()
    # WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfo (24)
    if not wtsapi.WTSQuerySessionInformationW(None, wintypes.DWORD(0xFFFFFFFF), 24,
                                              ctypes.byref(buffer), ctypes.byref(size)) or not buffer:
        return float("inf")
    try:
        info = ctypes.cast(buffer, ctypes.POINTER(_WTSINFOW)).contents
        return max(0, info.CurrentTime - info.ConnectTime) / 1e7  # 100 ns units
    finally:
        wtsapi.WTSFreeMemory(buffer)


def display_ready():
    """A client can create its device now: an adapter, and the session connected long enough ago."""
    return display_adapter_count() > 0 and seconds_since_session_connect() >= DISPLAY_SETTLE_S


def wait_for_display(timeout):
    """True once display_ready, False if it is not within timeout."""
    if display_ready():
        return True
    print("  waiting for a display: this session has no display adapter (a "
          "disconnected RDP session?) -- the client cannot start without one")
    deadline = time.time() + timeout
    while time.time() < deadline:
        time.sleep(0.5)
        if display_ready():
            print("  a display appeared; launching")
            return True
    return False


def _run_acinject_command(cmd):
    """Capture injector output without opening the user's default terminal."""
    return subprocess.run(cmd, capture_output=True, text=True,
                          creationflags=CREATE_NO_WINDOW)


def acinject(pid, dll, call=None):
    """Run our native injector against a pid. Returns True on success (rc 0)."""
    if not os.path.exists(ACINJECT):
        print(f"  acinject.exe not found: {ACINJECT}\n  build it: msbuild "
              f"bridge\\acinject.vcxproj /p:Configuration=Release /p:Platform=Win32")
        return False
    if not os.path.exists(dll):
        print(f"  DLL not found: {dll}")
        return False
    cmd = [ACINJECT, "--dll", dll, "--pid", str(pid)]
    if call:
        cmd += ["--call", call]
    r = _run_acinject_command(cmd)
    out = (r.stdout or "") + (r.stderr or "")
    print("  " + out.strip().replace("\n", "\n  "))
    return r.returncode == 0


_INSTANCE_RESERVATION = None  # reserve_instance()'s claim, held for this process's life


def _can_start_client(decal):
    # Final gate, as close to process creation as this script can get (after the
    # display wait, which can take minutes). The MCP
    # wrapper already refuses an unmanaged client twice, but its last look was a
    # process spawn ago, and --no-close alone does NOT make a late arrival
    # harmless: a second login for the SAME account disconnects the first
    # session server-side, and two clients of one bridge instance contend for
    # its one shared section. Neither is a client we may end, so refuse instead
    # of launching beside it. (Another checkout's client, on its own instance,
    # is not counted here: client_pids leaves it out, #4718.)
    try:
        late = client_pids(strict=True)
    except OSError as exc:
        # Fail CLOSED. An unreadable process list is "unknown", and launching
        # on unknown is exactly the case that ends someone's session.
        print(f"ERROR: {exc} -- refusing to launch with --refuse-if-running set.")
        return False
    if late:
        print(f"ERROR: {PROC} is already running {late} and --refuse-if-running "
              "was passed -- refusing to start a second client. Close it "
              "deliberately (restart_client) and try again.")
        return False
    # Another checkout's client with no lease naming its account (#4718): logging in
    # could repeat that account and end its session. Checked here, after the display
    # wait, so a client that started meanwhile is seen too.
    try:
        _stack()
        import stack_process
        unaccounted = (stack_process.foreign_clients_without_lease()
                       + [f"instance {n} (claimed, starting)"
                          for n in stack_process.foreign_claims_without_lease()])
    except Exception as exc:  # noqa: BLE001 -- unknown accounts are refused, never assumed
        print(f"ERROR: cannot tell which accounts other checkouts' clients use ({exc}) -- "
              "refusing to launch with --refuse-if-running set.")
        return False
    if unaccounted:
        print(f"ERROR: another bridge instance's client {unaccounted} has no client lease "
              "on record, so its account is unknown -- refusing to log in beside it.")
        return False
    if decal:
        # Honest limit: the Decal path hands the real CreateProcessW to
        # acinject --launch, so this check is one process spawn away from the
        # boundary rather than adjacent to it. The window is wider here than on
        # the plain path. Not closed, because closing it means teaching
        # acinject.exe the same flag and rebuilding it, which is more machinery
        # than an opt-in path guarding a local test account is worth.
        print("  note: --decal launches via acinject, so this check is not at "
              "the process-creation boundary; the race window is wider.")

    return True


def _start_client(decal_dll, client_args, started_hidden):
    proc = None
    if decal_dll:
        # Decal MUST be injected at process creation -- injecting later boots only
        # Decal's native core and misses the managed plugin layer (no CLR/Virindi).
        # acinject --launch does CreateProcess(SUSPENDED) -> inject -> DecalStartup
        # -> resume, mirroring ThwargLauncher's injector.dll.
        print(f"  suspended-launch + Decal ({decal_dll}) at creation ...")
        cmdline = subprocess.list2cmdline([EXE] + client_args)
        r = _run_acinject_command(
            [ACINJECT, "--launch", cmdline, "--cwd", CWD,
             "--dll", decal_dll, "--call", "DecalStartup"])
        print("  " + ((r.stdout or "") + (r.stderr or "")).strip().replace("\n", "\n  "))
        pid = None
        for line in (r.stdout or "").splitlines():
            s = line.strip()
            if s.startswith("PID="):
                try:
                    pid = int(s[4:])
                except ValueError:
                    pass  # malformed line -> treated as "no PID" below
        if not pid:
            print("ERROR: suspended-launch did not report a PID")
            return None, None
        record_client_in_lease(pid)
        # acinject resumes the client even when injection failed (never leave it
        # suspended), so a PID can appear on a FAILED launch. Surface that: a nonzero
        # rc means Decal did not fully inject -- the client is Decal-less.
        if r.returncode != 0:
            print(f"  WARNING: acinject exited {r.returncode} -- Decal may NOT be fully "
                  f"injected; the client is running but plugins likely did not load")
    else:
        # CREATE_SUSPENDED so the intro-movie patch lands before the client executes an
        # instruction -- gmIntroUI's constructor reads that branch during startup (see
        # ac_intro_skip). The resume is in a finally: a client left suspended here would
        # pin the dats and wedge the next launch. (The --decal path above gets the same
        # patches inside acinject --launch, which is already a suspended launch.)
        proc = subprocess.Popen([EXE] + client_args, cwd=CWD,
                                creationflags=0x00000008 | 0x00000004)  # DETACHED|SUSPENDED
        pid = proc.pid
        record_client_in_lease(pid)
        preparation_error = None
        try:
            print(f"  intro movies: {ac_intro_skip.skip_intro_movies(pid)}")
            # Windowed whatever UserPreferences.ini says: a fullscreen-exclusive client
            # cannot run hidden (#1937). Same timing as the intro skip.
            print(f"  display mode: {ac_intro_skip.force_windowed(pid)}")
            # Read-only DATs shared for reading and writing, as MattekarHost's clients open
            # them (#4238): a dev client must not lock a game running beside it out of the
            # files, nor be locked out by a client holding them read/write.
            print(f"  DAT files: {ac_intro_skip.share_dats(pid)}")
            # And start beside another checkout's client (#4718): no "already running" dialog,
            # its own UDP port. The --decal path gets the same from acinject --launch.
            print(f"  second client: {ac_intro_skip.allow_second_client(pid)}")
            print(f"  cookie confirmation: {ac_intro_skip.keep_cookie_retries(pid)}")
            # A hidden launch (AC_BRIDGE_HIDE=1, inherited by the client) never shows the
            # window before the bridge can hide it (#1939); a visible launch is left alone.
            if started_hidden:
                start, style = ac_intro_skip.start_hidden(pid)
                print(f"  startup window: {start}")
                print(f"  presentation style: {style}")
        except ac_intro_skip.UnsafeCodePatch as exc:
            preparation_error = str(exc)
        finally:
            resumed = preparation_error is None and ac_intro_skip.resume_process(pid)
        if not resumed:
            reason = preparation_error or "could not resume the suspended client"
            print(f"ERROR: {reason} -- terminating the never-started client "
                  "(it never ran, so no session or account lock is at stake)")
            proc.kill()
            # kill() only REQUESTS termination. Reap it before returning: a child still
            # winding down holds the dats, and the next launch would trip over it.
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                print("WARNING: the terminated client has not exited yet -- it may still "
                      "hold the dats against the next launch")
            return None, None
    return pid, proc


def _in_world_or_dead(pid, proc):
    """(res, dead): res is the ac_worldstate dict when readable (None if not
    ready yet), dead is True once the client has exited. Native
    ReadProcessMemory -- no frida, no injected agent. OpenProcess can briefly
    fail right after launch, which reads as (None, False) so callers retry;
    it also covers the proc-is-None (--decal) path where poll() can't see a
    death, by asking the OS whether the pid is still running."""
    if proc is not None and proc.poll() is not None:
        return None, True
    try:
        return ac_worldstate.player_present(pid), False
    except OSError:
        return None, pid not in client_pids()


def _wait_for_entry(pid, proc, bridge, started_hidden, deadline):
    from preworld_startup import wait_for_startup

    def observe():
        player, dead = _in_world_or_dead(pid, proc)
        if dead:
            return "exited", None
        if player and player["inWorld"]:
            return "in-world", player
        phase = ac_worldstate.startup_phase(pid) if bridge else "ready"
        if phase == "ready" and not find_game_window(pid, include_hidden=started_hidden):
            phase = "waiting"
        return phase, None

    return wait_for_startup(observe, deadline)


def _close_for_startup_retry(pid, deadline):
    """Wait on the process we launched and close its own game window."""
    from stack_process import is_acknowledgement, process_dialogs

    process = kernel32.OpenProcess(SYNCHRONIZE, False, pid)
    if not process:
        return False
    try:
        if kernel32.WaitForSingleObject(process, 0) == WAIT_OBJECT_0:
            return True
        hwnd = find_game_window(pid, include_hidden=True)
        if not hwnd or not user32.PostMessageW(hwnd, WM_CLOSE, 0, 0):
            return False
        close_deadline = min(deadline, time.monotonic() + 30.0)
        while (remaining := close_deadline - time.monotonic()) > 0:
            # An acknowledgement can hold the game frame that handles WM_CLOSE.
            for dialog in process_dialogs([pid]):
                if is_acknowledgement(dialog):
                    user32.PostMessageW(dialog["hwnd"], WM_CLOSE, 0, 0)
            if kernel32.WaitForSingleObject(process, int(min(0.5, remaining) * 1000)) == WAIT_OBJECT_0:
                return True
        return False
    finally:
        kernel32.CloseHandle(process)


def _launch_until_ready(args, decal_dll, client_args, started_hidden):
    from preworld_startup import STALL_ERROR_PREFIX, STALL_SECONDS

    deadline = time.monotonic() + args.timeout
    for attempt in range(2):
        if (args.refuse_if_running or attempt) and not _can_start_client(args.decal):
            return None, None, None, 2
        pid, proc = _start_client(decal_dll, client_args, started_hidden)
        if not pid:
            return None, None, None, 1
        phase, player = _wait_for_entry(pid, proc, args.bridge, started_hidden, deadline)
        if attempt:
            print("Retried retail startup once after a silent cookie exchange.")
        if phase in ("ready", "in-world"):
            return pid, proc, player, 0
        if phase != "stalled":
            reasons = {
                "exited": "client exited during startup",
                "disconnected": "retail disconnected before the character roster",
                "timeout": ("timed out waiting for the native character roster" if args.bridge
                            else "timed out before the retail game window appeared"),
            }
            print(f"ERROR: {reasons[phase]}")
            break
        why = (f"{STALL_ERROR_PREFIX} retail awaited cookie confirmation for "
               f"{STALL_SECONDS:.0f}s without sequenced startup traffic (pid {pid})")
        if attempt or time.monotonic() + ACCOUNT_COOLDOWN_SECONDS >= deadline:
            print(f"ERROR: {why}")
            break
        # Keep the launcher lease across the gap between the first and second process.
        if not record_client_in_lease(None):
            print(f"ERROR: {why}; could not retain the client slot for a safe retry")
            break
        print(f"  {why}; closing this client before one retry")
        if not _close_for_startup_retry(pid, deadline - ACCOUNT_COOLDOWN_SECONDS):
            record_client_in_lease(pid)
            print(f"ERROR: {why}; client did not confirm a graceful exit")
            break
        time.sleep(ACCOUNT_COOLDOWN_SECONDS)
        if time.monotonic() >= deadline:
            print(f"ERROR: {why}; startup deadline expired during the retry cooldown")
            break
    return None, None, None, 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-close", action="store_true", help="don't close an existing client first")
    ap.add_argument("--refuse-if-running", action="store_true",
                    help="abort if any acclient is running when we are about to "
                         "launch (the MCP wrapper passes this: it must never start "
                         "a client beside, or in place of, a session it did not open)")
    ap.add_argument("--timeout", type=float, default=150.0)
    ap.add_argument("--decal", action="store_true",
                    help="inject Decal (Inject.dll + DecalStartup) right after launch")
    ap.add_argument("--bridge", action="store_true",
                    help="inject acbridge.dll once the requested entry point is ready")
    ap.add_argument("--preworld", action="store_true",
                    help="stop at the native character list without entering the world")
    ap.add_argument("--character", default=None,
                    help="enter this exact enter-eligible roster character (a "
                         "leading '+' may be omitted, case-insensitive); default "
                         "is the currently-selected character")
    args = ap.parse_args()
    # Credentials first: a missing one exits here, before any client is closed or started.
    character, client_args = login_config()

    # Entering the world goes through the bridge mailbox, which needs the bridge
    # injected; the character-list mouse path is gone. Reject an enter launch with
    # no --bridge HERE, before we close/launch anything -- catching it later would
    # authenticate a client and then bail, leaving a live session behind.
    if not args.preworld and not args.bridge:
        print("ERROR: entering the world requires the bridge (--bridge) -- the "
              "character-list mouse path was removed. Pass --bridge to enter, or "
              "--preworld to stop at the character list.")
        return 2

    decal_dll = None
    if args.decal:
        # Preflight BEFORE touching the client: a broken Decal setup would otherwise
        # surface only as acinject's opaque "Inject.dll not present in target after
        # LoadLibraryW" -- after we already cycled the client (and its account cooldown).
        decal_dll = decal_inject_path()
        problems = decal_preflight(decal_dll)
        if problems:
            print("ERROR: Decal preflight failed -- not launching the client:")
            for p in problems:
                print("  - " + p)
            return 2
        warn = decal_portal_warning(EXE)
        if warn:
            print("  WARNING: " + warn)

    if not args.no_close:
        print("Closing any running client (graceful) and confirming exit...")
        if not graceful_close():
            print("ERROR: a client would not close. Refusing to relaunch -- that "
                  "would lock the account server-side.")
            # Say WHICH failure this is. "modal dialog?" used to be printed
            # unconditionally, so a windowless zombie sent the operator hunting a
            # dialog that did not exist. The two states need opposite actions:
            # a dialog must be dismissed (never killed -- live session), a zombie
            # cannot be closed at all and needs the force-kill path.
            for pid in client_pids():
                if _windows_for_pid(pid):
                    print(f"  pid {pid}: still owns top-level window(s) that ignored "
                          "WM_CLOSE -- look for a MODAL DIALOG and dismiss it, or "
                          "close the client by hand. Do NOT kill it: its session is "
                          "live and killing it locks the account.")
                else:
                    print(f"  pid {pid}: owns NO top-level window (ZOMBIE) -- there is "
                          "nothing to WM_CLOSE and no dialog to find. Recover via the "
                          "ac-bridge MCP tool: restart_client(confirm=true, "
                          "force_windowless=true).")
            return 2
        time.sleep(ACCOUNT_COOLDOWN_SECONDS)  # cooldown so the server fully releases the account

    if not wait_for_display(args.timeout):
        print(f"ERROR: no display adapter appeared within {args.timeout:.0f}s -- reconnect "
              "the RDP session, or attach a monitor or dummy plug to the console, and retry")
        return 1
    # Hold this checkout's instance from here until the bridge holds it (this process's exit
    # releases ours). Kept in a module global so the handle lives as long as the process.
    global _INSTANCE_RESERVATION
    _INSTANCE_RESERVATION, why = reserve_instance()
    if _INSTANCE_RESERVATION is None:
        print(f"ERROR: {why} -- refusing to start a client on it.")
        return 2
    print(f"Launching client with -user {character} ...")
    # The bridge hides a client that inherits AC_BRIDGE_HIDE=1, so the launch also keeps
    # its window from showing at startup (here, or inside acinject --launch for --decal).
    started_hidden = os.environ.get("AC_BRIDGE_HIDE") == "1"
    _stack()
    pid, proc, player, returncode = _launch_until_ready(
        args, decal_dll, client_args, started_hidden)
    if returncode:
        return returncode
    if player:
        # An explicit --character cannot be honored after an auto-enter build is in-world.
        if args.character is not None:
            print(f"ERROR: client is already in-world (player 0x{player['player']:08X}) "
                  f"but --character {args.character} was requested. Cannot switch "
                  "characters without logging out first.")
            return 1
        print(f"\nIN-WORLD: player 0x{player['player']:08X}, {player['count']} objects "
              f"(CObjectMaint rva={player['rva']})")
        if args.bridge:
            print("Injecting bridge (acbridge.dll) ...")
            acinject(pid, BRIDGE_DLL)
        return 0

    if args.bridge:
        print("Injecting bridge (acbridge.dll) at the native character roster ...")
        if not acinject(pid, BRIDGE_DLL) and not args.preworld:
            print("ERROR: bridge injection failed -- cannot enter the world "
                  "without it (the character-list mouse path was removed).")
            return 1

    if args.preworld:
        if args.bridge:
            from stack_status import _shmem_settle
            settled = _shmem_settle(timeout=20.0, want_pre_world=True)
            if not settled.get("pre_world_ready"):
                why = settled.get("error") or (
                    "the authoritative character roster did not stabilise within 20 seconds")
                print(f"ERROR: {why}")
                return 1
        print(f"\nPRE-WORLD: client pid {pid}, game window ready")
        return 0

    # Phase 3: enter the world through the bridge pre-world mailbox (client-owned
    # SelectCharacter + EnterGame). This is the real, versioned entry path; it
    # replaced the character-list mouse double-click, which could not actually
    # choose a character. The bridge is guaranteed injected here (the enter path
    # requires --bridge, gated at the top of main), so this blocks until the
    # bridge publishes a terminal -- it waits past the bridge's own ENTER deadline.
    print("Entering world via bridge mailbox "
          f"({args.character or 'currently-selected character'}) ...")
    outcome = enter_world_via_bridge(args.character)
    if not (outcome.get("submitted") and outcome.get("entered_world")):
        # A client that died during the startup wait reads as a missing bridge
        # section; name the real failure.
        if _in_world_or_dead(pid, proc)[1]:
            print("ERROR: client exited while waiting to enter the world")
            return 1
        print("ERROR: enter-world operation did not succeed: "
              f"{outcome.get('error') or outcome.get('result') or outcome}")
        return 1
    print(f"  enter accepted for {outcome.get('character')} "
          f"({outcome.get('target_gid')})")

    # Phase 4: re-confirm in-world natively and print the player line the MCP
    # wrapper parses. The bridge already published SUCCEEDED (it observed the
    # in-world frame), so this is a quick confirmation on its OWN short deadline --
    # NOT the overall one, which the enter wait above may already have consumed.
    # The reported player is always the character the bridge entered (#5156); the
    # native read is only the liveness check.
    confirm_deadline = time.time() + 20.0
    while time.time() < confirm_deadline:
        res, dead = _in_world_or_dead(pid, proc)
        if dead:
            print("ERROR: client exited during entry")
            return 1
        if res and res["inWorld"]:
            print(entered_player_line(outcome.get("target_gid"), res))
            return 0
        time.sleep(1)
    print(entered_player_line(outcome.get("target_gid"), None))
    return 0


def entered_player_line(target_gid, native):
    """The IN-WORLD line for a bridge enter: the entered character's GID, which the MCP wrapper
    reports as player_id, plus the native liveness read (the local player and object count) when
    it settled. A native local player that disagrees is named rather than reported."""
    if native is None:
        return (f"\nIN-WORLD: player {target_gid} "
                "(bridge-confirmed; native re-read did not settle in time)")
    line = (f"\nIN-WORLD: player {target_gid}, {native['count']} objects "
            f"(CObjectMaint rva={native['rva']})")
    try:
        agrees = int(str(target_gid), 16) == native["player"]
    except ValueError:
        agrees = False
    if not agrees:
        line += f"\nWARNING: the client's local player reads 0x{native['player']:08X}, not {target_gid}"
    return line


if __name__ == "__main__":
    sys.exit(main())
