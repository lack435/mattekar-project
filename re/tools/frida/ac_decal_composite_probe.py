#!/usr/bin/env python3
"""Drive decal_composite_probe.js: how Virindi composites its overlay (ADR 0008 B0(c)).

Device-free (won't blank Decal). Run with a Virindi HUD/toolbar visible in-world.
Usage:  py re/tools/frida/ac_decal_composite_probe.py [--seconds N]
"""
import argparse
import os
import sys
import time

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed: py -m pip install frida frida-tools")

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "decal_composite_probe.js")
PROC = "acclient.exe"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=2.5)
    args = ap.parse_args()
    try:
        session = ac_frida_target.attach(PROC)
    except Exception as e:
        sys.exit(f"could not attach to {PROC}: {e}")
    with open(SCRIPT) as fh:
        script = session.create_script(fh.read())

    def on_message(msg, _data):
        if msg.get("type") != "send":
            print("ERR", msg, file=sys.stderr); return
        p = msg["payload"]; t = p.get("type")
        if t == "info":
            print(f"real d3d9!BeginScene @ {p['beginScene']} [{p['mod']}]")
        elif t == "installed":
            print(f"draw hooks installed on device {p['dev']} (backbuffer {p['backbuffer']})\n")
        elif t == "spritetex":
            fmts = {21: "A8R8G8B8", 22: "X8R8G8B8", 23: "R5G6B5", 25: "A1R5G5B5", 28: "A8"}
            print(f"D3DX SPRITE TEXTURE: {p['w']}x{p['h']} fmt={fmts.get(p['fmt'], p['fmt'])} pool={p['pool']} ({p['tex']})")
        elif t == "composite":
            fmts = {21: "A8R8G8B8", 22: "X8R8G8B8", 23: "R5G6B5", 25: "A1R5G5B5"}
            s = p.get("src") or {}
            fmt = fmts.get(s.get("fmt"), str(s.get("fmt")))
            print(f"OVERLAY COMPOSITE (caller {p['caller']}): src {s.get('w')}x{s.get('h')} "
                  f"fmt={fmt} pool={s.get('pool')}  srcRect={p.get('srcRect')} dstRect={p.get('dstRect')}")
        elif t in ("error", "fatal"):
            print(f"[{t}] {p['msg']}", file=sys.stderr)

    script.on("message", on_message)
    script.load()
    time.sleep(args.seconds)
    data = {}
    try:
        data = script.exports_sync.dump()
    except Exception as e:
        print("dump failed:", e, file=sys.stderr)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()

    def show(title, d):
        print(f"{title}:")
        for k, v in sorted(d.items(), key=lambda kv: -kv[1]):
            print(f"  {v:8d}  {k}")
    print(f"\nframes (BeginScene): {data.get('frames', 0)}\n")
    show("SetRenderTarget (RT switches -- offscreen => renders views to textures)", data.get("srt", {}))
    show("StretchRect (texture -> backbuffer blit?)", data.get("stretch", {}))
    show("SetTexture per module", data.get("settex", {}))
    show("draw calls per module", data.get("draws", {}))


if __name__ == "__main__":
    sys.exit(main())
