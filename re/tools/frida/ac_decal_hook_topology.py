#!/usr/bin/env python3
"""Drive decal_hook_topology.js: map the EndScene hook chain (read-only).

Usage:  py re/tools/frida/ac_decal_hook_topology.py
"""
import os
import sys

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed: py -m pip install frida frida-tools")

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import _load  # noqa: E402

# decal_hook_topology.js `#include`s _endscene.js, so it MUST be loaded via
# _load.read_script(): a plain open().read() would leave the marker an unsubstituted
# comment.
SCRIPT = "decal_hook_topology"
PROC = "acclient.exe"


def on_message(msg, _data):
    if msg.get("type") != "send":
        print("ERR", msg, file=sys.stderr)
        return
    p = msg["payload"]
    t = p.get("type")
    if t == "endscene":
        print(f"d3d9!EndScene  ({p['how']})  @ {p['addr']}  [{p['mod']}]  d3d9+0x{p['rva']}")
        print(f"  bytes: {p['bytes']}")
        for d in p["disasm"]:
            print(f"    {d}")
    elif t == "jmptarget":
        print(f"  -> jmp target {p['to']}  [{p['mod']}]")
        for d in p["disasm"]:
            print(f"       {d}")
    elif t == "decalSaved":
        print(f"Decal {p['name']} (export @ {p['exportAddr']}) -> {p['ptr']}  [{p['ptrMod']}]")
        for d in p["disasm"]:
            print(f"    {d}")
    elif t == "mods":
        print("modules:")
        for k, v in p["mods"].items():
            print(f"  {k:16s} {v}")
    elif t == "info":
        print(f"[info] {p['note']}")
    elif t == "pump":
        # Only sent on failure: EndScene did not resolve, so there is no address to
        # report a topology for. There is deliberately no fallback RVA -- disassembling
        # a guessed one would be a fabricated report.
        print(f"EndScene did NOT resolve: {p.get('error')}", file=sys.stderr)
    elif t == "fatal":
        print("FATAL:", p["msg"], file=sys.stderr)


def main():
    try:
        session = ac_frida_target.attach(PROC)
    except Exception as e:
        sys.exit(f"could not attach to {PROC}: {e}")
    script = session.create_script(_load.read_script(SCRIPT))
    script.on("message", on_message)
    script.load()
    try:
        script.unload()
    except Exception:
        pass
    session.detach()


if __name__ == "__main__":
    sys.exit(main())
