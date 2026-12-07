#!/usr/bin/env python3
"""Drive AC's camera/movement with synthetic input (keybd_event + mouse wheel,
both DirectInput-visible) and sample VIEW matrix + player state throughout.

Camera keybinds are AC defaults (NumLock on, numpad):
  orbitL=Numpad4 orbitR=Numpad6  tiltD=Numpad8 tiltU=Numpad2
  fp=Decimal(.)  overhead=NumpadEnter  reset=Numpad0   zoom=mouse wheel

Sequence grammar (comma-separated):  action:seconds
  taps (short press, then dwell `seconds` sampling): reset, fp, overhead
  holds (held `seconds`): orbitL orbitR tiltU tiltD fwd back left right
                          upArrow downArrow leftArrow rightArrow turnL turnR
  wheel (one notch / 0.2s over `seconds`): zoomin, zoomout

Usage:  py re/tools/frida/ac_camctl.py --seq "reset:1.5,orbitR:4,reset:1.5"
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
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
user32.MapVirtualKeyW.argtypes = [wintypes.UINT, wintypes.UINT]
user32.MapVirtualKeyW.restype = wintypes.UINT
user32.GetKeyState.argtypes = [ctypes.c_int]
user32.GetKeyState.restype = ctypes.c_short
user32.GetForegroundWindow.restype = wintypes.HWND
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
user32.BringWindowToTop.argtypes = [wintypes.HWND]
user32.SetFocus.argtypes = [wintypes.HWND]
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

VK_NUMLOCK = 0x90


def force_foreground(hwnd):
    """Robustly steal foreground to hwnd via AttachThreadInput (bypasses the
    foreground lock). Needs a real current foreground thread to attach to."""
    fg = user32.GetForegroundWindow()
    fg_tid = user32.GetWindowThreadProcessId(fg, None) if fg else 0
    my_tid = kernel32.GetCurrentThreadId()
    if fg_tid:
        user32.AttachThreadInput(my_tid, fg_tid, True)
    user32.ShowWindow(hwnd, 9)  # SW_RESTORE
    user32.BringWindowToTop(hwnd)
    user32.SetForegroundWindow(hwnd)
    user32.SetFocus(hwnd)
    if fg_tid:
        user32.AttachThreadInput(my_tid, fg_tid, False)


def fg_class():
    h = user32.GetForegroundWindow()
    b = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(h, b, 256)
    return b.value

ULONG_PTR = wintypes.WPARAM
KEYEVENTF_EXTENDED = 0x0001
KEYEVENTF_KEYUP = 0x0002
KEYEVENTF_SCANCODE = 0x0008
MOUSEEVENTF_WHEEL = 0x0800
WHEEL_DELTA = 120
INPUT_MOUSE = 0
INPUT_KEYBOARD = 1


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wintypes.LONG), ("dy", wintypes.LONG), ("mouseData", wintypes.DWORD),
                ("dwFlags", wintypes.DWORD), ("time", wintypes.DWORD), ("dwExtraInfo", ULONG_PTR)]


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wintypes.WORD), ("wScan", wintypes.WORD), ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD), ("dwExtraInfo", ULONG_PTR)]


class _IU(ctypes.Union):
    _fields_ = [("mi", MOUSEINPUT), ("ki", KEYBDINPUT)]


class INPUT(ctypes.Structure):
    _anonymous_ = ("u",)
    _fields_ = [("type", wintypes.DWORD), ("u", _IU)]


def send_input(inp):
    user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))


def key_event(vk, down, extended=False):
    # Hardware-scancode injection (games/DirectInput often ignore VK-only events).
    scan = user32.MapVirtualKeyW(vk, 0)
    flags = KEYEVENTF_SCANCODE | (KEYEVENTF_EXTENDED if extended else 0) | (0 if down else KEYEVENTF_KEYUP)
    send_input(INPUT(type=INPUT_KEYBOARD, u=_IU(ki=KEYBDINPUT(0, scan, flags, 0, 0))))


def wheel(notches_sign):
    md = WHEEL_DELTA if notches_sign > 0 else (0x100000000 - WHEEL_DELTA)
    send_input(INPUT(type=INPUT_MOUSE, u=_IU(mi=MOUSEINPUT(0, 0, md, MOUSEEVENTF_WHEEL, 0, 0))))


# action -> (kind, vk, extended)
A = {
    "reset": ("tap", 0x60, False), "fp": ("tap", 0x6E, False), "overhead": ("tap", 0x0D, True),
    "orbitL": ("hold", 0x64, False), "orbitR": ("hold", 0x66, False),
    "tiltD": ("hold", 0x68, False), "tiltU": ("hold", 0x62, False),
    "fwd": ("hold", 0x57, False), "back": ("hold", 0x53, False),
    "left": ("hold", 0x41, False), "right": ("hold", 0x44, False),
    "upArrow": ("hold", 0x26, True), "downArrow": ("hold", 0x28, True),
    "leftArrow": ("hold", 0x25, True), "rightArrow": ("hold", 0x27, True),
    "strafeL": ("hold", 0x5A, False), "strafeR": ("hold", 0x43, False),  # Z / C strafe
    "jump": ("hold", 0x20, False), "sit": ("hold", 0x58, False),         # Space (hold=charge) / X (sit)
    "zoomin": ("wheel", +1, False), "zoomout": ("wheel", -1, False),
    "wait": ("wait", 0, False),
}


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
    ap.add_argument("--seq", required=True)
    ap.add_argument("--raw", action="store_true", help="print full per-sample timeline")
    args = ap.parse_args()

    steps = []
    for tok in args.seq.split(","):
        name, _, secs = tok.strip().partition(":")
        if name not in A:
            sys.exit(f"unknown action '{name}'")
        steps.append((name, float(secs or 1.0)))

    hwnd = find_window()
    if not hwnd:
        sys.exit("AC window not found")

    session = ac_frida_target.attach(PROC)
    script = session.create_script(_load.read_script(SCRIPT))
    samples = []          # (t, yaw, pitch, radius, campos, porigin, phdg, pvel)
    t0 = [None]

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
            now = time.time()
            if t0[0] is None:
                t0[0] = now
            v = p["view"]
            yaw, pitch = cam_yaw_pitch(v)
            cx, cy, cz = cam_pos(v)
            pl = p.get("player")
            po = (pl["origin"]["x"], pl["origin"]["y"], pl["origin"]["z"]) if pl else None
            ph = player_heading(pl["quat"]) if pl else None
            pv = (pl["vel"]["x"], pl["vel"]["y"], pl["vel"]["z"]) if (pl and "vel" in pl) else None
            samples.append([now - t0[0], yaw, pitch, math.sqrt(cx*cx+cy*cy+cz*cz), (cx, cy, cz), po, ph, pv])

    script.on("message", on_message)
    script.load()
    force_foreground(hwnd)
    time.sleep(0.4)
    print(f"foreground after steal: '{fg_class()}'  (want 'Turbine Device Class')")

    # AC's numpad camera binds require NumLock ON; force it on.
    numlock_on = bool(user32.GetKeyState(VK_NUMLOCK) & 1)
    print(f"NumLock was {'ON' if numlock_on else 'OFF'}", end="")
    if not numlock_on:
        key_event(VK_NUMLOCK, True); time.sleep(0.03); key_event(VK_NUMLOCK, False)
        time.sleep(0.1)
        print(f" -> now {'ON' if (user32.GetKeyState(VK_NUMLOCK) & 1) else 'OFF'}", end="")
    print()

    schedule = []  # (name, t_start, t_end)
    base = time.time()
    for name, secs in steps:
        kind, vk, ext = A[name]
        s = time.time() - base
        if kind == "tap":
            key_event(vk, True, ext); time.sleep(0.06); key_event(vk, False, ext)
            time.sleep(secs)
        elif kind == "hold":
            key_event(vk, True, ext); time.sleep(secs); key_event(vk, False, ext)
        elif kind == "wheel":
            n = max(1, int(secs / 0.2))
            for _ in range(n):
                wheel(vk); time.sleep(0.2)
        elif kind == "wait":
            time.sleep(secs)
        schedule.append((name, s, time.time() - base))

    time.sleep(0.3)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()

    def at(t):  # nearest sample to time t
        return min(samples, key=lambda r: abs(r[0] - t)) if samples else None

    print(f"\n{len(samples)} samples over {schedule[-1][2]:.1f}s\n")
    print(f"{'action':>10} | {'cam yaw->':>16} {'pitch->':>14} {'radius->':>14} | {'player origin (end)':^24} {'hdg':>6} {'|vel|':>6}")
    for name, ts, te in schedule:
        a, b = at(ts), at(te)
        if not a or not b:
            continue
        vel = b[7]
        vmag = math.sqrt(sum(c*c for c in vel)) if vel else float("nan")
        po = b[5]
        pos = f"({po[0]:+7.1f},{po[1]:+7.1f},{po[2]:+6.1f})" if po else "?"
        print(f"{name:>10} | {a[1]:+7.1f}->{b[1]:+7.1f} {a[2]:+6.1f}->{b[2]:+6.1f} "
              f"{a[3]:6.1f}->{b[3]:6.1f} | {pos:^24} {b[6] if b[6] is not None else 0:+6.1f} {vmag:6.2f}")

    # Orbit sphere fit over any orbitL/orbitR segments.
    orbit_pts = []
    for name, ts, te in schedule:
        if name.startswith("orbit"):
            orbit_pts += [r[4] for r in samples if ts <= r[0] <= te]
    fit = sphere_fit(orbit_pts)
    if fit:
        (a, b, c), R, res = fit
        print(f"\norbit pivot=({a:+.2f},{b:+.2f},{c:+.2f}) radius={R:.2f} rms={res:.2f} (n={len(orbit_pts)})")

    if args.raw:
        print("\n  t    yaw   pitch  radius     campos                 player origin        hdg   |vel|")
        for r in samples:
            po = r[5]; pos = f"({po[0]:+7.1f},{po[1]:+7.1f},{po[2]:+6.1f})" if po else "?"
            vmag = math.sqrt(sum(c*c for c in r[7])) if r[7] else 0
            print(f"{r[0]:5.2f} {r[1]:+6.1f} {r[2]:+6.1f} {r[3]:6.1f}  ({r[4][0]:+7.1f},{r[4][1]:+7.1f},{r[4][2]:+7.1f})  {pos} {r[6] if r[6] is not None else 0:+6.1f} {vmag:5.2f}")


if __name__ == "__main__":
    sys.exit(main())
