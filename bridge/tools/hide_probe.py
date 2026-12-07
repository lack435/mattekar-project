#!/usr/bin/env python3
"""Window-hide verification probe (ADR 0006 P1).

For each candidate hide method, apply it to the acclient main window and measure
whether the bridge's EndScene feed keeps firing -- the objective pass/fail signal
is the shared-memory frame_index continuing to advance. Always restores the
window to normal/visible after each test (and on exit), so the client is never
left invisible.

Reads the client PID from the bridge control block (writer_pid), so the bridge
must be injected and publishing. Uses cross-process user32 calls (SetWindowPos /
ShowWindow / SetLayeredWindowAttributes).

The shipping hide is owned by the bridge itself (SW_HIDE via
bridge/src/window_hide.cpp, gated on AC_BRIDGE_HIDE=1). The P1 finding was that
ALL methods (incl. SW_HIDE/minimize) keep the feed alive -- AC renders windowed
D3D9 and the bridge already defeats the background-FPS cap (fps_unthrottle) -- so
SW_HIDE was chosen as the cleanest. Run this against a new client build to confirm
that still holds.

Usage: python hide_probe.py [--dwell 1.5] [--only offscreen,layered]
"""
import argparse
import ctypes
import mmap
import os
import struct
import sys
import time
from ctypes import wintypes

# Layout comes from shmem_read.py (same dir) -- the ONE maintained python mirror of
# ac_bridge_protocol.h -- so this tool can never drift on its own again (it froze
# at a pre-v10 layout; a wrong FRAME_SIZE makes buffer 1's frame_index garbage).
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from shmem_read import NAMES, MAGIC, PROTOCOL_VERSION, CONTROL_SIZE, FRAME_SIZE, TOTAL

user32 = ctypes.WinDLL("user32", use_last_error=True)
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumWindows.argtypes = [WNDENUMPROC, wintypes.LPARAM]
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int,
                                ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.UINT]
user32.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
user32.GetWindowLongW.restype = wintypes.LONG
user32.SetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int, wintypes.LONG]
user32.SetLayeredWindowAttributes.argtypes = [wintypes.HWND, wintypes.COLORREF,
                                              ctypes.c_ubyte, wintypes.DWORD]
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]

SW_HIDE, SW_SHOWNORMAL, SW_MINIMIZE, SW_RESTORE = 0, 1, 6, 9
SWP_NOSIZE, SWP_NOZORDER, SWP_NOACTIVATE, SWP_SHOWWINDOW = 0x1, 0x4, 0x10, 0x40
GWL_EXSTYLE = -20
WS_EX_LAYERED = 0x00080000
LWA_ALPHA = 0x2
HWND_BOTTOM = ctypes.cast(1, wintypes.HWND)
HWND_TOP = ctypes.cast(0, wintypes.HWND)


def open_shmem():
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenFileMappingW.restype = wintypes.HANDLE
    k32.OpenFileMappingW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    k32.CloseHandle.argtypes = (wintypes.HANDLE,)
    h = name = None
    for n in NAMES:
        h = k32.OpenFileMappingW(0x0004, False, n)
        if h:
            name = n
            break
    if not h:
        sys.exit("shared memory not found (is the bridge injected and publishing?)")
    try:
        mm = mmap.mmap(-1, TOTAL, tagname=name, access=mmap.ACCESS_READ)
    finally:
        k32.CloseHandle(h)
    return mm


def control(mm):
    magic, version, active, pid, maxobj, status = struct.unpack_from("<6I", mm, 0)
    if magic != MAGIC:
        sys.exit("magic mismatch -- bridge not initialized")
    if version != PROTOCOL_VERSION:
        sys.exit(f"protocol drift: bridge publishes v{version}, this tool expects "
                 f"v{PROTOCOL_VERSION} -- frame offsets would be wrong")
    return active, pid, status


def frame_index(mm):
    # Read both buffers' frame_index and take the max -- avoids a race with the
    # active-buffer flip between our read of `active` and the header.
    fi = 0
    for buf in (0, 1):
        base = CONTROL_SIZE + buf * FRAME_SIZE
        (v,) = struct.unpack_from("<Q", mm, base + 16)
        fi = max(fi, v)
    return fi


