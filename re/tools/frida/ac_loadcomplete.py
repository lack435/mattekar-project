#!/usr/bin/env python3
"""P0 spike for ADR 0012: prove the load-complete ack is game action 0x00A1 emitted
by Event_LoginCompleteNotification @ 0x2A22A0, and that a TELEPORT routes through it.

Run with the `py` launcher (frida lives under Python 3.14 here):

  py ac_loadcomplete.py            # trigger a lifestone recall, watch the leaf + wire
  py ac_loadcomplete.py --watch 20 # observe only (no teleport); watch N seconds
                                   # (use this to also capture the INITIAL-LOGIN 0xA1)

Ground truth:
  * loadcomplete_sent = a 0xA1 order left the client for the server (the ack).
  * leaf_enter.backtrace = who called the leaf -- login vs teleport (SmartBox::UseTime
    ~acclient+0x554B0 / gmSmartBoxUI ~acclient+0xD7A90 => teleport;
    SendLoginCompleteNotification ~acclient+0x163C30 => login).
  * teleport_in_progress toggles true across the portal-space window.

GO/NO-GO: a teleport must produce leaf_enter AT 0x2A22A0 *and* a loadcomplete_sent,
with a teleport-origin backtrace. If the 0xA1 appears with NO leaf_enter, the teleport
ack does not pass through 0x2A22A0 and the hook target must change (NO-GO).
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves the script's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))


def looks_like_code(hexs: str) -> bool:
    parts = hexs.split()
    return bool(parts) and int(parts[0], 16) not in (0x00, 0xCC, 0xFF)


def _detach(sc, s):
    try:
        sc.unload()
    except Exception:
        pass
    try:
        s.detach()
    except Exception:
        pass


def main():
    argv = sys.argv[1:]
    dest = "marketplace" if "--marketplace" in argv else "lifestone"
    argv = [a for a in argv if a != "--marketplace"]
    watch_only = False
    watch_secs = 20.0
    if "--watch" in argv:
        i = argv.index("--watch")
        watch_only = True
        try:
            watch_secs = float(argv[i + 1])
            del argv[i:i + 2]
        except (IndexError, ValueError):
            del argv[i:i + 1]

    events = []          # (t, payload) in order
    t0 = time.monotonic()

    def on_message(mo, data):
        t = time.monotonic() - t0
        if mo.get("type") != "send":
            events.append((t, {"type": "js_err", "raw": str(mo)}))
            print(f"  {t:6.2f}s [JS ERR] {mo}")
            return
        p = mo["payload"]
        events.append((t, p))
        kind = p.get("type")
        if kind == "loadcomplete_sent":
            print(f"  {t:6.2f}s [ACK 0xA1 -> SERVER] LoginComplete order sent "
                  f"(len={p['len']} stamp=0x{p['stamp']:08X})")
        elif kind == "leaf_enter":
            print(f"  {t:6.2f}s [LEAF ENTER] Event_LoginCompleteNotification (0x2A22A0)")
            for f in p.get("backtrace", []):
                print(f"             {f}")
        elif kind == "weenie_order":
            print(f"  {t:6.2f}s [order] opcode=0x{p['opcode']:X} len={p['len']}")
        elif kind == "js_err":
            print(f"  {t:6.2f}s [JS ERR] {p.get('err')}")

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("loadcomplete_probe", HERE))
    sc.on("message", on_message)
    sc.load()
    time.sleep(0.2)
    try:
        rc = _run(sc, events, watch_only, watch_secs, dest)
    finally:
        _detach(sc, s)
    sys.exit(rc)


def _poll_tip(sc):
    try:
        return sc.exports_sync.teleport_in_progress()
    except Exception as e:
        return f"err:{e}"


def _run(sc, events, watch_only, watch_secs, dest="lifestone"):
    pro = sc.exports_sync.prologues()
    print("prologues (verify sane code before hooking/calling):")
    ok = True
    for k, hexs in pro.items():
        good = looks_like_code(hexs)
        ok = ok and good
        print(f"  {k:20s} {hexs}   {'ok' if good else 'SUSPECT'}")
    if not ok:
        sys.exit("a target has a suspect prologue -- aborting")

    print(f"\nSmartBox* = {sc.exports_sync.smartbox_ptr()}")
    print(f"teleport_in_progress (baseline) = {_poll_tip(sc)}")

    if watch_only:
        print(f"\n--watch: observing {watch_secs:.0f}s, sending nothing. "
              "Trigger a teleport/recall in-game (or restart to catch the login 0xA1).")
        _watch(sc, events, watch_secs)
    elif dest == "marketplace":
        print("\n>>> CM_Character::Event_TeleToMarketplace()  (recall to Marketplace dungeon -- cross-landblock)")
        accepted = sc.exports_sync.tele_to_marketplace()
        print(f"    leaf returned: {accepted}  (AC recall has a ~14-18s windup)")
        _watch(sc, events, 45.0, watch_tip=True)
    else:
        print("\n>>> CM_Character::Event_TeleToLifestone()  (recall to bound lifestone)")
        accepted = sc.exports_sync.tele_to_lifestone()
        print(f"    leaf returned: {accepted}  (AC recall has a ~14-18s windup)")
        _watch(sc, events, 45.0, watch_tip=True)

    return _report(events)


def _watch(sc, events, secs, watch_tip=False):
    t_end = time.monotonic() + secs
    last_tip = None
    while time.monotonic() < t_end:
        if watch_tip:
            tip = _poll_tip(sc)
            if tip != last_tip:
                print(f"  {time.monotonic() - _T0[0]:6.2f}s [teleport_in_progress] {last_tip} -> {tip}")
                last_tip = tip
        time.sleep(0.15)


def _report(events):
    leaves = [p for _, p in events if p.get("type") == "leaf_enter"]
    acks = [p for _, p in events if p.get("type") == "loadcomplete_sent"]
    print("\n==== RESULT ====")
    print(f"  leaf_enter (0x2A22A0) hits : {len(leaves)}")
    print(f"  0xA1 acks on the wire      : {len(acks)}")
    if acks and leaves:
        print("  => 0xA1 fired AND went through the leaf. Backtrace(s) above show the caller.")
        verdict = 0
    elif acks and not leaves:
        print("  => 0xA1 fired but NOT through 0x2A22A0 -- NO-GO for this hook target.")
        verdict = 2
    elif leaves and not acks:
        print("  => leaf entered but no 0xA1 on the wire -- unexpected; inspect the log.")
        verdict = 3
    else:
        print("  => neither fired. No teleport/login observed in the window.")
        verdict = 1
    logpath = os.path.join(HERE, "loadcomplete_log.txt")
    with open(logpath, "w") as f:
        for t, ev in events:
            f.write(f"{t:7.3f}  {ev}\n")
    print(f"  event log: {logpath} ({len(events)} events)")
    return verdict


_T0 = [time.monotonic()]

if __name__ == "__main__":
    _T0[0] = time.monotonic()
    main()
