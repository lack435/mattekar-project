#!/usr/bin/env python3
"""PROBE: prove the local player's vitals source + semantics (health/stamina/mana,
current + max) by direct memory walk, cross-checked against the client's own getter.

Resolves player -> ACCWeenieObject -> CACQualities -> AttributeCache -> the three
SecondaryAttributes, reads _current_level directly, and calls the client's own
CACQualities::InqAttribute2nd getter for STypeAttribute2nd 1..6 so we can see which
stype yields the CURRENT value and which yields the buffed MAX. All offsets are
static-decoded from acclient.exe (re/offsets/player-vitals.md).

Pure reads + one pure Inq getter -- safe to run live. Prereq: a character in-world.

  py ac_vitals_probe.py                 # one-shot snapshot
  py ac_vitals_probe.py --sample 20     # poll 20s; drive damage/heal to capture deltas
  py ac_vitals_probe.py --out cap.json  # also write the JSON to a file
"""
import argparse
import json
import os
import sys

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    ap = argparse.ArgumentParser(description="probe the local player's vitals")
    ap.add_argument("--sample", type=float, metavar="SECONDS",
                    help="poll for SECONDS and record every distinct vitals snapshot "
                         "(take damage / heal / drain stamina during the window)")
    ap.add_argument("--interval", type=int, default=100, help="poll interval ms (default 100)")
    ap.add_argument("--out", metavar="PATH", help="also write the JSON result to PATH")
    args = ap.parse_args()

    s = ac_frida_target.attach()
    sc = s.create_script(open(os.path.join(HERE, "vitals.js")).read())
    sc.on("message", lambda mo, d: print("  [js]", mo.get("payload"), file=sys.stderr)
          if mo.get("type") == "send" else print("  [js-error]", mo, file=sys.stderr))
    sc.load()
    if args.sample:
        r = sc.exports_sync.sample(int(args.sample * 1000), args.interval)
    else:
        r = sc.exports_sync.read()
    s.detach()

    text = json.dumps(r, indent=2)
    print(text)
    if args.out:
        with open(args.out, "w", encoding="ascii") as f:
            f.write(text + "\n")
        print(f"\n[wrote {args.out}]", file=sys.stderr)


if __name__ == "__main__":
    main()
