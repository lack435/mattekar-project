#!/usr/bin/env python3
"""Trace (and optionally perform once) the P3-18a vendor close through the client.

Loads vendor_close_probe.js and prints every event as one JSON line. Drive the
client from another process while it watches (use_object the vendor, walk away,
read_vendor, ...):

    py re/tools/frida/ac_vendor_close_probe.py --watch 90

Phase 2 (act once): create the --arm-file (its text is the expected vendor IID, or
"force" to call with no vendor open); on the next main-thread tick the probe calls
ClientUISystem::CloseVendor(GetUISystem(), false) and reports the post conditions.
"""
import argparse
import json
import os
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--watch", type=float, default=60.0)
    parser.add_argument("--arm-file", help="arm one close when this file appears")
    args = parser.parse_args()

    started = time.monotonic()

    def on_message(message, data):
        elapsed = round(time.monotonic() - started, 3)
        payload = message.get("payload") if message.get("type") == "send" else message
        print(json.dumps({"elapsed": elapsed, "payload": payload}, ensure_ascii=True),
              flush=True)

    session = ac_frida_target.attach()
    script = _load.load_script(session, "vendor_close_probe", on_message, HERE)
    try:
        deadline = time.monotonic() + args.watch
        while time.monotonic() < deadline:
            if args.arm_file and os.path.exists(args.arm_file):
                with open(args.arm_file, "r", encoding="ascii") as handle:
                    text = handle.read().strip()
                os.remove(args.arm_file)
                force = text == "force"
                expected = 0 if force else int(text, 0)
                print(json.dumps({"arm": script.exports_sync.arm_close(expected, force),
                                  "expected": hex(expected), "force": force},
                                 ensure_ascii=True), flush=True)
            time.sleep(0.1)
        print(json.dumps({"final_status": script.exports_sync.status()},
                         ensure_ascii=True), flush=True)
    finally:
        try:
            script.unload()
        except Exception:
            pass
        try:
            session.detach()
        except Exception:
            pass


if __name__ == "__main__":
    main()
