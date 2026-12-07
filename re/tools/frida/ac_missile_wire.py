#!/usr/bin/env python3
"""Missile-wire ground truth: prove the live outbound path of a ranged attack.

PASSIVE oracle. This attaches missile_wire_probe.js (which hooks the
Proto_UI::SendToWeenie / SendBlob funnel plus three candidate combat producers)
and then drives controlled comparison windows -- idle, one melee attack, one
missile attack, height variations, and a longer missile hold -- using ONLY the
existing, unmodified harnesses:

  tools/harness/equip_harness.py   -- wield a missile launcher, read the v22
                                      inventory channel for ammo presence
  tools/harness/combat_harness.py  -- select a target and hold AC_IN_ATTACK via
                                      the bridge input channel (real path)

The probe never calls into the client; the harnesses drive purely through bridge
shared memory and always release input on exit. This process only observes.

It then correlates which order opcode is UNIQUE to confirmed missile attacks,
recovers the producer from the send backtrace, and reports whether one held
request emits one or many outbound orders. Nothing about opcode identity is
assumed up front -- 0x0A and the 0x2AACC0 leaf are treated as unproven
candidates and judged only against the captured windows.

  py ac_missile_wire.py             # full run (idle/melee/missile/heights/hold)
  py ac_missile_wire.py --quick     # idle + one melee + one missile only
  py ac_missile_wire.py --dry-run   # attach + verify prologues + idle drain only

Preconditions: client in-world with the v22 bridge injected, a missile launcher
and ammo carried. Run the stack bring-up first (launch_client / rebuild_bridge).
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
PROBE_JS = os.path.join(HERE, "missile_wire_probe.js")

# acclient RVA -> human symbol, for labelling producers/backtraces. These come
# from re/chorizite/ui.md and symbols/entrypoints.tsv; they name code, they do
# NOT assert which one produces a missile order -- that is what we measure.
RVA_SYMBOLS = {
    0x1473D0: "Proto_UI::SendToWeenie",
    0x147300: "Proto_UI::SendBlob",
    0x16C8C0: "ClientCombatSystem::ExecuteAttack",
    0x16C914: "ExecuteAttack->missile callsite",
    0x16C925: "ExecuteAttack->melee callsite",
    # backtrace frames / producer.siteRva are RETURN addresses (call addr + insn
    # length), so include the post-call addresses too or sym() would never match.
    0x16C919: "ExecuteAttack (ret from missile call)",
    0x16C92A: "ExecuteAttack (ret from melee call)",
    0x2AACC0: "CM_Combat::Event_TargetedMissileAttack",
    0x2AAB70: "CM_Combat::Event_TargetedMeleeAttack",
    0x2AA9D0: "CM_Combat::Event_ChangeCombatMode",
    0x2AA940: "CM_Combat::Event_CancelAttack",
    0x2AAE10: "CM_Combat::SendNotice_AttackHeightChanged",
    0x2AAE60: "CM_Combat::SendNotice_DesiredAttackPowerChanged",
    0x2AAEB0: "CM_Combat::SendNotice_SetCombatMode",
}

# CANDIDATE opcode labels -- classic AC F7B1 game-action types. Marked candidate
# on purpose: the correlator reports the EMPIRICAL missile-unique opcode and only
# cross-checks it against this table; a mismatch is a finding, not an error.
CANDIDATE_OPCODES = {
    0x0008: "candidate:TargetedMeleeAttack",
    0x000A: "candidate:TargetedMissileAttack",
    0x0019: "candidate:ChangeCombatMode",
    0x0048: "confirmed(cast.js):CastUntargetedSpell",
    0x004A: "confirmed(cast.js):CastTargetedSpell",
}

# Missile ammo wields here (re/offsets/inventory-wield.md); launcher at 0x400000.
LOC_MISSILE_AMMO = 0x800000
LOC_WEAPON_READY = 0x3500000


def sym(rva_str):
    """Map an 'acclient+' RVA string to a symbol label, if known."""
    if not isinstance(rva_str, str) or not rva_str.startswith("0x"):
        return rva_str
    try:
        rva = int(rva_str, 16)
    except ValueError:
        return rva_str
    return RVA_SYMBOLS.get(rva, rva_str)


def looks_like_code(hexs: str) -> bool:
    if not hexs:
        return False
    return int(hexs.split()[0], 16) not in (0x00, 0xCC, 0xFF)


def run_harness(module: str, extra: list[str]) -> dict:
    """Invoke an unmodified harness as a subprocess and parse its --json report.

    Never imports or mutates the harness; runs it exactly as a user would. The
    harnesses drive the bridge input channel and release input in their own
    finally blocks, so a failure here still leaves input released client-side.
    """
    cmd = [sys.executable, "-m", module, "--json", *extra]
    proc = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True, timeout=120)
    out = (proc.stdout or "").strip()
    report = None
    if out:
        # The report is the last JSON object printed; tolerate leading log lines.
        for start in range(len(out)):
            if out[start] == "{":
                try:
                    report = json.loads(out[start:])
                    break
                except json.JSONDecodeError:
                    continue
    return {"rc": proc.returncode, "report": report,
            "stderr": (proc.stderr or "").strip()[:400]}


class Probe:
    def __init__(self):
        self.session = ac_frida_target.attach()
        with open(PROBE_JS, encoding="ascii") as f:
            self.script = self.session.create_script(f.read())
        self.installs = []
        self.ready = {}
        self._closed = False
        self.script.on("message", self._on_message)
        self.script.load()
        time.sleep(0.2)

    def _on_message(self, msg, data):
        if msg.get("type") != "send":
            self.installs.append({"type": "js_error", "raw": str(msg)})
            return
        p = msg["payload"]
        if p.get("type") == "ready":
            self.ready = p
        elif p.get("type") == "install_skip":
            self.installs.append(p)

    def prologues(self):
        return self.script.exports_sync.prologues()

    def meta(self):
        return self.script.exports_sync.meta()

    def selected(self):
        return self.script.exports_sync.selected()

    def drain(self):
        return self.script.exports_sync.drain()

    def close(self):
        # Idempotent: main() closes in a finally and _finish no longer closes, so
        # a double call must not raise (and must never leave the script injected
        # in the live client on an exception path).
        if self._closed:
            return
        self._closed = True
        try:
            self.script.unload()
        except Exception:
            pass
        try:
            self.session.detach()
        except Exception:
            pass


def capture_window(probe: Probe, label: str, hold_fn) -> dict:
    """Clear the buffer, run the driver, drain, and tag every event with `label`."""
    probe.drain()  # discard anything buffered before this window
    t0 = time.time() * 1000.0
    drive = hold_fn() if hold_fn else None
    time.sleep(0.4)  # let a late main-thread send land before draining
    d = probe.drain()
    t1 = time.time() * 1000.0
    for ev in d["events"]:
        ev["window"] = label
    return {
        "label": label, "t_start_ms": t0, "t_end_ms": t1,
        "events": d["events"], "dropped": d["dropped"], "drive": drive,
    }


def order_events(win: dict, kind: str = "weenie"):
    return [e for e in win["events"] if e.get("type") == "order" and e.get("kind") == kind]


def f7b1_opcodes(win: dict, kind: str = "weenie"):
    ops = {}
    for e in order_events(win, kind):
        if e.get("magic") == ORDER_MAGIC and e.get("opcode") is not None:
            ops.setdefault(e["opcode"], 0)
            ops[e["opcode"]] += 1
    return ops


ORDER_MAGIC = 0xF7B1


def ammo_snapshot() -> dict:
    """Launcher/ammo PRESENCE via the v22 inventory channel. No stack count:
    AcInventoryItem carries no quantity, so we never claim ammo counts."""
    res = run_harness("tools.harness.equip_harness", ["--list"])
    rep = res.get("report") or {}
    items = rep.get("items", [])
    launcher = False
    ammo = False
    for it in items:
        loc = int(it.get("wield_loc", "0x0"), 16)
        kinds = it.get("kinds", [])
        if "missile" in kinds and (loc & LOC_WEAPON_READY):
            launcher = True
        if loc & LOC_MISSILE_AMMO:
            ammo = True
    return {"rc": res["rc"], "launcher_wielded": launcher,
            "ammo_present": ammo, "item_count": len(items)}


def find_iid_offsets(head_hex, iid):
    """Byte offsets in the head where the 4-byte little-endian iid appears."""
    if not head_hex or not iid:
        return []
    b = bytes(int(x, 16) for x in head_hex.split())
    needle = iid.to_bytes(4, "little")
    offs = []
    i = b.find(needle)
    while i != -1:
        offs.append(i)
        i = b.find(needle, i + 1)
    return offs


def correlate(windows: dict, ammo_before: dict, ammo_after: dict, target_iid: int) -> dict:
    idle = windows.get("idle")
    melee = windows.get("melee")
    missile = windows.get("missile")
    long_hold = windows.get("missile_hold_long")

    def ops(win):
        return f7b1_opcodes(win) if win else {}

    idle_ops = set(ops(idle))
    melee_ops = set(ops(melee))
    missile_ops = set(ops(missile))

    melee_unique = sorted(melee_ops - idle_ops - missile_ops)
    # missile-unique: appears in the missile window, not in idle and not in melee
    missile_unique = sorted(missile_ops - idle_ops - melee_ops)

    # Producer of each missile-unique opcode: the immediate caller of SendToWeenie
    # for those orders (bt[0]/producer.siteRva), symbolicated.
    producers = {}
    payload_decode = {}
    counts_single = {}
    for op in missile_unique:
        sites = {}
        offsets_target = set()
        for e in order_events(missile):
            if e.get("opcode") == op:
                p = e.get("producer") or {}
                key = (p.get("siteRva"), p.get("form"))
                sites.setdefault(key, {"count": 0, "callsite": p.get("callsite")})
                sites[key]["count"] += 1
                for o in find_iid_offsets(e.get("head"), target_iid):
                    offsets_target.add(o)
        producers[op] = [
            {"site_rva": k[0], "site_sym": sym(k[0]), "call_form": k[1],
             "callsite_bytes": v["callsite"], "count": v["count"]}
            for k, v in sites.items()
        ]
        payload_decode[op] = {"target_iid_offsets": sorted(offsets_target)}
        counts_single[op] = sum(1 for e in order_events(missile) if e.get("opcode") == op)

    # one-vs-many: missile-unique orders emitted during the LONG single hold.
    long_counts = {}
    if long_hold:
        for op in missile_unique:
            long_counts[op] = sum(1 for e in order_events(long_hold)
                                  if e.get("opcode") == op)

    # Did the candidate producers fire during the missile window(s)?
    def candidate_fires(win, name):
        if not win:
            return 0
        return sum(1 for e in win["events"]
                   if e.get("type") == "candidate" and e.get("name") == name)

    candidate_summary = {}
    for name in ("ExecuteAttack", "MissileEvent", "MeleeEvent"):
        candidate_summary[name] = {
            "idle": candidate_fires(idle, name),
            "melee": candidate_fires(melee, name),
            "missile": candidate_fires(missile, name),
            "missile_hold_long": candidate_fires(long_hold, name),
        }

    # Height variation: which head byte differs between HIGH and LOW missile shots
    # for the missile-unique opcode (single controlled variable).
    height_decode = {}
    hi = windows.get("missile_high")
    lo = windows.get("missile_low")
    if hi and lo and missile_unique:
        op = missile_unique[0]
        hi_ev = next((e for e in order_events(hi) if e.get("opcode") == op), None)
        lo_ev = next((e for e in order_events(lo) if e.get("opcode") == op), None)
        if hi_ev and lo_ev and hi_ev.get("head") and lo_ev.get("head"):
            hb = hi_ev["head"].split()
            lb = lo_ev["head"].split()
            diffs = [i for i in range(min(len(hb), len(lb))) if hb[i] != lb[i]]
            height_decode = {"opcode": op, "diff_offsets": diffs,
                             "high_head": hi_ev["head"], "low_head": lo_ev["head"]}

    # Funnel check: does every weenie order also appear as a SendBlob order? If
    # blob >= weenie in each window, nothing bypassed SendToWeenie -> SendBlob.
    funnel_check = {}
    for name, win in windows.items():
        if win:
            funnel_check[name] = {"weenie": len(order_events(win, "weenie")),
                                  "blob": len(order_events(win, "blob"))}

    return {
        "opcode_sets": {
            "idle": sorted(idle_ops), "melee": sorted(melee_ops),
            "missile": sorted(missile_ops),
        },
        # The idle window can capture zero orders, which weakens the pure
        # set-subtraction below (nothing to subtract). Uniqueness-by-subtraction
        # is therefore CORROBORATIVE only; the primary missile-order evidence is
        # the producer chain (candidate_producer_fires + missile_producers).
        "idle_baseline_empty": len(idle_ops) == 0,
        "uniqueness_method": "missile_ops - idle_ops - melee_ops (corroborative; "
                             "primary evidence is the producer chain)",
        "funnel_check": funnel_check,
        "melee_unique_opcodes": melee_unique,
        "missile_unique_opcodes": missile_unique,
        "missile_producers": producers,
        "missile_payload_decode": payload_decode,
        "missile_orders_single_hold": counts_single,
        "missile_orders_long_hold": long_counts,
        "candidate_producer_fires": candidate_summary,
        "height_decode": height_decode,
        "candidate_opcode_labels": {op: CANDIDATE_OPCODES.get(op, "unlabelled")
                                    for op in missile_unique},
        "target_iid": f"0x{target_iid:08X}" if target_iid else None,
        "ammo_before": ammo_before, "ammo_after": ammo_after,
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--quick", action="store_true", help="idle + one melee + one missile only")
    ap.add_argument("--dry-run", action="store_true", help="attach + prologues + idle drain, no combat")
    ap.add_argument("--hold", type=float, default=6.0, help="seconds to hold a normal attack")
    ap.add_argument("--long-hold", type=float, default=12.0, help="seconds for the reload/auto-repeat hold")
    ap.add_argument("--out", default=None, help="path to write the capture bundle JSON")
    args = ap.parse_args()

    probe = Probe()
    try:
        _run(probe, args)
    finally:
        # Never leave the frida script injected in the live client, even if a
        # harness subprocess times out or a capture window raises.
        probe.close()


def _run(probe, args):
    print(f"attached; installed={probe.ready.get('installed')}")
    for skip in probe.installs:
        print(f"  install-skip: {skip}")

    pro = probe.prologues()
    all_ok = True
    print("prologues:")
    for name, info in pro.items():
        ok = info.get("ok") and looks_like_code(info.get("hex", ""))
        all_ok = all_ok and ok
        print(f"  {name:14s} {info.get('hex')}   {'ok' if ok else 'SUSPECT'}")
    if not all_ok:
        # main()'s finally still closes the probe on this SystemExit.
        sys.exit("a hooked address has a suspect prologue -- aborting")

    windows = {}
    bundle = {"meta": probe.meta(), "prologues": pro, "windows": windows}

    # 1) idle baseline -- background outbound traffic + its producers.
    windows["idle"] = capture_window(probe, "idle", lambda: time.sleep(4.0) or {"kind": "idle"})
    print(f"idle: {len(order_events(windows['idle']))} weenie orders, "
          f"opcodes={sorted(f7b1_opcodes(windows['idle']))}")

    if args.dry_run:
        _finish(probe, bundle, args, None)
        return

    # MISSILE FIRST. Wielding a launcher is the flaky step (the client can refuse
    # mid-settle), so we do the missile block while a launcher is already wielded
    # and never re-wield between missile windows: --ensure missile is a no-op when
    # a launcher is already in the weapon-ready slot, and the crossbow then stays
    # wielded across every missile window below.
    eq_missile = run_harness("tools.harness.equip_harness", ["--ensure", "missile"])
    print(f"equip missile: rc={eq_missile['rc']} (no-op if a launcher is already wielded)")
    ammo_before = ammo_snapshot()
    print(f"ammo before: {ammo_before}")

    target_iid = 0
    def drive_missile(height="2"):
        nonlocal target_iid
        r = run_harness("tools.harness.combat_harness",
                        ["--expect-stance", "missile", "--hold", str(args.hold),
                         "--attack-height", height])
        rep = r.get("report") or {}
        atts = rep.get("attempts") or []
        if atts and not target_iid:
            tid = ((atts[0].get("pick") or {}).get("target") or {}).get("id")
            if isinstance(tid, str) and tid.startswith("0x"):
                target_iid = int(tid, 16)
        return r
    windows["missile"] = capture_window(probe, "missile", lambda: drive_missile("2"))
    print(f"missile: {len(order_events(windows['missile']))} weenie orders, "
          f"opcodes={sorted(f7b1_opcodes(windows['missile']))}  target=0x{target_iid:08X}")

    if not args.quick:
        # height variation (single controlled variable: HIGH then LOW).
        windows["missile_high"] = capture_window(
            probe, "missile_high",
            lambda: run_harness("tools.harness.combat_harness",
                                ["--expect-stance", "missile", "--hold", str(args.hold),
                                 "--attack-height", "1"]))
        windows["missile_low"] = capture_window(
            probe, "missile_low",
            lambda: run_harness("tools.harness.combat_harness",
                                ["--expect-stance", "missile", "--hold", str(args.hold),
                                 "--attack-height", "3"]))
        # 5) longer missile hold -- reload / auto-repeat (one-vs-many orders).
        windows["missile_hold_long"] = capture_window(
            probe, "missile_hold_long",
            lambda: run_harness("tools.harness.combat_harness",
                                ["--expect-stance", "missile", "--hold", str(args.long_hold),
                                 "--attack-height", "2"]))
        print(f"missile_hold_long: {len(order_events(windows['missile_hold_long']))} weenie orders")

    ammo_after = ammo_snapshot()
    print(f"ammo after: {ammo_after}")

    # MELEE LAST via --ensure fists: this is a pure stow (no flaky wield), and
    # fists resolve to the melee combat mode, so the client sends a real melee
    # order without needing to wield a melee weapon. Stowing the launcher here is
    # also the reversible teardown of the missile setup.
    eq_fists = run_harness("tools.harness.equip_harness", ["--ensure", "fists"])
    print(f"equip fists (melee mode): rc={eq_fists['rc']}")
    windows["melee"] = capture_window(
        probe, "melee",
        lambda: run_harness("tools.harness.combat_harness",
                            ["--expect-stance", "melee", "--hold", str(args.hold),
                             "--attack-height", "2"]))
    print(f"melee: {len(order_events(windows['melee']))} weenie orders, "
          f"opcodes={sorted(f7b1_opcodes(windows['melee']))}")

    corr = correlate(windows, ammo_before, ammo_after, target_iid)
    bundle["correlation"] = corr
    _print_correlation(corr)
    _finish(probe, bundle, args, corr)


def _print_correlation(corr: dict):
    print("\n=== correlation ===")
    if corr.get("idle_baseline_empty"):
        print("NOTE: idle baseline captured 0 orders -- opcode subtraction is "
              "corroborative only; rely on the producer chain below.")
    print(f"funnel check (weenie vs blob per window): {json.dumps(corr['funnel_check'])}")
    print(f"melee-unique opcodes:   {[hex(o) for o in corr['melee_unique_opcodes']]}")
    print(f"missile-unique opcodes: {[hex(o) for o in corr['missile_unique_opcodes']]}")
    for op in corr["missile_unique_opcodes"]:
        print(f"  opcode {hex(op)} ({corr['candidate_opcode_labels'].get(op)}):")
        for pr in corr["missile_producers"].get(op, []):
            print(f"    producer {pr['site_sym']} [{pr['call_form']}] "
                  f"callsite={pr['callsite_bytes']} x{pr['count']}")
        print(f"    target-iid payload offsets: "
              f"{corr['missile_payload_decode'].get(op, {}).get('target_iid_offsets')}")
        print(f"    orders/single-hold={corr['missile_orders_single_hold'].get(op)} "
              f"orders/long-hold={corr['missile_orders_long_hold'].get(op)}")
    print(f"candidate producer fires: {json.dumps(corr['candidate_producer_fires'])}")
    if corr.get("height_decode"):
        print(f"height diff offsets: {corr['height_decode'].get('diff_offsets')}")
    print(f"ammo before/after: {corr['ammo_before']} / {corr['ammo_after']}")


def _finish(probe: Probe, bundle: dict, args, corr):
    # Closing the probe is handled by main()'s finally, not here.
    out = args.out or os.path.join(
        os.environ.get("TEMP", HERE), "missile_wire_bundle.json")
    try:
        with open(out, "w", encoding="ascii") as f:
            json.dump(bundle, f, indent=2)
        print(f"\ncapture bundle: {out}")
    except OSError as e:
        print(f"could not write bundle: {e}")


if __name__ == "__main__":
    main()
