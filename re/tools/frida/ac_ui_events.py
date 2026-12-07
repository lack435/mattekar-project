#!/usr/bin/env python3
"""P0 spike for ADR 0013: prove the client's TYPED game-event handlers are hookable
upstream of combat-log string composition -- so the bridge can publish
{ Source, Target, Magnitude, DamageType } instead of parsing rendered text -- and
disambiguate the duplicate RecvNotice_SelectionChanged RVA.

Run with the `py` launcher (frida lives under Python 3.14 here):

  py ac_ui_events.py --watch 30            # passive: observe while playing manually
  py ac_ui_events.py select 0x50000123     # drive a select; watch selection+health
  py ac_ui_events.py attack auto 2 1.0     # select(auto)+attack (equipped-weapon mode)
  py ac_ui_events.py attack 0x5000... 2 1.0
  py ac_ui_events.py attack auto 2 1.0 4   # force MISSILE mode (5th arg overrides)
  py ac_ui_events.py examine 0x50000123    # drive an examine; watch SetAppraiseInfo

height: 1=HIGH 2=MEDIUM 3=LOW.  power: 0..1 (explicit release).
Find a target iid with:  python bridge/tools/shmem_read.py --objects 16
or the ac-bridge MCP list_objects tool.

GO/NO-GO (ADR 0013 P0):
  GO   = a real melee hit produces attacker_notify with a sane decoded tuple
         (name string, DAMAGE_TYPE enum value, hp > 0), and a select produces
         selection_changed identifying WHICH duplicate RVA is the world-object
         selection leaf, and an examine produces appraise_info.
  NO-GO = hits happen in-game (combat log shows damage) but attacker_notify
         never fires -- the handler RVA/signature is wrong; re-derive.
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves ui_events_probe.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))

# DAMAGE_TYPE names for sanity-reading decoded events (re/chorizite/enums.md).
DAMAGE_TYPE = {
    0x1: "SLASH", 0x2: "PIERCE", 0x4: "BLUDGEON", 0x8: "COLD", 0x10: "FIRE",
    0x20: "ACID", 0x40: "ELECTRIC", 0x80: "HEALTH", 0x100: "STAMINA",
    0x200: "MANA", 0x400: "NETHER", 0x10000000: "BASE",
}

# COMBAT_MODE enum (re/chorizite/enums.md): what stance the equipped weapon uses.
COMBAT_MODE = {1: "PEACE", 2: "MELEE", 4: "MISSILE", 8: "MAGIC"}


def looks_like_code(hexs: str) -> bool:
    parts = (hexs or "").split()
    return bool(parts) and int(parts[0], 16) not in (0x00, 0xCC)


def dt_name(v):
    return DAMAGE_TYPE.get(v, f"0x{v:X}")


def _pname(p):
    """Resolved PStringBase name string ('' if the buffer was empty/unreadable)."""
    return (p.get("name") or {}).get("name")


def fmt_event(p):
    k = p.get("type")
    if k == "attacker_notify":
        return (f"[ATTACKER->] you hit '{_pname(p)}' "
                f"dtype={dt_name(p['dtype'])} hp={p['hp']} php={p.get('php')} "
                f"crit={p['critical']} cond={p.get('conditions')}")
    if k == "defender_notify":
        return (f"[<-DEFENDER] '{_pname(p)}' hit you "
                f"dtype={dt_name(p['dtype'])} hp={p['hp']} part={p.get('part')} "
                f"crit={p['critical']}")
    if k == "evasion_attacker":
        return f"[EVADE->] '{_pname(p)}' evaded you"
    if k == "evasion_defender":
        return f"[<-EVADE] you evaded '{_pname(p)}'"
    if k in ("attack_sent_melee", "attack_sent_missile"):
        return (f"[ATTACK SENT {k[12:]}] target=0x{p['target']:08X} "
                f"height={p['height']} power={p.get('power')}")
    if k == "victim_notify":
        return f"[VICTIM] size={p['size']} head={p.get('head')}"
    if k == "player_death":
        return f"[DEATH] size={p['size']}"
    if k == "query_health":
        h = p.get("health")
        hs = f"{h:.4f}" if isinstance(h, (int, float)) else str(h)  # slot may read null
        return (f"[HEALTH] target=0x{p['target']:08X} health={hs} "
                f"selected=0x{p['selected']:08X}")
    if k == "selection_changed":
        return f"[SELCHANGE {p['which']}] selected=0x{p['selected']:08X}"
    if k == "appraise_info":
        return f"[APPRAISE] ecx={p.get('ecx')} slots={p.get('slots')}"
    if k == "install_skip":
        return f"[SKIP] {p['name']}: {p['reason']} ({p.get('hex')})"
    if k in ("callerr", "warn"):
        return f"[{k.upper()}] {p.get('msg')}"
    if k == "pump":
        # Without the EndScene pump the passive hooks still fire, but every driver
        # export (select/attack/examine) rejects -- so this must not be silent.
        return (f"[PUMP] EndScene={p.get('endScene')} rva={p.get('rva')}" if p.get("ok")
                else f"[PUMP FAILED] {p.get('error')} -- driver exports will reject; "
                     f"passive hooks unaffected")
    return None


def main():
    argv = sys.argv[1:]
    mode = argv[0] if argv else "--watch"

    events = []
    t0 = time.monotonic()

    def on_message(mo, data):
        t = time.monotonic() - t0
        if mo.get("type") != "send":
            events.append((t, {"type": "js_err", "raw": str(mo)}))
            print(f"  {t:6.2f}s [JS ERR] {mo}")
            return
        p = mo["payload"]
        events.append((t, p))
        line = fmt_event(p)
        if line:
            print(f"  {t:6.2f}s {line}")
            if p.get("bt"):
                for f in p["bt"][:6]:
                    print(f"             {f}")

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("ui_events_probe", HERE))
    sc.on("message", on_message)
    sc.load()
    time.sleep(0.2)
    try:
        rc = _run(sc, events, mode, argv)
    finally:
        try:
            sc.unload()
        except Exception:
            pass
        try:
            s.detach()
        except Exception:
            pass
    sys.exit(rc)


def _run(sc, events, mode, argv):
    pro = sc.exports_sync.prologues()
    print("prologues (verify sane code before hooking/calling):")
    ok = True
    for k, v in pro.items():
        good = looks_like_code(v.get("hex")) and v.get("ok")
        ok = ok and good
        print(f"  {k:24s} {v.get('hex')}   {'ok' if good else 'SUSPECT'}")
    if not ok:
        print("a target has a suspect prologue -- NOT aborting (passive hooks were "
              "skipped by the probe itself), but treat skipped targets as unverified")

    print(f"\nselected (baseline) = 0x{sc.exports_sync.selected():08X}")

    if mode == "--watch":
        secs = float(argv[1]) if len(argv) > 1 else 30.0
        print(f"\n--watch: observing {secs:.0f}s. Fight / select / examine in-game.")
        time.sleep(secs)
    elif mode == "select":
        iid = int(argv[1], 0)
        print(f"\n>>> select(0x{iid:08X})")
        sel = sc.exports_sync.select(iid)
        print(f"    selected global now: 0x{sel:08X}")
        time.sleep(5.0)
    elif mode == "attack":
        target = argv[1] if len(argv) > 1 else "auto"
        height = int(argv[2]) if len(argv) > 2 else 2
        power = float(argv[3]) if len(argv) > 3 else 1.0
        # 5th arg forces a combat mode; default = the equipped weapon's own mode
        # (missile chars can't melee, and vice-versa -- forcing the wrong mode
        # leaves the client peaced and NO swing goes out).
        mode_override = int(argv[4], 0) if len(argv) > 4 else None
        if target == "auto":
            sel = sc.exports_sync.auto_target()
            print(f"\n>>> autoTarget() -> selected 0x{sel:08X}")
        else:
            iid = int(target, 0)
            sel = sc.exports_sync.select(iid)
            print(f"\n>>> select(0x{iid:08X}) -> selected 0x{sel:08X}")
        if not sel:
            print("    nothing selected -- no target in range?")
            return 1
        cmode = mode_override if mode_override is not None else sc.exports_sync.default_mode()
        print(f">>> setCombatMode({cmode} = {COMBAT_MODE.get(cmode, '?')})"
              + ("  [equipped-weapon default]" if mode_override is None else "  [forced]"))
        sc.exports_sync.set_combat_mode(cmode)
        time.sleep(2.0)  # stance change animation
        print(f">>> attack(height={height}, power={power})")
        sc.exports_sync.attack(height, power)
        print("    watching 20s for combat notifications (swing + server round trip)...")
        time.sleep(20.0)
        print(">>> setCombatMode(PEACE=1)")
        sc.exports_sync.set_combat_mode(1)
        time.sleep(1.0)
    elif mode == "examine":
        iid = int(argv[1], 0)
        print(f"\n>>> examine(0x{iid:08X})  (select first, retail-style)")
        sc.exports_sync.select(iid)
        r = sc.exports_sync.examine(iid)
        print(f"    examine returned: {r}")
        print("    watching 8s for appraise_info (server round trip)...")
        time.sleep(8.0)
    else:
        print(f"unknown mode: {mode}")
        return 2

    return _report(events, mode)


def _report(events, mode):
    counts = {}
    for _, p in events:
        counts[p.get("type")] = counts.get(p.get("type"), 0) + 1
    print("\n==== RESULT ====")
    for k in ("attack_sent_melee", "attack_sent_missile",
              "attacker_notify", "defender_notify", "evasion_attacker",
              "evasion_defender", "victim_notify", "query_health",
              "selection_changed", "appraise_info"):
        print(f"  {k:20s}: {counts.get(k, 0)}")
    logpath = os.path.join(HERE, "ui_events_log.txt")
    with open(logpath, "w") as f:
        for t, ev in events:
            f.write(f"{t:7.3f}  {ev}\n")
    print(f"  event log: {logpath} ({len(events)} events)")
    if mode == "attack":
        return 0 if counts.get("attacker_notify", 0) or counts.get("evasion_attacker", 0) else 1
    if mode == "examine":
        return 0 if counts.get("appraise_info", 0) else 1
    if mode == "select":
        # Programmatic SetSelectedObject does NOT fire RecvNotice_SelectionChanged
        # (that only fires on server-driven changes -- see ui-semantic-events.md);
        # the observable that DOES follow a select is the target health query.
        return 0 if counts.get("query_health", 0) else 1
    return 0


if __name__ == "__main__":
    main()
