#!/usr/bin/env python3
"""P0 spike part 2 for ADR 0012: withhold the load-complete ack, then replay it.

  py ac_loadcomplete_suppress.py [hold_seconds]   # default 8s

Triggers a lifestone recall, suppresses the 0xA1 ack the client fires when it exits
portal space, and replays it `hold_seconds` later from the EndScene (main) thread.

Expected timeline:
  ~16-23s  leaf_suppressed   (client tried to ack; we withheld -- NO ack_on_wire yet)
  +hold    replaying         (we call the original leaf)
  +hold    ack_on_wire       (the 0xA1 now reaches the server)

That gap is the whole feature: the server's teleport lock stays held while we withhold,
and releases when we replay. The hold doubles as the fail-safe (kept << ACE's 5-min
teleport watchdog), so a bug cannot strand the character in portal space.
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves the script's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    hold_s = float(sys.argv[1]) if len(sys.argv) > 1 else 8.0
    events = []
    t0 = time.monotonic()

    def on_message(mo, data):
        t = time.monotonic() - t0
        if mo.get("type") != "send":
            print(f"  {t:6.2f}s [JS ERR] {mo}")
            return
        p = mo["payload"]
        events.append((t, p))
        k = p.get("type")
        if k == "leaf_suppressed":
            print(f"  {t:6.2f}s [SUPPRESSED] client fired the ack leaf; 0xA1 withheld")
        elif k == "replaying":
            print(f"  {t:6.2f}s [REPLAY] calling original leaf after {p['heldForMs']} ms")
        elif k == "ack_on_wire":
            print(f"  {t:6.2f}s [ACK 0xA1 -> SERVER] stamp=0x{p['stamp']:08X} len={p['len']}")
        elif k == "js_err":
            print(f"  {t:6.2f}s [JS ERR] {p.get('err')}")

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("loadcomplete_suppress", HERE))
    sc.on("message", on_message)
    sc.load()
    time.sleep(0.2)
    try:
        # Gate the invasive leaf replaceFast on a sane, un-trampolined prologue.
        pro = sc.exports_sync.prologues()
        print("prologues (must be sane code, and the leaf must NOT already be 0xE9):")
        bad = False
        for k, hexs in pro.items():
            first = int(hexs.split()[0], 16)
            suspect = first in (0x00, 0xCC, 0xFF) or (k == "LoginCompleteLeaf" and first == 0xE9)
            bad = bad or suspect
            print(f"  {k:20s} {hexs}   {'SUSPECT' if suspect else 'ok'}")
        if bad:
            sys.exit("aborting: a target prologue is suspect (leaf already hooked?) -- "
                     "will not install the suppress replace")
        print(f"armed = {sc.exports_sync.arm()}")
        print(f"hold = {sc.exports_sync.set_hold(int(hold_s * 1000))} ms")
        print(">>> Event_TeleToLifestone()  (recall; ~14-18s windup, then teleport)")
        print(f"    returned: {sc.exports_sync.tele_to_lifestone()}")
        t_end = time.monotonic() + 45.0
        while time.monotonic() < t_end:
            time.sleep(0.15)
    finally:
        try:
            sc.unload()
        except Exception:
            pass
        try:
            s.detach()
        except Exception:
            pass

    supp = [p for _, p in events if p.get("type") == "leaf_suppressed"]
    repl = [p for _, p in events if p.get("type") == "replaying"]
    acks = [(t, p) for t, p in events if p.get("type") == "ack_on_wire"]
    print("\n==== RESULT ====")
    print(f"  suppressed : {len(supp)}    replayed : {len(repl)}    acks on wire : {len(acks)}")
    if supp and repl and len(acks) == 1:
        t_supp = next(t for t, p in events if p.get("type") == "leaf_suppressed")
        t_ack = acks[0][0]
        print(f"  => ack withheld at {t_supp:.2f}s, reached server at {t_ack:.2f}s "
              f"(held {t_ack - t_supp:.1f}s). Intercept-and-replay WORKS.")
        rc = 0
    else:
        print("  => unexpected pattern; inspect the log.")
        rc = 1
    logpath = os.path.join(HERE, "loadcomplete_suppress_log.txt")
    with open(logpath, "w") as f:
        for t, ev in events:
            f.write(f"{t:7.3f}  {ev}\n")
    print(f"  event log: {logpath}")
    sys.exit(rc)


if __name__ == "__main__":
    main()
