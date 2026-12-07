#!/usr/bin/env python3
"""Drive d3dservice_probe.js (ADR 0008 B2a OBSERVE mode): attach passive hooks to Decal's
D3DService marker-creator code + Invoke, then watch a real plugin (GoArrow) create markers.
Client must be in-world with Decal injected. Trigger a GoArrow arrow during the window.

Usage:  py re/tools/frida/ac_d3dservice_probe.py [--seconds N]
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
SCRIPT = os.path.join(HERE, "d3dservice_probe.js")
PROC = "acclient.exe"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=90.0)
    args = ap.parse_args()
    try:
        session = ac_frida_target.attach(PROC)
    except Exception as e:
        sys.exit(f"could not attach to {PROC}: {e}")
    with open(SCRIPT) as fh:
        script = session.create_script(fh.read())

    calls = [0]

    def on_message(msg, _data):
        if msg.get("type") != "send":
            print("ERR", msg, file=sys.stderr); return
        p = msg["payload"]; t = p.get("type")
        if t == "ready":
            print("probe attached; resolving D3DService vtable on next client tick...")
        elif t == "cocreate":
            print(f"CoCreate(CService) hr=0x{p['hr']:08x} svc={p['svc']} (our throwaway, for the vtable)")
        elif t == "cocreate_seen":
            print(f">> D3DService CService created by [{p['caller']}] hr=0x{p['hr']:08x} inst={p['inst']}")
        elif t == "armed":
            print(f"OBSERVING: hooked {p['creators']} creators + Invoke. "
                  f"** Trigger a GoArrow arrow now (set a destination). **\n")
        elif t == "call":
            calls[0] += 1
            print(f"  [{p['path']:6s}] {p['method']}({', '.join(p['args'])})")
        elif t == "objhooks":
            print(f"[obj] hooked {p['n']} ID3DObj setters -- now capturing per-marker config")
        elif t == "objcall":
            print(f"    obj[{p['marker']}] .{p['method']}({', '.join(p['args'])})")
        elif t == "selftest":
            pass  # invalid (nested-callback artifact); sanity check covers mechanism
        elif t == "error":
            print(f"[error] {p['msg']}", file=sys.stderr)

    script.on("message", on_message)
    script.load()
    time.sleep(min(3.0, args.seconds))
    try:
        n = script.exports_sync.sanity()
        print(f"[sanity] GetTickCount hook fired {n} time(s) -> Interceptor {'WORKS for external callers' if n else 'is NOT firing (mechanism issue)'}")
    except Exception as e:
        print(f"[sanity] rpc failed: {e}", file=sys.stderr)
    time.sleep(max(0.0, args.seconds - 3.0))
    try:
        script.unload()
    except Exception:
        pass
    session.detach()
    print(f"\nobserved {calls[0]} D3DService creator/Invoke call(s).")
    if calls[0] == 0:
        print("(none -- was a marker actually created? try setting a GoArrow destination during the window.)")


if __name__ == "__main__":
    sys.exit(main())
