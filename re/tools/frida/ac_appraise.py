#!/usr/bin/env python3
"""Pin CM_Examine::SendNotice_SetAppraiseInfo (RVA 0x2B05B0) for the ADR 0013 appraisal
producer: report its arity (terminating `ret N`) and capture its args on a live examine.

  py ac_appraise.py               # examine the currently selected target
  py ac_appraise.py 0x80000abc    # examine an explicit object iid

The bridge owns this leaf now. Eject it first (`rebuild_bridge(inject_after=false)` via
the ac-bridge MCP server); appraise_probe.js refuses to stack a Frida interceptor on
top of MinHook and will otherwise capture no calls.
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves appraise_probe.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    argv = sys.argv[1:]
    target = int(argv[0], 0) if argv else None

    events = []

    def on_message(mo, data):
        if mo.get("type") != "send":
            print(f"  [JS ERR] {mo}")
            return
        p = mo["payload"]
        if p.get("type") == "pump":
            # The EndScene pump is what runs examine() on the main thread. Without it
            # examine() rejects, so say so plainly rather than letting it look like the
            # server simply never answered.
            if p.get("ok"):
                print(f"pump: EndScene @ {p['endScene']} (d3d9+{p['rva']})")
            else:
                print(f"  [PUMP FAILED] {p.get('error')} -- examine() will be refused")
        elif p.get("type") == "ready":
            print(f"ready: selected=0x{p['selected']:08X}")
        elif p.get("type") == "appraise":
            events.append(p)
            print(f"  [APPRAISE] ecx={p['ecx']} ecxDeref="
                  f"{('0x%08X' % p['ecxDeref']) if p.get('ecxDeref') is not None else None} "
                  f"selected=0x{p['selected']:08X} retAddr={p.get('retAddr')}")
            for ln in p.get("callerCleanup", []):
                print(f"      caller: {ln}")
            for i, s in enumerate(p["slots"]):
                u = s.get("u")
                us = f"0x{u:08X}" if isinstance(u, int) else str(u)
                head = f"  -> [{s['head']}]" if s.get("head") else ""
                print(f"      arg[{i}] = {us}{head}")
        else:
            print(f"  {p}")

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("appraise_probe", HERE))
    sc.on("message", on_message)
    sc.load()
    time.sleep(0.2)
    try:
        ar = sc.exports_sync.arity()
        print(f"\nARITY: {ar}")
        if isinstance(ar, dict) and ar.get("mnemonic"):
            op = (ar.get("opStr") or "").strip()
            if op:
                n = int(op, 0)
                print(f"  -> callee-cleaned `ret {op}` = {n} bytes = {n // 4} stack arg(s) "
                      f"(stdcall/thiscall)")
            else:
                print("  -> bare `ret` (cdecl / caller-cleaned) -- arg count not from the ret")

        sel = sc.exports_sync.selected()
        iid = target if target is not None else sel
        print(f"\n>>> examine(0x{iid:08X})  (selected baseline = 0x{sel:08X})")
        if not iid:
            print("nothing selected and no iid given -- select a target or pass an iid")
            return 1
        r = sc.exports_sync.examine(iid)
        print(f"    examine -> {r}; watching 8s for the server's SetAppraiseInfo...")
        time.sleep(8.0)
    finally:
        try:
            sc.unload()
        except Exception:
            pass
        try:
            s.detach()
        except Exception:
            pass

    print(f"\n==== RESULT: {len(events)} SetAppraiseInfo call(s) captured ====")
    return 0 if events else 1


if __name__ == "__main__":
    main()
