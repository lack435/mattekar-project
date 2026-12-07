#!/usr/bin/env python3
"""Show/hide/toggle the acclient game window at runtime -- a DEV convenience for
comparing the old client against the UE render side by side.

The product hides the client via the bridge at launch (AC_BRIDGE_HIDE=1, see
bridge/src/window_hide.cpp). That is a launch-time decision; during development we
need to flip visibility on demand. This tool does that with cross-process user32
calls (the same ones hide_probe.py validated), so it works regardless of how the
client was launched or whether the bridge is injected. The bridge only touches the
window once (hide on init, re-show on unload), so it will not fight this toggle.

Usage:
    python winctl.py            # toggle
    python winctl.py --show
    python winctl.py --hide
    python winctl.py --pid <n>  # target a specific client (multi-client)
"""
import argparse
import ctypes
import sys
from ctypes import wintypes

GAME_WINDOW_CLASS = "Turbine Device Class"
PROC = "acclient.exe"
SW_HIDE, SW_SHOWNORMAL = 0, 1

user32 = ctypes.WinDLL("user32", use_last_error=True)
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumWindows.argtypes = [WNDENUMPROC, wintypes.LPARAM]
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]


def find_pid_by_name(name):
    import ctypes.wintypes as wt
    TH32CS_SNAPPROCESS = 0x2
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD),
                    ("th32ProcessID", wt.DWORD), ("th32DefaultHeapID", ctypes.c_void_p),
                    ("th32ModuleID", wt.DWORD), ("cntThreads", wt.DWORD),
                    ("th32ParentProcessID", wt.DWORD), ("pcPriClassBase", ctypes.c_long),
                    ("dwFlags", wt.DWORD), ("szExeFile", ctypes.c_wchar * 260)]

    k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
    k32.Process32FirstW.argtypes = [wt.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    k32.Process32NextW.argtypes = [wt.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    pids = []
    pe = PROCESSENTRY32W(); pe.dwSize = ctypes.sizeof(PROCESSENTRY32W)
    if k32.Process32FirstW(snap, ctypes.byref(pe)):
        while True:
            if pe.szExeFile.lower() == name.lower():
                pids.append(pe.th32ProcessID)
            if not k32.Process32NextW(snap, ctypes.byref(pe)):
                break
    k32.CloseHandle(snap)
    return pids


def find_window(pid):
    found = []

    def cb(hwnd, _):
        p = wintypes.DWORD(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value != pid:
            return True
        buf = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, buf, 256)
        if buf.value == GAME_WINDOW_CLASS:
            found.append(hwnd)
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found[0] if found else None


def main():
    ap = argparse.ArgumentParser()
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--show", action="store_true")
    g.add_argument("--hide", action="store_true")
    ap.add_argument("--pid", type=int, default=None)
    args = ap.parse_args()

    pid = args.pid
    if pid is None:
        pids = find_pid_by_name(PROC)
        if not pids:
            sys.exit(f"{PROC} not running")
        if len(pids) > 1:
            sys.exit(f"multiple {PROC} running ({pids}); pass --pid to choose one")
        pid = pids[0]

    hwnd = find_window(pid)
    if not hwnd:
        sys.exit(f"no '{GAME_WINDOW_CLASS}' window for pid {pid}")

    visible = bool(user32.IsWindowVisible(hwnd))
    if args.show:
        want_visible = True
    elif args.hide:
        want_visible = False
    else:
        want_visible = not visible  # toggle

    user32.ShowWindow(hwnd, SW_SHOWNORMAL if want_visible else SW_HIDE)
    print(f"pid {pid} window 0x{hwnd:X}: {'shown' if want_visible else 'hidden'} "
          f"(was {'visible' if visible else 'hidden'})")


if __name__ == "__main__":
    main()
