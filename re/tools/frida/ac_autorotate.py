#!/usr/bin/env python3
"""Self-driving camera capture: synthesize a right-mouse drag (DirectInput-visible
OS input, like ac_login's keybd_event) to orbit the AC camera while cam_correlate.js
samples the VIEW matrix. No human input needed.

Right-drag orbits the camera around the (stationary) character, so the player
POSITION stays fixed and the orbit-sphere fit yields the camera pivot.

Usage:  py re/tools/frida/ac_autorotate.py [--seconds N]
Client must be in-world.
"""
import argparse
import ctypes
import math
import os
import sys
import time
from ctypes import wintypes

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed")

# Reuse the decode + sphere-fit helpers.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ac_correlate import sphere_fit, cam_pos, cam_yaw_pitch, player_heading  # noqa: E402
import _load  # noqa: E402

# cam_correlate.js `#include`s _endscene.js, so it MUST be loaded via _load.read_script():
# a plain open().read() would leave the marker an unsubstituted comment.
SCRIPT = "cam_correlate"
PROC = "acclient.exe"
WINDOW_CLASS = "Turbine Device Class"

user32 = ctypes.WinDLL("user32", use_last_error=True)
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumWindows.argtypes = [WNDENUMPROC, wintypes.LPARAM]
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
user32.SetCursorPos.argtypes = [ctypes.c_int, ctypes.c_int]

ULONG_PTR = wintypes.WPARAM
INPUT_MOUSE = 0
MOUSEEVENTF_MOVE = 0x0001
MOUSEEVENTF_RIGHTDOWN = 0x0008
MOUSEEVENTF_RIGHTUP = 0x0010


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wintypes.LONG), ("dy", wintypes.LONG), ("mouseData", wintypes.DWORD),
                ("dwFlags", wintypes.DWORD), ("time", wintypes.DWORD), ("dwExtraInfo", ULONG_PTR)]


class INPUT(ctypes.Structure):
    class _U(ctypes.Union):
        _fields_ = [("mi", MOUSEINPUT)]
    _anonymous_ = ("u",)
    _fields_ = [("type", wintypes.DWORD), ("u", _U)]


def send_mouse(flags, dx=0, dy=0):
    inp = INPUT(type=INPUT_MOUSE, u=INPUT._U(mi=MOUSEINPUT(dx, dy, 0, flags, 0, 0)))
    user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))


def find_window():
    found = []

    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            buf = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, buf, 256)
            if buf.value == WINDOW_CLASS:
                found.append(hwnd)
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found[0] if found else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=14.0)
    args = ap.parse_args()

    hwnd = find_window()
    if not hwnd:
        sys.exit("AC game window not found (in-world?)")
    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    cx = (rect.left + rect.right) // 2
    cy = (rect.top + rect.bottom) // 2

    session = ac_frida_target.attach(PROC)
    script = session.create_script(_load.read_script(SCRIPT))
    st = {"pts": [], "porig": [], "yaws": []}

    def on_message(msg, _data):
        if msg.get("type") != "send":
            print("ERR", msg, file=sys.stderr)
            return
        p = msg["payload"]
        if p.get("type") == "info":
            print(f"EndScene={p['endScene']} (d3d9.dll+{p.get('rva')})  "
                  f"CObjectMaint={p.get('objMaintGlobal')}")
        elif p.get("type") == "pump":
            # Only sent on failure: EndScene did not resolve, so no hook was installed
            # and no samples will arrive. There is deliberately no fallback RVA.
            print(f"EndScene did NOT resolve: {p.get('error')}\n"
                  f"  no hook installed -- refusing to attach to a guessed address.",
                  file=sys.stderr)
        elif p.get("type") == "frame" and p.get("view"):
            v = p["view"]
            st["pts"].append(cam_pos(v))
            st["yaws"].append(cam_yaw_pitch(v)[0])
            if p.get("player"):
                o = p["player"]["origin"]
                st["porig"].append((o["x"], o["y"], o["z"]))

    script.on("message", on_message)
    script.load()

    print(f"focusing AC window and right-drag-orbiting for {args.seconds:.0f}s...")
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.4)
    user32.SetCursorPos(cx, cy)
    time.sleep(0.1)
    send_mouse(MOUSEEVENTF_RIGHTDOWN)
    t_end = time.time() + args.seconds
    step = 0
    try:
        while time.time() < t_end:
            # Sweep yaw with a steady horizontal delta; nudge pitch periodically.
            send_mouse(MOUSEEVENTF_MOVE, dx=14, dy=(6 if (step // 20) % 2 == 0 else -6) if step % 5 == 0 else 0)
            step += 1
            time.sleep(0.02)
    finally:
        send_mouse(MOUSEEVENTF_RIGHTUP)

    time.sleep(0.3)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()

    n = len(st["pts"])
    yset = sorted(set(round(y) for y in st["yaws"]))
    print(f"\nsamples={n}  distinct yaw buckets={len(yset)}  (many => camera actually moved)")
    fit = sphere_fit(st["pts"])
    if fit:
        (a, b, c), R, res = fit
        print(f"ORBIT FIT: pivot=({a:+.2f}, {b:+.2f}, {c:+.2f})  radius={R:.2f}  rms={res:.2f}")
    if st["porig"]:
        xs = [p[0] for p in st["porig"]]; ys = [p[1] for p in st["porig"]]; zs = [p[2] for p in st["porig"]]
        print(f"player origin: last={st['porig'][-1]}  range dx={max(xs)-min(xs):.2f} dy={max(ys)-min(ys):.2f} dz={max(zs)-min(zs):.2f}")


if __name__ == "__main__":
    sys.exit(main())
