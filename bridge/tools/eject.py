#!/usr/bin/env python3
"""Unload acbridge.dll from the running 32-bit acclient.exe.

Thin wrapper over the native injector `acinject.exe --eject` (ADR 0006 P0). Lets
you rebuild + re-inject the bridge without ever closing the client (which would
lock the account server-side). The native injector first calls the bridge's
unload-preparation export on a normal remote thread. That drains and removes
hooks outside DllMain's loader lock; FreeLibrary runs only after preparation
succeeds. No Frida dependency.

Typical reload loop:
    python bridge/tools/eject.py
    msbuild bridge/acbridge.vcxproj /p:Configuration=Release /p:Platform=Win32
    python bridge/tools/inject.py

Usage:
    python eject.py [--process acclient.exe] [--module acbridge.dll] [--pid <n>]
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
INJECTOR = os.path.normpath(os.path.join(HERE, "..", "Release", "acinject.exe"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--process", default="acclient.exe")
    ap.add_argument("--module", default="acbridge.dll")
    ap.add_argument("--pid", type=int, default=None)
    args = ap.parse_args()

    if not os.path.exists(INJECTOR):
        sys.exit(f"injector not found: {INJECTOR}\nbuild it: msbuild "
                 f"bridge\\acinject.vcxproj /p:Configuration=Release /p:Platform=Win32")

    cmd = [INJECTOR, "--eject", "--module", args.module]
    if args.pid is not None:
        cmd += ["--pid", str(args.pid)]
    else:
        cmd += ["--process", args.process]
    rc = subprocess.call(cmd)

    # Re-show the client window out-of-process. The bridge cannot safely re-show
    # from its DllMain detach (ShowWindow under the loader lock re-enters the
    # client's WndProc -- deadlock vector; see window_hide.cpp), so if it was
    # hidden (AC_BRIDGE_HIDE=1) it stays hidden after unload. Undo that here, where
    # there is no loader lock. Best-effort, only when currently hidden.
    if rc == 0:
        _reshow_if_hidden(args.pid)
    return rc


def _reshow_if_hidden(pid):
    try:
        from winctl import find_pid_by_name, find_window
        import ctypes
        from ctypes import wintypes
        u = ctypes.WinDLL("user32", use_last_error=True)
        u.IsWindowVisible.argtypes = [wintypes.HWND]
        u.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        pids = [pid] if pid else find_pid_by_name("acclient.exe")
        for p in pids:
            hwnd = find_window(p)
            if hwnd and not u.IsWindowVisible(hwnd):
                u.ShowWindow(hwnd, 1)  # SW_SHOWNORMAL
                print(f"re-shown client window (pid {p})")
    except Exception:
        pass  # dev convenience only; never fail the eject over it


if __name__ == "__main__":
    sys.exit(main())
