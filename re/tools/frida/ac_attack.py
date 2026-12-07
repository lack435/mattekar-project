#!/usr/bin/env python3
"""PoC: make the character melee-attack by calling ClientCombatSystem directly.

Mirror of ac_jump.py, one subsystem over. AC attack = target + charge/release on the
same combat singleton jump uses. We verify the addresses (prologue dump), pick a target
(auto-target or an explicit iid, via the client's own SetSelectedObject), enter MELEE
combat mode, arm the attack, watch the power bar build, then release -- and confirm a
real attack left for the server by hooking the CM_Combat melee send-leaf.

  py ac_attack.py                     # auto-target, medium height, use the charged bar
  py ac_attack.py auto 1 0.8          # auto-target, HIGH height, release at power 0.8
  py ac_attack.py 0x50000123 2 -1     # explicit target iid, medium, charged release

height: 1=HIGH 2=MEDIUM 3=LOW.  power: 0..1 explicit, or -1 = use charged bar / auto-fire.
Find a target iid with:  python bridge/tools/shmem_read.py --objects 16
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves attack.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))
MELEE_COMBAT_MODE = 2
MISSILE_COMBAT_MODE = 4
HEIGHT_NAME = {1: "HIGH", 2: "MEDIUM", 3: "LOW"}
# AC_ATTACK_MODE=missile to test the missile path (needs a ranged weapon + ammo equipped);
# ExecuteAttack routes to the missile send-leaf (0x2AACC0) when combatMode == MISSILE.
COMBAT_MODE = MISSILE_COMBAT_MODE if os.environ.get("AC_ATTACK_MODE", "").lower() == "missile" else MELEE_COMBAT_MODE
MODE_NAME = "MISSILE" if COMBAT_MODE == MISSILE_COMBAT_MODE else "MELEE"


def looks_like_code(hexs: str) -> bool:
    parts = hexs.split()
    if not parts:
        return False
    return int(parts[0], 16) not in (0x00, 0xCC, 0xFF)


def main():
    target_arg = sys.argv[1] if len(sys.argv) > 1 else "auto"
    # In scan mode argv[2] is the iid list, not a height; skip the numeric parse.
    height = int(sys.argv[2]) if (len(sys.argv) > 2 and target_arg != "scan") else 2
    power = float(sys.argv[3]) if (len(sys.argv) > 3 and target_arg != "scan") else -1.0

    sent = []  # attack_sent events from the CM_Combat send-leaf hooks (ground truth)
    ready = {}
    log = []   # all events, timestamped, written to a file at the end
    t0 = time.monotonic()

    def on_message(mo, data):
        if mo.get("type") != "send":
            log.append((time.monotonic() - t0, {"type": "js_err", "raw": str(mo)}))
            return
        p = mo["payload"]
        log.append((time.monotonic() - t0, p))
        if p.get("type") == "pump":
            # Every call below runs on the EndScene pump. If it did not install, the
            # exports reject -- print the reason instead of silently dropping the event.
            if p.get("ok"):
                print(f"pump: EndScene @ {p['endScene']} (d3d9+{p['rva']})")
            else:
                print(f"  [PUMP FAILED] {p.get('error')} -- every drive call will be refused")
        elif p.get("type") == "ready":
            ready.update(p)
        elif p.get("type") == "attack_sent":
            sent.append(p)
            print(f"  [SENT] {p['leaf']} attack -> target=0x{p['target']:08X} "
                  f"height={p['height']} power={p.get('power'):.3f}")

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("attack", HERE))
    sc.on("message", on_message)
    sc.load()
    time.sleep(0.2)
    print(f"ClientCombatSystem = {ready.get('combatSystem')}  selected = {ready.get('selected')}")

    # 1) prologue-verify every address before we trust it
    pro = sc.exports_sync.prologues()
    print("prologues:")
    ok = True
    for k, hexs in pro.items():
        good = looks_like_code(hexs)
        ok = ok and good
        print(f"  {k:26s} {hexs}   {'ok' if good else 'SUSPECT'}")
    if not ok:
        sys.exit("an address has a suspect prologue -- aborting before calling")

    # 2) enter MELEE combat mode (auto-target needs it), then pick a target.
    # Combat-mode entry is NOT instant: the client requests it, the server acks, and a
    # stance-transition animation plays; the combat-readiness gate stays closed until it
    # settles, so wait before arming (attacking too soon silently no-ops).
    print(f"\n>>> SetCombatMode({MODE_NAME})  (waiting for stance transition)")
    sc.exports_sync.set_mode(COMBAT_MODE)
    time.sleep(2.0)

    # defmode: just report what GetDefaultCombatMode returns for the equipped weapon.
    if target_arg == "defmode":
        dm = sc.exports_sync.default_mode()
        name = {1: "NONCOMBAT", 2: "MELEE", 4: "MISSILE", 8: "MAGIC"}.get(dm, "?")
        print(f"GetDefaultCombatMode = {dm} ({name})")
        sc.unload(); s.detach(); return

    # diag mode: report combat mode engagement + force a direct ExecuteAttack.
    if target_arg == "diag":
        print(f"    combatMode={sc.exports_sync.combat_mode()} (2=MELEE)  "
              f"pendingMode={sc.exports_sync.pending_mode()}")
        sel = sc.exports_sync.auto_target()
        tgt = sc.exports_sync.attack_target()
        print(f"    autoTarget selected=0x{sel:08X}  GetAttackTarget=0x{tgt:08X}")
        print(">>> ExecuteAttack(MEDIUM) directly")
        sc.exports_sync.execute_attack(2)
        for _ in range(15):
            time.sleep(0.1)
            if sent:
                break
        print(f"attacks sent: {len(sent)}")
        sc.unload(); s.detach(); return

    # scan mode: report which of the given iids the client considers attackable, then stop.
    if target_arg == "scan":
        ids = [int(x, 16) if x.lower().startswith("0x") else int(x)
               for x in sys.argv[2].split(",") if x.strip()]
        hits = sc.exports_sync.scan_attackable(ids)
        print(f"attackable ({len(hits)} of {len(ids)}): " +
              (", ".join(f"0x{h:08X}" for h in hits) if hits else "NONE"))
        sc.unload(); s.detach(); return

    if target_arg == "auto":
        print(">>> AutoTarget()")
        sel = sc.exports_sync.auto_target()
    else:
        iid = int(target_arg, 16) if target_arg.lower().startswith("0x") else int(target_arg)
        w = sc.exports_sync.weenie(iid)
        print(f">>> select(0x{iid:08X})  weenie={w}")
        sel = sc.exports_sync.select(iid)
    tgt = sc.exports_sync.attack_target()
    print(f"    selected iid = 0x{sel:08X}   GetAttackTarget = 0x{tgt:08X}")
    if tgt == 0:
        print("    !! no valid attack target (nothing attackable selected) -- attack will be refused")

    # 3) ONE swing: arm (StartAttackRequest) -> let the power bar build -> release
    # (EndAttackRequest fires the actual attack). We do NOT poll in real time -- the send
    # runs on the client's main thread and its message can arrive after any poll window, so
    # we log passively and drain LONG before detaching (the earlier false "0 sent" was an
    # unload-before-delivery race). These enemies die in 1-2 hits, so we swing exactly once.
    before = bool(sc.exports_sync.scan_attackable([tgt])) if tgt else False
    print(f"    target attackable BEFORE: {before}")
    print(f">>> arm, height={HEIGHT_NAME.get(height, height)} (StartAttackRequest: sets target + power=1.0)")
    sc.exports_sync.start_attack(height)
    time.sleep(1.5)  # let the power bar build so the release meets the simple-mode threshold
    # Fire via the client's OWN EndAttackRequest (the retail release). It internally calls
    # ExecuteAttack, so our exec_enter/attack_sent hooks fire (unlike a direct call, which
    # bypasses them). This is the path the bridge will drive.
    print(f">>> fire: EndAttackRequest(height={HEIGHT_NAME.get(height, height)}, power={power})")
    sc.exports_sync.end_attack(height, power)
    # drain/observe: missile (crossbow) reload+aim is slow and auto-repeat fires several
    # bolts over time, so keep the hooks live long enough to catch the send(s). Override
    # with AC_ATTACK_DRAIN for the slow ranged path.
    drain = float(os.environ.get("AC_ATTACK_DRAIN", "5"))
    t_end = time.monotonic() + drain
    while time.monotonic() < t_end:
        time.sleep(0.2)
    after = bool(sc.exports_sync.scan_attackable([tgt])) if tgt else False
    print(f"    target attackable AFTER:  {after}   "
          f"=> {'TARGET KILLED/DEFEATED' if (before and not after) else 'still alive / unchanged'}")

    print(f"\nattacks sent to server: {len(sent)}  "
          f"=> {'ATTACK FIRED' if sent else 'no attack observed'}")

    # write the full timestamped event log (logging over real-time probing)
    logpath = os.environ.get("AC_ATTACK_LOG", os.path.join(HERE, "attack_log.txt"))
    with open(logpath, "w") as f:
        for ts, ev in log:
            f.write(f"{ts:7.3f}  {ev}\n")
    print(f"event log: {logpath} ({len(log)} events)")

    try:
        sc.unload()
    except Exception:
        pass
    s.detach()


if __name__ == "__main__":
    main()
