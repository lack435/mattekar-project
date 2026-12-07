#!/usr/bin/env python3
"""PROVEN PoC: drive the character by calling ACCmdInterp::SetMotion directly.

No keyboard, no foreground. Finds the ACCmdInterp instance by scanning for its
vtable (validated by instance+8 == player CPhysicsObj), then calls
SetMotion(instance, motion, fOn) on the main thread (via the EndScene hook).

  py ac_setmotion.py                 # walk forward 2s, then stop
  py ac_setmotion.py 0x6500000d 1.5  # turn right for 1.5s
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves setmotion.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))
MOTIONS = {  # Chorizite _AcClient.cs
    "fwd": 0x45000005, "back": 0x45000006, "run": 0x44000007,
    "turnL": 0x6500000E, "turnR": 0x6500000D, "strafeL": 0x65000010, "strafeR": 0x6500000F,
}


def dist(a, b):
    return ((a["x"] - b["x"]) ** 2 + (a["y"] - b["y"]) ** 2 + (a["z"] - b["z"]) ** 2) ** 0.5


def main():
    motion = int(sys.argv[1], 16) if len(sys.argv) > 1 else MOTIONS["fwd"]
    hold = float(sys.argv[2]) if len(sys.argv) > 2 else 2.0

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("setmotion", HERE))
    # "pump" included: a failed EndScene resolve means set_motion never runs, and this
    # is the only place that says why.
    sc.on("message", lambda mo, d: print("  [js]", mo.get("payload")) if mo.get("type") == "send"
          and mo["payload"].get("type") in ("warn", "callerr", "pump") else None)
    sc.load()

    inst = sc.exports_sync.find_instance()
    if not inst:
        sys.exit("ACCmdInterp instance not found (in-world?)")
    print(f"ACCmdInterp instance = {inst}, player = {sc.exports_sync.player()}")

    o0 = sc.exports_sync.origin()
    print(f"origin before: {o0}")
    print(f"\n>>> SetMotion(0x{motion:08x}, ON) for {hold}s  [no input]")
    sc.exports_sync.set_motion(inst, motion, 1)
    t = 0.0
    while t < hold:
        time.sleep(0.25); t += 0.25
        oi = sc.exports_sync.origin()
        print(f"  t+{t:.2f}s {oi} moved={dist(o0, oi):.3f}")
    print(f">>> SetMotion(0x{motion:08x}, OFF)")
    sc.exports_sync.set_motion(inst, motion, 0)
    time.sleep(0.5)
    o1 = sc.exports_sync.origin()
    print(f"\norigin after: {o1}  TOTAL moved={dist(o0, o1):.3f}")

    try:
        sc.unload()
    except Exception:
        pass
    s.detach()


if __name__ == "__main__":
    main()
