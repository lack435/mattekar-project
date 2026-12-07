#!/usr/bin/env python3
"""Calibrate the camera VIEW-matrix orientation convention against the player.

Dumps, per sample, the full row-major D3D9 VIEW matrix together with the player's
origin + heading, the decoded camera eye (-t.Rt), and -- for each candidate "look"
axis (rows and columns of the rotation, both signs) -- its yaw/pitch. The point:
in FIRST PERSON the camera's look is HORIZONTAL (pitch ~ 0) and its yaw matches the
player heading, so the candidate that is horizontal-and-heading-aligned IS the
forward axis. (Eject the bridge first so Frida's hook is alone.)

Usage:  py re/tools/frida/ac_viewcal.py [--seconds N]
   Then in the client: go FIRST PERSON (numpad .), face/move a clear direction,
   hold; then try third-person and an overhead for contrast.
"""
import argparse
import math
import os
import sys
import time

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import _load  # noqa: E402

# cam_correlate.js `#include`s _endscene.js, so it MUST be loaded via _load.read_script():
# a plain open().read() would leave the marker an unsubstituted comment.
SCRIPT = "cam_correlate"
PROC = "acclient.exe"


def eye(v):  # camera world pos = -t . Rt  (t dotted with ROWS of R)
    return (-(v[12]*v[0] + v[13]*v[1] + v[14]*v[2]),
            -(v[12]*v[4] + v[13]*v[5] + v[14]*v[6]),
            -(v[12]*v[8] + v[13]*v[9] + v[14]*v[10]))


def yawpitch(x, y, z):
    n = math.sqrt(x*x + y*y + z*z) or 1.0
    x, y, z = x/n, y/n, z/n
    return math.degrees(math.atan2(y, x)), math.degrees(math.asin(max(-1.0, min(1.0, z))))


def heading(q):
    return math.degrees(2.0 * math.atan2(q["z"], q["w"]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=30.0)
    args = ap.parse_args()

    session = ac_frida_target.attach(PROC)
    script = session.create_script(_load.read_script(SCRIPT))

    last = [None]
    n = [0]
    cnt = {"frame": 0, "noview": 0, "noplayer": 0, "uipass": 0, "kept": 0}

    def on_message(msg, _data):
        if msg.get("type") != "send":
            return
        p = msg["payload"]
        if p.get("type") == "info":
            print(f"objMaintGlobal={p.get('objMaintGlobal')}\n")
            return
        if p.get("type") == "pump":
            # Only sent on failure: EndScene did not resolve, so no hook was installed
            # and no samples will arrive. There is deliberately no fallback RVA.
            print(f"EndScene did NOT resolve: {p.get('error')}\n"
                  f"  no hook installed -- refusing to attach to a guessed address.",
                  file=sys.stderr)
            return
        if p.get("type") != "frame":
            return
        cnt["frame"] += 1
        v, proj, pl = p.get("view"), p.get("proj"), p.get("player")
        if not v:
            cnt["noview"] += 1; return
        if not pl:
            cnt["noplayer"] += 1; return
        if not proj or proj[5] <= 0.5:
            cnt["uipass"] += 1; return
        ex, ey, ez = eye(v)
        po = pl["origin"]
        hd = math.hypot(ex - po["x"], ey - po["y"])
        # dedup on coarse change; label (don't drop) likely Y-up tooltip swaps so the
        # output still shows clean scene samples for picking.
        sig = (round(ex, 1), round(ey, 1), round(ez, 1))
        if sig == last[0]:
            return
        last[0] = sig
        cnt["kept"] += 1
        n[0] += 1
        if hd > 20.0:
            mode = "SWAP"
        elif hd < 1.0:
            mode = "1ST"
        elif (ez - po["z"]) > 8.0:
            mode = "OVHD"
        else:
            mode = "3RD"
        # forward = VIEW col1 = (v[1],v[5],v[9]); show its yaw/pitch (one line per pass)
        fyw, fpt = yawpitch(v[1], v[5], v[9])
        print(f"[{mode:>4}] hd={hd:5.1f} dz={ez-po['z']:7.1f} hdg={heading(pl['quat']):+6.1f}  "
              f"eye=({ex:7.1f},{ey:7.1f},{ez:7.1f})  fwd yaw={fyw:+6.1f} pitch={fpt:+6.1f}")

    script.on("message", on_message)
    script.load()
    print(f"calibrating for {args.seconds:.0f}s -- go FIRST PERSON, face a direction, then 3rd/overhead...\n")
    time.sleep(args.seconds)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()
    print(f"\ndone ({n[0]} picks).  frames={cnt['frame']} noview={cnt['noview']} "
          f"noplayer={cnt['noplayer']} uipass={cnt['uipass']} kept={cnt['kept']}")


if __name__ == "__main__":
    sys.exit(main())