def find_window(pid):
    found = []

    def cb(hwnd, _):
        p = wintypes.DWORD(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value != pid:
            return True
        buf = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, buf, 256)
        found.append((hwnd, buf.value, bool(user32.IsWindowVisible(hwnd))))
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    # Prefer the Turbine device (game) window; else the first visible top-level.
    for hwnd, cls, vis in found:
        if cls == "Turbine Device Class":
            return hwnd, cls
    for hwnd, cls, vis in found:
        if vis:
            return hwnd, cls
    return (found[0][0], found[0][1]) if found else (None, None)


def measure(mm, dwell):
    a = frame_index(mm)
    t0 = time.time()
    time.sleep(dwell)
    b = frame_index(mm)
    dt = time.time() - t0
    return b - a, (b - a) / dt if dt else 0.0


def get_rect(hwnd):
    r = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return (r.left, r.top, r.right - r.left, r.bottom - r.top)


def restore(hwnd, rect):
    # Clear layered, show normal, move back to original rect, raise.
    ex = user32.GetWindowLongW(hwnd, GWL_EXSTYLE)
    if ex & WS_EX_LAYERED:
        user32.SetWindowLongW(hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED)
    user32.ShowWindow(hwnd, SW_RESTORE)
    user32.ShowWindow(hwnd, SW_SHOWNORMAL)
    x, y, w, h = rect
    user32.SetWindowPos(hwnd, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW)


# --- hide methods: each takes (hwnd, rect) and applies the hide ---
def m_minimize(hwnd, rect):
    user32.ShowWindow(hwnd, SW_MINIMIZE)


def m_hide(hwnd, rect):
    user32.ShowWindow(hwnd, SW_HIDE)


def m_offscreen(hwnd, rect):
    _, _, w, h = rect
    user32.SetWindowPos(hwnd, None, -32000, -32000, w, h,
                        SWP_NOZORDER | SWP_NOACTIVATE)


def m_layered0(hwnd, rect):
    ex = user32.GetWindowLongW(hwnd, GWL_EXSTYLE)
    user32.SetWindowLongW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED)
    user32.SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA)


def m_behind(hwnd, rect):
    user32.SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0,
                        SWP_NOSIZE | SWP_NOACTIVATE)


METHODS = [
    ("minimize", m_minimize, "SW_MINIMIZE (expected: STALL)"),
    ("hide", m_hide, "SW_HIDE (expected: STALL)"),
    ("offscreen", m_offscreen, "move to (-32000,-32000), stays SHOWNORMAL"),
    ("layered0", m_layered0, "WS_EX_LAYERED alpha=0 (on-screen, invisible)"),
    ("behind", m_behind, "HWND_BOTTOM z-order (no occluder here -> stays visible)"),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dwell", type=float, default=1.5)
    ap.add_argument("--only", default="", help="comma list of method names to run")
    args = ap.parse_args()

    mm = open_shmem()
    active, pid, status = control(mm)
    print(f"bridge: writer_pid={pid} status={status}")
    hwnd, cls = find_window(pid)
    if not hwnd:
        sys.exit(f"no top-level window for pid {pid}")
    rect = get_rect(hwnd)
    print(f"window: hwnd=0x{hwnd:X} class='{cls}' rect={rect}")

    base_delta, base_fps = measure(mm, args.dwell)
    print(f"baseline (visible): +{base_delta} frames  (~{base_fps:.0f} fps)\n")
    if base_delta == 0:
        sys.exit("baseline is NOT advancing -- feed already stalled; abort.")

    only = {s.strip() for s in args.only.split(",") if s.strip()}
    results = []
    for name, fn, desc in METHODS:
        if only and name not in only:
            continue
        print(f"[{name}] {desc}")
        try:
            fn(hwnd, rect)
            time.sleep(0.3)  # let the state settle
            delta, fps = measure(mm, args.dwell)
            verdict = "ALIVE" if delta > 0 else "STALLED"
            print(f"    -> +{delta} frames (~{fps:.0f} fps)  {verdict}")
            results.append((name, delta, fps, verdict))
        finally:
            restore(hwnd, rect)
            time.sleep(0.3)
            r_delta, _ = measure(mm, 0.6)
            print(f"    restored: +{r_delta} frames "
                  f"({'recovered' if r_delta > 0 else 'STILL STALLED!'})\n")

    print("=== summary ===")
    for name, delta, fps, verdict in results:
        print(f"  {name:12s} {verdict:8s} ~{fps:.0f} fps")
    mm.close()


if __name__ == "__main__":
    main()
