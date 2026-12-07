#!/usr/bin/env python3
"""Drive d3dservice_geom_probe.js (ADR 0008 B2d RECON): identify how D3DService submits marker
geometry (draw-call variant, FVF, counts, VB usage flags) so we can pick the right capture path.
Client must be in-world with Decal + a plugin that draws a 3D marker (mob-radar arrow).

Usage:  py re/tools/frida/ac_d3dservice_geom_probe.py [--seconds N]
Trigger the radar arrow (click a mob-list entry) during the window.
"""
import argparse
import json
import os
import sys
import time

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed: py -m pip install frida frida-tools")

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "d3dservice_geom_probe.js")
PROC = "acclient.exe"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=40.0)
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
        if t == "ready":
            print(f"probe ready ({p['methods']} device methods resolved). ** Trigger the radar arrow now. **")
        elif t == "fatal":
            print(f"[fatal] {p['msg']}", file=sys.stderr)
        elif t == "geom":
            print("GEOM " + json.dumps(p["rec"]))

    script.on("message", on_message)
    script.load()
    time.sleep(args.seconds)
    try:
        st = script.exports_sync.stats()
        print(f"\n[stats] {st['total']} total draws seen, {st['matched']} from D3DService/d3dx9, "
              f"{len(st['records'])} distinct geometry record(s):")
        for r in st["records"]:
            print("  " + json.dumps(r))
    except Exception as e:
        print(f"[stats] rpc failed: {e}", file=sys.stderr)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()


if __name__ == "__main__":
    sys.exit(main())
