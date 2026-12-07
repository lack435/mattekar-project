#!/usr/bin/env python3
"""PROBE: dump the local player's CMotionInterp so we can locate forward_command.

The Chorizite MovementManager getter addresses are mid-instruction in our build, so we
read motion state by DIRECT memory walk: player -> CPhysicsObj+196 (movement_manager) ->
the field pointing at the CMotionInterp (validated by its physics_obj==player). One-shot:
prints the minterp pointer, which MovementManager field held it, and a hex dump of the
CMotionInterp. Diff a standing dump against a walking one (drive a walk with
ac_setmotion.py) to find forward_command -- the dword that becomes a WalkForward id.

Prereq: a character in-world (ac_login.py). Pure reads -- safe to run live.

  py ac_motion_probe.py            # one-shot read() dump
  py ac_motion_probe.py --sample 12  # poll 12s; drive an attack/cast to capture the action
"""
import argparse
import json
import os
import sys

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    ap = argparse.ArgumentParser(description="probe the local player's motion state")
    ap.add_argument("--sample", type=float, metavar="SECONDS",
                    help="poll for SECONDS and print every distinct motion-state snapshot "
                         "(drive an attack/cast during the window to capture the action)")
    ap.add_argument("--hook", type=float, metavar="SECONDS",
                    help="hook CPhysicsObj::DoMotion for SECONDS and log every motion command "
                         "played (drive an attack/cast/emote during the window)")
    ap.add_argument("--movers", type=float, metavar="SECONDS",
                    help="poll ALL movers' motion state for SECONDS; report objects whose state "
                         "changed (provoke a creature to capture its action representation)")
    ap.add_argument("--actionstamp", type=float, metavar="SECONDS",
                    help="watch the player's CMotionInterp tail for a per-action counter "
                         "(auto-attack the same height to find the dword that ticks per swing)")
    ap.add_argument("--framewatch", type=float, metavar="SECONDS",
                    help="poll get_curr_frame_number to measure the client's real animation loop "
                         "rate (stand still in a stance during the window); fixed 16ms poll, "
                         "ignores --interval")
    ap.add_argument("--interval", type=int, default=40, help="poll interval ms (default 40)")
    args = ap.parse_args()

    s = ac_frida_target.attach()
    sc = s.create_script(open(os.path.join(HERE, "motion.js")).read())
    sc.on("message", lambda mo, d: print("  [js]", mo.get("payload"), file=sys.stderr)
          if mo.get("type") == "send" else None)
    sc.load()
    if args.framewatch:
        r = sc.exports_sync.framewatch(int(args.framewatch * 1000), 16)
    elif args.actionstamp:
        r = sc.exports_sync.actionstamp(int(args.actionstamp * 1000), args.interval)
    elif args.hook:
        r = sc.exports_sync.hookmotion(int(args.hook * 1000))
    elif args.movers:
        r = sc.exports_sync.samplemovers(int(args.movers * 1000), args.interval)
    elif args.sample:
        r = sc.exports_sync.sample(int(args.sample * 1000), args.interval)
    else:
        r = sc.exports_sync.read()
    print(json.dumps(r, indent=2))
    s.detach()


if __name__ == "__main__":
    main()
