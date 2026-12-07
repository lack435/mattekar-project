#!/usr/bin/env python3
"""Verify ACCWeenieObject::GetObjectName (RVA 0x18F510) for the ADR 0013 P1
selection channel -- the one leaf P0 (#267) did not cover, because the
RecvNotice_SelectionChanged handler takes no name arg.

  py ac_selection_name.py                 # sweep name args on the current selection
  py ac_selection_name.py 0x80000abc      # sweep on an explicit object iid
  py ac_selection_name.py 0x80000abc 20   # then watch 20s of the client's own calls

ACTIVE: resolves the weenie (CObjectMaint weenie table, exactly as the bridge does)
and calls GetObjectName with candidate (NameType, int) pairs -- the pair that yields
the object's display name is what the bridge uses.
PASSIVE: logs the (NameType, int) the client itself passes, the authoritative source.
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    argv = sys.argv[1:]
    target = int(argv[0], 0) if argv else None
    watch = float(argv[1]) if len(argv) > 1 else 8.0

    client_calls = []

    def on_message(mo, data):
        if mo.get("type") != "send":
            print(f"  [JS ERR] {mo}")
            return
        p = mo["payload"]
        if p.get("type") == "ready":
            print(f"ready: base={p['base']} selected=0x{p['selected']:08X}")
        elif p.get("type") == "client_call":
            client_calls.append(p)
            print(f"  [CLIENT] iid=0x{p['iid']:08X} NameType={p['nt']} int={p['i']} "
                  f"name={p['name']!r}")

    s = ac_frida_target.attach()
    sc = s.create_script(open(os.path.join(HERE, "selection_name_probe.js")).read())
    sc.on("message", on_message)
    sc.load()
    time.sleep(0.2)
    try:
        sel = sc.exports_sync.selected()
        print(f"selected (baseline) = 0x{sel:08X}")
        iid = target if target is not None else sel
        if not iid:
            print("no object selected and no iid given -- select a creature or pass an iid")
            return 1
        print(f"\n>>> nameof(0x{iid:08X})  (resolve weenie + sweep NameType/int)")
        r = sc.exports_sync.nameof(iid)
        if not r["weenie"]:
            print(f"    weenie NOT resolved for 0x{iid:08X} (not in the weenie table)")
        else:
            print(f"    weenie=0x{r['weenie']:08X}")
            for row in r["results"]:
                print(f"      NameType={row['nt']} int={row['i']} -> {row['name']!r}")
        print(f"\n--watch {watch:.0f}s: select/hover objects in-game to see the client's own calls")
        time.sleep(watch)
    finally:
        try:
            sc.unload()
        except Exception:
            pass
        try:
            s.detach()
        except Exception:
            pass

    print("\n==== RESULT ====")
    print(f"  client GetObjectName calls observed: {len(client_calls)}")
    return 0


if __name__ == "__main__":
    main()
