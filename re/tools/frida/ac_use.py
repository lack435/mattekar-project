#!/usr/bin/env python3
"""Verify object selection & use live: select an object, then use it (open a door).

Prereq: character in-world (ac_login.py). Get a door/lever/NPC iid from the bridge
(`py bridge/tools/shmem_read.py --objects 50` or the ac-bridge MCP list_objects) --
doors carry AC_OBJ_IS_DOOR (flags bit 3).

  py ac_use.py 0x800002F5           # select + use
  py ac_use.py 0x800002F5 --select  # select only (verifies via the selected-iid global)

Every address is prologue-checked before any call (re/offsets/object-selection-use.md
is static-verified; this script is the LIVE verification step).
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves use.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))


def looks_like_code(hexs: str) -> bool:
    parts = hexs.split()
    if not parts:
        return False
    return int(parts[0], 16) not in (0x00, 0xCC, 0xFF)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if not args:
        sys.exit(__doc__)
    iid = int(args[0], 0)
    select_only = "--select" in sys.argv

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("use", HERE))
    ready = {}
    sc.on("message", lambda mo, d: (ready.update(mo["payload"]) if mo.get("type") == "send"
          and mo["payload"].get("type") == "ready" else
          print("  [js]", mo.get("payload"))))
    sc.load()
    time.sleep(0.2)
    print(f"selected (before) = 0x{ready.get('selected', 0):08X}")

    # 1) prologue-verify every address before we trust it
    pro = sc.exports_sync.prologues()
    print("prologues:")
    ok = True
    for k, hexs in pro.items():
        good = looks_like_code(hexs)
        ok = ok and good
        print(f"  {k:22s} {hexs}   {'ok' if good else 'SUSPECT'}")
    if not ok:
        sys.exit("an address has a suspect prologue -- aborting before calling")

    # 2) does the iid resolve to a live weenie?
    w = sc.exports_sync.weenie(iid)
    print(f"\nGetWeenieObject(0x{iid:08X}) = {w}")
    if w == "0x0":
        sys.exit("iid does not resolve to a live weenie -- wrong id / out of range?")

    # 3) select -- verifiable client-side via the selected-iid global
    sel = sc.exports_sync.select(iid)
    print(f">>> SetSelectedObject(0x{iid:08X}, 0)  -> selected global = 0x{sel:08X}  "
          f"{'MATCH' if sel == iid else 'MISMATCH'}")

    # 4) use -- the server takes over (watch the door open / NPC respond in-client)
    if not select_only:
        print(f">>> ItemHolder::UseObject(0x{iid:08X}, 0, 0)")
        sc.exports_sync.use(iid)
        print("    sent -- watch the client: door motion / use response comes from the "
              "server (UseDone). If nothing happens, check the emulator log for "
              "GameAction 0x0036.")
        time.sleep(2.0)

    try:
        sc.unload()
    except Exception:
        pass
    s.detach()


if __name__ == "__main__":
    main()
