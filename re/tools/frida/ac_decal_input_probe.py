#!/usr/bin/env python3
"""Drive decal_input_probe.js: determine how Decal/Virindi UI receives input.

Read-only by default. With --poke it PostMessages a few WM_MOUSEMOVE (no button,
to a screen corner) at the client window to confirm posted messages reach the
window proc -- harmless (a mouse move, not a click).

Usage:  py re/tools/frida/ac_decal_input_probe.py [--seconds N] [--poke]
"""
import argparse
import ctypes
import os
import sys
import time
from ctypes import wintypes

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed: py -m pip install frida frida-tools")

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "decal_input_probe.js")
PROC = "acclient.exe"

u = ctypes.WinDLL("user32")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=4.0)
    ap.add_argument("--poke", action="store_true", help="PostMessage WM_MOUSEMOVE to the window")
    args = ap.parse_args()

    try:
        session = ac_frida_target.attach(PROC)
    except Exception as e:
        sys.exit(f"could not attach to {PROC} (running + in-world?): {e}")

    with open(SCRIPT) as fh:
        script = session.create_script(fh.read())

    def on_message(msg, _data):
        if msg.get("type") != "send":
            print("ERR", msg, file=sys.stderr)
            return
        p = msg["payload"]
        t = p.get("type")
        if t == "static":
            print(f"main window hwnd = {p['hwnd']}")
            if p.get("wndprocMod"):
                print(f"  WndProc        = {p['wndproc']}  [{p['wndprocMod']}]")
                print(f"  class WndProc  = {p['classWndproc']}  [{p['classWndprocMod']}]")
            print("  modules of interest:")
            for m in p.get("modules", []):
                print(f"    {m['name']:24s} base={m['base']} size={m['size']}")
            print()
        elif t == "info":
            print(f"DI GetDeviceState @ {p['gds']}  GetDeviceData @ {p['gdd']}\n")
        elif t == "fatal":
            print("FATAL:", p["msg"], file=sys.stderr)

    script.on("message", on_message)
    script.load()

    if args.poke:
        cls = ctypes.create_unicode_buffer("Turbine Device Class")
        hwnd = u.FindWindowW(cls, None)
        if hwnd:
            WM_MOUSEMOVE = 0x0200
            lparam = (5 << 16) | 5  # y=5, x=5 (a harmless corner)
            print(f"poking WM_MOUSEMOVE x40 at hwnd 0x{hwnd:08X} (5,5)...")
            for _ in range(40):
                u.PostMessageW(hwnd, WM_MOUSEMOVE, 0, lparam)
                time.sleep(0.01)

    time.sleep(args.seconds)

    counts = {}
    try:
        counts = script.exports_sync.dump()
    except Exception as e:
        print("dump failed:", e, file=sys.stderr)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()

    print("DirectInput device reads (who polls the DI mouse/keyboard):")
    for k, v in sorted(counts.get("di", {}).items(), key=lambda kv: -kv[1]):
        print(f"  {v:6d}  {k}")
    if counts.get("wm"):
        print("Window mouse messages at the main WndProc:")
        for k, v in sorted(counts["wm"].items(), key=lambda kv: -kv[1]):
            print(f"  {v:6d}  msg {k}")


if __name__ == "__main__":
    sys.exit(main())
