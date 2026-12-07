#!/usr/bin/env python3
"""PoC: make the character jump by calling ClientCombatSystem directly.

AC jump = charge/release: CommenceJump() starts the power build, the level rises
over real time, DoJump(false) leaps with that power. We verify the addresses
(prologue dump), then drive a charged jump on the main thread (via EndScene) and
watch the player Z rise.

  py ac_jump.py            # ~0.6s charge then jump
  py ac_jump.py 0.0        # tap (minimal charge)
  py ac_jump.py 1.2        # long charge (higher hop)
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves jump.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))


def looks_like_code(hexs: str) -> bool:
    # hexs like "8b ff 55 8b ec ...". Reject obvious non-code: empty, or a first
    # byte of 0x00 / 0xCC (int3 padding) / 0xFF filler.
    parts = hexs.split()
    if not parts:
        return False
    return int(parts[0], 16) not in (0x00, 0xCC, 0xFF)


def main():
    charge = float(sys.argv[1]) if len(sys.argv) > 1 else 0.6

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("jump", HERE))
    ready = {}
    sc.on("message", lambda mo, d: (ready.update(mo["payload"]) if mo.get("type") == "send"
          and mo["payload"].get("type") == "ready" else
          print("  [js]", mo.get("payload"))))
    sc.load()
    time.sleep(0.2)
    print(f"ClientCombatSystem = {ready.get('combatSystem')}  z0 = {ready.get('z')}")

    # 1) prologue-verify every address before we trust it
    pro = sc.exports_sync.prologues()
    print("prologues:")
    ok = True
    for k, hexs in pro.items():
        good = looks_like_code(hexs)
        ok = ok and good
        print(f"  {k:20s} {hexs}   {'ok' if good else 'SUSPECT'}")
    if not ok:
        sys.exit("an address has a suspect prologue -- aborting before calling")

    z0 = sc.exports_sync.z()
    print(f"\n>>> CommenceJump()  (charge {charge}s)")
    cs = sc.exports_sync.commence()
    print(f"    combat system = {cs}")
    t = 0.0
    while t < charge:
        time.sleep(0.1); t += 0.1
        print(f"    t+{t:.1f}s power={sc.exports_sync.power():.3f} z={sc.exports_sync.z():.3f}")
    print(">>> DoJump(autonomous=1)  (release)")
    sc.exports_sync.do_jump(1)

    # watch the arc
    zmax = z0
    for i in range(20):
        time.sleep(0.1)
        z = sc.exports_sync.z()
        if z is not None:
            zmax = max(zmax, z)
        if i % 3 == 0:
            print(f"    +{(i+1)*0.1:.1f}s z={z:.3f}  (rise={z - z0:+.3f})")
    print(f"\nz0={z0:.3f}  zmax={zmax:.3f}  PEAK RISE = {zmax - z0:+.3f}  "
          f"=> {'JUMPED' if zmax - z0 > 0.05 else 'no movement'}")

    try:
        sc.unload()
    except Exception:
        pass
    s.detach()


if __name__ == "__main__":
    main()
