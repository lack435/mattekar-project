#!/usr/bin/env python3
"""Wait until the client is in-world, then report the object table + player.

Used to confirm an autonomous launch (e.g. `acclient.exe ... -user <char>`) made
it all the way into the world without manual character-select. Attaches as soon
as the process exists and polls findObjectMaint until the table is populated and
a player object (GUID 0x5xxxxxxx) is present.

Usage: python ac_wait.py [--timeout 120] [--process acclient.exe]
Exit code 0 = in-world confirmed, 1 = timed out.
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
SCRIPT = os.path.join(HERE, "ac_inspect.js")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--timeout", type=float, default=120.0)
    ap.add_argument("--process", default="acclient.exe")
    args = ap.parse_args()
    deadline = time.time() + args.timeout

    # 1) Wait for the process and attach.
    session = None
    while time.time() < deadline and session is None:
        try:
            session = ac_frida_target.attach(args.process)
        except Exception:
            time.sleep(2)
    if session is None:
        print("FAILED: process never appeared")
        return 1

    script = None
    try:
        with open(SCRIPT, "r") as fh:
            script = session.create_script(fh.read())
        script.load()
        api = script.exports_sync

        # 2) Poll until in-world (player-range GUID present in the object table).
        while time.time() < deadline:
            r = api.player_present()
            if r.get("inWorld"):
                print(f"IN-WORLD: player 0x{r['player']:08X}, {r['count']} objects "
                      f"(CObjectMaint rva={r.get('rva')})")
                return 0
            time.sleep(3)
        print("TIMED OUT waiting to reach the world")
        return 1
    finally:
        if script is not None:
            try: script.unload()
            except Exception: pass
        session.detach()


if __name__ == "__main__":
    sys.exit(main())
