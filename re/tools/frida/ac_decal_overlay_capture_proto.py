#!/usr/bin/env python3
"""Drive decal_overlay_capture_proto.js: prototype Decal overlay capture (ADR 0008 B1a).

Phase 1: vtable-hook the real device's EndScene slot, capture the finished backbuffer
(3D + overlay) to a BMP -- proves the vtable-hook + surface-readback plumbing.

Usage:  py re/tools/frida/ac_decal_overlay_capture_proto.py [--out capture.bmp]
"""
import argparse
import os
import struct
import sys
import time

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed: py -m pip install frida frida-tools")

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "decal_overlay_capture_proto.js")
PROC = "acclient.exe"


def write_bmp(path, w, h, pitch, data):
    """Write a 32bpp BMP (bottom-up) from a top-down BGRA buffer with row `pitch`."""
    row = w * 4
    rows = [data[y * pitch: y * pitch + row] for y in range(h)]
    pixels = b"".join(reversed(rows))  # BMP is bottom-up
    size = 54 + len(pixels)
    fh = struct.pack("<2sIHHI", b"BM", size, 0, 0, 54)
    ih = struct.pack("<IiiHHIIiiII", 40, w, h, 1, 32, 0, len(pixels), 2835, 2835, 0, 0)
    with open(path, "wb") as f:
        f.write(fh); f.write(ih); f.write(pixels)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(HERE, "overlay_capture.bmp"))
    ap.add_argument("--phase", type=int, default=2, choices=(1, 2),
                    help="1=capture finished backbuffer (3D+overlay); 2=isolated overlay on transparent RT")
    args = ap.parse_args()

    try:
        session = ac_frida_target.attach(PROC)
    except Exception as e:
        sys.exit(f"could not attach to {PROC}: {e}")
    with open(SCRIPT) as fh:
        script = session.create_script(fh.read())

    state = {"done": False}

    def on_message(msg, data):
        if msg.get("type") != "send":
            print("ERR", msg, file=sys.stderr); return
        p = msg["payload"]; t = p.get("type")
        if t == "ready":
            print("script ready")
        elif t == "info":
            print(f"[info] {p.get('note')}  dev={p.get('dev')} origDetour={p.get('origDetour')} [{p.get('origMod')}]")
        elif t in ("error", "fatal"):
            print(f"[{t}] {p['msg']}", file=sys.stderr)
        elif t == "frame":
            fmts = {21: "A8R8G8B8", 22: "X8R8G8B8"}
            print(f"captured {p.get('label')} {p['w']}x{p['h']} pitch={p['pitch']} fmt={fmts.get(p['fmt'], p['fmt'])} ({len(data)} bytes)")
            write_bmp(args.out, p["w"], p["h"], p["pitch"], data)
            print(f"wrote {args.out}")
            state["done"] = True

    script.on("message", on_message)
    script.load()
    time.sleep(1.0)                       # let BeginScene fire + vtable hook install
    script.exports_sync.capture(args.phase == 2)  # trigger a one-shot capture
    for _ in range(50):
        if state["done"]:
            break
        time.sleep(0.1)
    # CRITICAL: restore Decal's original vtable entry before unloading -- our callback
    # is freed on detach, so a dangling slot would crash the client on the next frame.
    try:
        script.exports_sync.restore()
        time.sleep(0.2)  # let any in-flight EndScene finish before the callback is freed
    except Exception as e:
        print("restore failed:", e, file=sys.stderr)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()
    if not state["done"]:
        print("no frame captured", file=sys.stderr)


if __name__ == "__main__":
    sys.exit(main())
