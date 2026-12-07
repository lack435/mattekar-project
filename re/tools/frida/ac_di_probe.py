#!/usr/bin/env python3
"""Run di_probe.js: observe how AC reads DirectInput8 (read-only)."""
import ctypes
import os
import sys
import time
from ctypes import wintypes

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed")

import _load  # sibling: resolves di_probe.js's `// #include _endscene.js`

u = ctypes.WinDLL("user32")


def fg_class():
    h = u.GetForegroundWindow()
    b = ctypes.create_unicode_buffer(256)
    u.GetClassNameW(h, b, 256)
    return b.value

HERE = os.path.dirname(os.path.abspath(__file__))
# di_probe.js `#include`s _endscene.js, so it MUST be loaded via _load.read_script(): a
# plain open().read() would leave the marker an unsubstituted comment and the EndScene
# frame counter would never install.
SCRIPT = "di_probe"

session = ac_frida_target.attach()
script = session.create_script(_load.read_script(SCRIPT, HERE))
last = {"counts": {}}


def on_message(msg, _data):
    if msg.get("type") != "send":
        print("ERR", msg, file=sys.stderr)
        return
    p = msg["payload"]
    if p.get("type") == "pump":
        # The EndScene counter is the "AC is actually rendering" sanity line. A failed
        # resolve used to be swallowed, which made a stale RVA look like a dead client.
        if p.get("ok"):
            print(f"EndScene @ {p['endScene']} (d3d9+{p['rva']})")
        else:
            print(f"EndScene NOT hooked: {p.get('error')} -- no frame counter "
                  "(the DI counts below are still valid)", file=sys.stderr)
    elif p.get("type") == "info":
        print(f"GetDeviceState @ {p['gds']}   GetDeviceData @ {p['gdd']}\n")
    elif p.get("type") == "fatal":
        print("FATAL:", p["msg"], file=sys.stderr)
    elif p.get("type") == "counts":
        last["counts"] = p["counts"]


script.on("message", on_message)
script.load()

# Try to make AC the session foreground (DISCL_FOREGROUND gating), even if the
# RDP client window is minimized -- the session's foreground is separate.
if "--force-fg" in sys.argv:
    WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    found = []

    def _cb(h, _):
        b = ctypes.create_unicode_buffer(256)
        u.GetClassNameW(h, b, 256)
        if b.value == "Turbine Device Class" and u.IsWindowVisible(h):
            found.append(h)
        return True

    u.EnumWindows(WNDENUMPROC(_cb), 0)
    if found:
        hwnd = found[0]
        u.ShowWindow(hwnd, 9)            # SW_RESTORE
        u.BringWindowToTop(hwnd)
        u.SetForegroundWindow(hwnd)
        time.sleep(0.3)
        print(f"forced foreground -> '{fg_class()}'")

print(f"foreground at start: '{fg_class()}'")
time.sleep(float(sys.argv[1]) if len(sys.argv) > 1 else 4.0)
print(f"foreground at end:   '{fg_class()}'")
try:
    script.unload()
except Exception:
    pass
session.detach()
print("DirectInput call counts:")
for k, v in sorted(last["counts"].items(), key=lambda kv: -kv[1]):
    print(f"  {v:6d}  {k}")
