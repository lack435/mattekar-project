#!/usr/bin/env python3
"""Live-verify CPhysicsObj::play_script_internal (RVA 0x1117A0) before hooking it in
the bridge: attach, intercept, and print every (object_id, script_id) scripted-effect
play. Spell casts, portal flashes, weapon glows etc. should all appear; object ids
must look like world iids (0x5......./0x8.......) and script ids like 0x33....... .

Pure reads (safe live). Prereq: a character in-world (ac_login.py).

  py ac_playscript_probe.py [--seconds N]
"""
import argparse
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=int, default=30, help="how long to listen")
    args = ap.parse_args()

    s = ac_frida_target.attach()
    sc = s.create_script(open(os.path.join(HERE, "playscript_probe.js")).read())

    def on_msg(mo, _data):
        if mo.get("type") == "send":
            p = mo["payload"]
            if p.get("type") == "play":
                print(f"  play_script obj={p['obj']} script={p['script']}", flush=True)
    sc.on("message", on_msg)
    sc.load()

    print(f"listening {args.seconds}s for play_script calls "
          f"(cast a spell / use a portal to generate some)...", flush=True)
    time.sleep(args.seconds)
    plays = sc.exports_sync.drain()
    print(f"total: {len(plays)} play(s)")
    # Sanity: script ids must be 0x33-class DIDs.
    bad = [p for p in plays if not p["script"].startswith("0x33")]
    if plays and not bad:
        print("OK: all script ids are 0x33 DIDs -- hook site + signature verified")
        return 0
    if bad:
        print(f"SUSPECT: {len(bad)} non-0x33 script ids, e.g. {bad[:3]}")
        return 1
    print("no plays observed -- trigger an effect and rerun")
    return 2


if __name__ == "__main__":
    sys.exit(main())
