#!/usr/bin/env python3
"""Hold W (forward) while vel_scan.js dumps player CPhysicsObj floats; report
which offsets are non-zero and changing => the real horizontal-velocity field."""
import ctypes
import os
import sys
import time
from ctypes import wintypes

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves vel_scan.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))
u = ctypes.WinDLL("user32", use_last_error=True)
k = ctypes.WinDLL("kernel32", use_last_error=True)
u.GetForegroundWindow.restype = wintypes.HWND
u.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
u.GetWindowThreadProcessId.restype = wintypes.DWORD
u.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wintypes.WORD), ("wScan", wintypes.WORD), ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD), ("dwExtraInfo", wintypes.WPARAM)]


class INPUT(ctypes.Structure):
    class _U(ctypes.Union):
        _fields_ = [("ki", KEYBDINPUT)]
    _anonymous_ = ("u",)
    _fields_ = [("type", wintypes.DWORD), ("u", _U)]


def key(vk, down):
    scan = u.MapVirtualKeyW(vk, 0)
    flags = 0x0008 | (0 if down else 0x0002)  # SCANCODE | KEYUP
    u.SendInput(1, ctypes.byref(INPUT(type=1, u=INPUT._U(ki=KEYBDINPUT(0, scan, flags, 0, 0)))), ctypes.sizeof(INPUT))


def find_ac():
    found = []

    def cb(h, _):
        b = ctypes.create_unicode_buffer(256)
        u.GetClassNameW(h, b, 256)
        if b.value == "Turbine Device Class" and u.IsWindowVisible(h):
            found.append(h)
        return True
    u.EnumWindows(WNDENUMPROC(cb), 0)
    return found[0] if found else None


def force_fg(hwnd):
    fg = u.GetForegroundWindow()
    tid = u.GetWindowThreadProcessId(fg, None) if fg else 0
    me = k.GetCurrentThreadId()
    if tid:
        u.AttachThreadInput(me, tid, True)
    u.ShowWindow(hwnd, 9); u.BringWindowToTop(hwnd); u.SetForegroundWindow(hwnd)
    if tid:
        u.AttachThreadInput(me, tid, False)


secs = float(sys.argv[1]) if len(sys.argv) > 1 else 4.0
hwnd = find_ac()
session = ac_frida_target.attach()
script = session.create_script(_load.read_script("vel_scan", HERE))
rows = []
meta = {}


def on_msg(m, _d):
    if m.get("type") != "send":
        print("ERR", m, file=sys.stderr); return
    p = m["payload"]
    if p.get("type") == "info":
        meta.update(p)
    elif p.get("type") == "row":
        rows.append(p["vals"])
    elif p.get("type") == "pump":
        # Without the EndScene sampler there are no rows at all; say why rather than
        # printing an empty table that looks like "the player never moved".
        meta["pump"] = p
        if not p.get("ok"):
            print(f"PUMP FAILED: {p.get('error')}\n  -> no per-frame sampler; expect 0 rows",
                  file=sys.stderr)


script.on("message", on_msg)
script.load()
force_fg(hwnd); time.sleep(0.4)
key(0x57, True)            # W down
time.sleep(secs)
key(0x57, False)          # W up
time.sleep(0.2)
try:
    script.unload()
except Exception:
    pass
session.detach()

print(f"global={meta.get('global')} rows={len(rows)} scan offsets {meta.get('from')}..{meta.get('to')}\n")
if rows:
    n = len(rows[0])
    print(f"{'offset':>6} {'min':>12} {'max':>12} {'range':>12}  note")
    for i in range(n):
        col = [r[i] for r in rows]
        lo, hi = min(col), max(col)
        rng = hi - lo
        off = meta["from"] + i * 4
        note = {168: "state?", 172: "transient_state?", 196: "mvmt_mgr*", 224: "m_vel.x",
                228: "m_vel.y", 232: "m_vel.z", 276: "scale"}.get(off, "")
        # flag offsets that actually vary
        flag = " <== CHANGES" if rng > 1e-3 else ("" if abs(lo) < 1e-6 and abs(hi) < 1e-6 else " (nonzero const)")
        print(f"{off:>6} {lo:>12.4f} {hi:>12.4f} {rng:>12.4f}  {note}{flag}")
