#!/usr/bin/env python3
"""Magic-cast ground truth: independently live-prove the spell-casting path.

Reuses the existing cast.js DRIVER (it owns EndScene via replaceFast and exposes
the cast/set-mode/select calls) and loads the new PASSIVE magic_cast_probe.js
oracle alongside it in the same session -- the probe never owns EndScene, and
because cast.js drives from a replaceFast drain (not an attach) the probe's
Interceptor.attach hooks fire for the casts cast.js issues.

It runs controlled scenarios and records only what is observed:
  - CastSpell ABI + the full caller/producer chain (backtrace at the send funnel);
  - MAGIC stance-settle timing and what a cast issued too early does;
  - one self-buff, one targeted spell, one invalid spell;
  - outbound opcodes 0x48 / 0x4A and their exact payload layouts;
  - insufficient-mana behavior (packet leaves vs server accepts);
  - the FULL busy-count lifecycle: the live m_cBusy VALUE sampled across each cast
    window (increment via FreeHandsAndCastSpell, decrement via the server UseDone
    GameEvent 0x1C7 -> Handle_Item__UseDone's INLINE m_cBusy-1), for accepted vs
    refused casts, repeated casts (steady-state / no accumulation), and the raw leaf;
  - "packet left the client" vs "server accepted the cast" (live mana delta);
  - a balancing-rule verdict for the future bridge cast channel.

Anything not reachable safely/reversibly on the test character is recorded as
BLOCKED, never inferred.

  py ac_magic_cast.py                 # full run
  py ac_magic_cast.py --dry-run       # attach + prologues + capability probe only

Preconditions: client in-world with the v23 bridge. Uses NO bridge input channel
(magic has none yet); all driving is through cast.js frida calls on the main thread.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import threading
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves cast.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))

COMBAT_MODE_MAGIC = 8
COMBAT_MODE_NONCOMBAT = 1

# acclient RVA -> symbol, for labelling producers/backtraces (naming only).
RVA_SYMBOLS = {
    0x1473D0: "Proto_UI::SendToWeenie",
    0x147300: "Proto_UI::SendBlob",
    0x1473B0: "Proto_UI::UICounterFailedSend",
    0x168DE0: "ClientMagicSystem::CastSpell",
    0x167C90: "ClientMagicSystem::FreeHandsAndCastSpell",
    0x2A3E60: "CM_Magic_Event_CastTargetedSpell",
    0x2A3F70: "CM_Magic_Event_CastUntargetedSpell",
    0x16B420: "ClientCombatSystem::HandleMagicAction",
    0x0C6C40: "gmSpellcastingUI::Cast",
    0x0C6FF0: "gmSpellcastingUI::RecvNotice_CastCurrentSpell",
    0x165610: "ClientUISystem::IncrementBusyCount",
    0x165630: "ClientUISystem::DecrementBusyCount",
    0x164D30: "ClientUISystem::GetUISystem",
    0x1656A0: "ClientUISystem::Handle_Item__UseDone",
    0x2A9470: "CM_Item::DispatchUI_UseDone",
}

CANDIDATE_OPCODES = {
    0x48: "candidate:CastUntargetedSpell",
    0x4A: "candidate:CastTargetedSpell",
}


def sym(rva_str):
    if not isinstance(rva_str, str) or not rva_str.startswith("0x"):
        return rva_str
    try:
        return RVA_SYMBOLS.get(int(rva_str, 16), rva_str)
    except ValueError:
        return rva_str


def looks_like_code(hexs: str) -> bool:
    if not hexs:
        return False
    # Reject only null/int3 padding. A leading 0xFF is a valid entry (FF /r group:
    # dec/inc/call/jmp) -- e.g. Decrement/UICounterFailedSend start with `dec`.
    return int(hexs.split()[0], 16) not in (0x00, 0xCC)


def bounded(fn, timeout, what):
    """Run a blocking frida export with a wall-clock ceiling (cast.js exports only
    resolve when EndScene next drains; a stalled render loop would hang forever)."""
    box = {}

    def run():
        try:
            box["v"] = fn()
        except Exception as e:  # noqa: BLE001
            box["e"] = e

    t = threading.Thread(target=run, daemon=True)
    t.start()
    t.join(timeout)
    if t.is_alive():
        # The daemon thread is abandoned (a stalled EndScene drain cannot be
        # cancelled); a still-pending export could resolve later and interleave.
        # Acceptable for a one-shot probe -- a timeout here aborts the run anyway.
        raise TimeoutError(f"{what} did not return within {timeout:.0f}s "
                           "(is the client presenting frames?)")
    if "e" in box:
        raise box["e"]
    return box["v"]


class Rig:
    """Owns the frida session plus the cast.js driver and the passive probe."""

    def __init__(self):
        self.session = ac_frida_target.attach()
        self._closed = False
        self.installs = []
        self.cast_events = []
        self.probe_ready = {}
        # If anything after the attach fails (script compile/load), detach so we
        # never leak an attached session in the live client.
        try:
            # cast.js carries a `// #include _endscene.js` marker; read_script
            # substitutes it. magic_cast_probe.js is passive and has no include,
            # but goes through the same reader so the two cannot drift apart.
            self.cast = self.session.create_script(_load.read_script("cast", HERE))
            self.probe = self.session.create_script(_load.read_script("magic_cast_probe", HERE))
            self.cast.on("message", self._on_cast)
            self.probe.on("message", self._on_probe)
            # Load the passive probe FIRST so its pre-hook prologue snapshot captures
            # the real bytes of the shared addresses (SendToWeenie/CastSpell/...)
            # before cast.js installs its own trampolines over them.
            self.probe.load()
            self.cast.load()
            time.sleep(0.3)
        except Exception:
            self.close()
            raise

    def _on_cast(self, msg, data):
        if msg.get("type") == "send":
            self.cast_events.append(msg["payload"])

    def _on_probe(self, msg, data):
        if msg.get("type") != "send":
            return
        p = msg["payload"]
        if p.get("type") == "ready":
            self.probe_ready = p
        elif p.get("type") == "install_skip":
            self.installs.append(p)

    # cast.js driver -----------------------------------------------------------
    def cast_prologues(self):
        return self.cast.exports_sync.prologues()

    def magic_state(self):
        return bounded(self.cast.exports_sync.magic_state, 8.0, "magic_state")

    def combat_mode(self):
        return bounded(self.cast.exports_sync.combat_mode, 6.0, "combat_mode")

    def set_mode(self, mode):
        return bounded(lambda: self.cast.exports_sync.set_mode(mode), 6.0, "set_mode")

    def spellbook(self):
        return bounded(self.cast.exports_sync.spellbook, 8.0, "spellbook")

    def select(self, iid):
        return bounded(lambda: self.cast.exports_sync.select(iid), 6.0, "select")

    def compatible(self, target, spell):
        return bounded(lambda: self.cast.exports_sync.compatible(target, spell), 6.0, "compatible")

    def cast_spell(self, spell):
        return bounded(lambda: self.cast.exports_sync.cast_spell(spell), 6.0, "cast_spell")

    def cast_untargeted(self, spell):
        return bounded(lambda: self.cast.exports_sync.cast_untargeted(spell), 6.0, "cast_untargeted")

    def cast_targeted(self, target, spell):
        return bounded(lambda: self.cast.exports_sync.cast_targeted(target, spell), 6.0, "cast_targeted")

    # probe --------------------------------------------------------------------
    def probe_prologues(self):
        return self.probe.exports_sync.prologues()

    def drain(self):
        return self.probe.exports_sync.drain()

    def counts(self):
        return self.probe.exports_sync.counts()

    def mana(self):
        return self.probe.exports_sync.mana()

    def busy_value(self):
        return self.probe.exports_sync.busy_value()

    def spell_info(self, spell):
        return self.probe.exports_sync.spell_info(spell)

    def close(self):
        if self._closed:
            return
        self._closed = True
        for attr in ("cast", "probe"):
            sc = getattr(self, attr, None)
            if sc is not None:
                try:
                    sc.unload()
                except Exception:
                    pass
        try:
            self.session.detach()
        except Exception:
            pass


def poll_series(rig, seconds, settle=0.15):
    """Sample mana AND the live m_cBusy value repeatedly for `seconds`. The cast's
    busy INCREMENT is synchronous (FreeHandsAndCastSpell), but the balancing DECREMENT
    is the server's UseDone -- it lands seconds later, so busy must be watched across
    the whole post-cast window, not just at the ends."""
    end = time.time() + seconds
    series = []
    t0 = time.time()
    while time.time() < end:
        mv = rig.mana()
        bv = rig.busy_value()
        series.append({"ms": round((time.time() - t0) * 1000.0, 1), "mana": mv, "busy": bv})
        time.sleep(settle)
    return series


def _s32(v):
    """m_cBusy is an unsigned uint32 but semantically a counter that can UNDERFLOW
    below zero (a server UseDone decrement with no matching increment). Read it as a
    signed int32 so an underflow shows as -1 (0xFFFFFFFF), not 4.29e9."""
    if v is None:
        return None
    return v - 0x100000000 if v >= 0x80000000 else v


def _busy_traj(busy_before, series, busy_after):
    """Summarize the busy trajectory (signed): the peak rise above baseline, whether
    it returned to the pre-cast baseline, whether it went NEGATIVE (underflow), and
    the net change. A cast on the balanced path is 0->+1->0; a raw-leaf cast whose
    server UseDone lands with no matching increment goes baseline->baseline-1."""
    baseline = _s32(busy_before)
    busies = [_s32(busy_before)] + [_s32(s["busy"]) for s in series] + [_s32(busy_after)]
    busies = [b for b in busies if b is not None]
    peak = max(busies) if busies else None
    low = min(busies) if busies else None
    after = _s32(busy_after)
    return {
        "busy_before": baseline,
        "busy_after": after,
        "busy_peak": peak,
        "busy_min": low,
        "rose": (baseline is not None and peak is not None and peak > baseline),
        "went_negative": (low is not None and low < 0),
        "returned_to_baseline": (baseline is not None and after is not None
                                 and after == baseline),
        "net_busy_change": (None if (baseline is None or after is None)
                            else after - baseline),
    }


def scenario(rig, label, drive_fn, post_wait=8.0):
    """Clear buffers, snapshot counts/mana/busy, drive, then poll the full window and
    measure. `post_wait` covers the server round-trip so a UseDone decrement is seen."""
    rig.drain()
    rig.cast_events.clear()
    counts0 = rig.counts()
    mana0 = rig.mana()
    busy0 = rig.busy_value()
    t0 = time.time() * 1000.0
    result = drive_fn() if drive_fn else None
    series = poll_series(rig, post_wait)
    d = rig.drain()
    counts1 = rig.counts()
    mana1 = rig.mana()
    busy1 = rig.busy_value()
    for ev in d["events"]:
        ev["scenario"] = label
    delta = {k: counts1[k] - counts0[k] for k in counts0}
    mana_vals = [m for m in ([mana0] + [s["mana"] for s in series] + [mana1]) if m is not None]
    mana_min = min(mana_vals, default=None)
    usedone = [e for e in d["events"] if e.get("type") == "usedone"]
    dispatch = [e for e in d["events"] if e.get("type") == "dispatch_usedone"]
    return {
        "label": label, "t_start_ms": t0, "drive_result": result,
        "events": d["events"], "dropped": d["dropped"],
        "counts_delta": delta,
        "mana_before": mana0, "mana_after": mana1, "mana_min": mana_min,
        "mana_dropped": (mana0 is not None and mana_min is not None and mana_min < mana0),
        "busy": _busy_traj(busy0, series, busy1),
        "busy_series": [{"ms": s["ms"], "busy": s["busy"]} for s in series],
        "usedone_etypes": [e.get("etype") for e in usedone],
        "usedone_seen": len(usedone) > 0,
        "dispatch_usedone_ids": [e.get("msgId") for e in dispatch],
        "cast_events": list(rig.cast_events),
    }


def orders(win, kind="weenie"):
    return [e for e in win["events"] if e.get("type") == "order" and e.get("kind") == kind]


def cast_orders(win):
    return [e for e in orders(win) if e.get("opcode") in (0x48, 0x4A)]


def chain_events(win, name):
    return [e for e in win["events"] if e.get("type") == "chain" and e.get("name") == name]


def summarize_producers(win):
    """For each cast order, the immediate producer (send funnel caller) + backtrace
    of the magic chain, symbolicated."""
    out = []
    for e in cast_orders(win):
        p = e.get("producer") or {}
        out.append({
            "opcode": e["opcode"], "spell": e.get("spell"), "target": e.get("target"),
            "len": e["len"], "head": e.get("head"),
            "producer_sym": sym(p.get("siteRva")), "producer_rva": p.get("siteRva"),
            "call_form": p.get("form"), "callsite": p.get("callsite"),
            "bt_syms": [sym(x) for x in (e.get("bt") or [])[:6]],
        })
    return out


def force_stance(rig, mode, timeout=6.0):
    """setMode(mode) and poll combat_mode until it reads `mode`; return the settle
    time + the polled trace. Because the client only reaches the mode after the
    server acks + the stance animation plays, this is the real settle time -- but
    only when starting from a DIFFERENT mode (if already there it returns ~0)."""
    start = rig.combat_mode()
    rig.set_mode(mode)
    t0 = time.time()
    trace = []
    settled_ms = None
    while time.time() - t0 < timeout:
        cm = rig.combat_mode()
        ms = (time.time() - t0) * 1000.0
        trace.append({"ms": round(ms, 1), "mode": cm.get("mode") if cm else None,
                      "pending": cm.get("pending") if cm else None})
        if cm and cm.get("mode") == mode:
            settled_ms = ms
            break
        time.sleep(0.05)
    return {"target_mode": mode, "start_mode": start.get("mode") if start else None,
            "settled_ms": settled_ms, "reached": settled_ms is not None, "trace": trace}


def classify_spells(rig, spells):
    """Per known spell: base_mana + self-targeted + present-in-table."""
    info = {}
    for s in spells:
        si = rig.spell_info(s)
        info[s] = si
    return info


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--dry-run", action="store_true",
                    help="attach + prologues + capability probe only, no casts")
    ap.add_argument("--out", default=None, help="capture bundle path")
    args = ap.parse_args()

    rig = Rig()
    try:
        _run(rig, args)
    finally:
        rig.close()


def _run(rig, args):
    print(f"attached; probe installed={rig.probe_ready.get('installed')}")
    for skip in rig.installs:
        print(f"  install-skip: {skip}")

    # Signature-check every active target on BOTH scripts before trusting them.
    all_ok = True
    print("prologues (probe):")
    for name, info in rig.probe_prologues().items():
        ok = info.get("ok") and looks_like_code(info.get("hex", ""))
        all_ok = all_ok and ok
        print(f"  {name:22s} {info.get('hex')}   {'ok' if ok else 'SUSPECT'}")
    print("prologues (cast.js driver):")
    for name, hexs in rig.cast_prologues().items():
        ok = looks_like_code(hexs)
        all_ok = all_ok and ok
        print(f"  {name:22s} {hexs}   {'ok' if ok else 'SUSPECT'}")
    if not all_ok:
        sys.exit("a hooked address has a suspect prologue -- aborting")

    state = rig.magic_state()
    if state.get("magicSystemNull"):
        sys.exit("ClientMagicSystem is null (not in-world?) -- cannot proceed")
    book = rig.spellbook()
    spells = book.get("spells", [])
    player = book.get("player", 0)
    info = classify_spells(rig, spells)
    mana0 = rig.mana()
    print(f"player=0x{player:08X} mana={mana0} spells={len(spells)} "
          f"componentsRequired={state.get('componentsRequired')}")

    self_spells = [s for s in spells if info.get(s) and info[s].get("selfTargeted")]
    other_spells = [s for s in spells if info.get(s) and not info[s].get("selfTargeted")]
    known = [s for s in spells if info.get(s)]
    print(f"  self-targeted known: {[hex(s) for s in self_spells]}")
    print(f"  other-targeted known: {[hex(s) for s in other_spells]}")
    if known:
        print("  base-mana costs: " +
              ", ".join(f"0x{s:04X}:{info[s]['baseMana']}" for s in known))

    bundle = {
        "meta": rig.probe.exports_sync.meta(),
        "probe_prologues": rig.probe_prologues(),
        "cast_prologues": rig.cast_prologues(),
        "capability": {"player": f"0x{player:08X}", "mana": mana0,
                       "spells": [hex(s) for s in spells],
                       "components_required": state.get("componentsRequired"),
                       "spell_info": {hex(s): info[s] for s in spells}},
        "scenarios": {},
        "blocked": [],
    }
    scen = bundle["scenarios"]

    if args.dry_run:
        _finish(rig, bundle, args)
        return

    # 1) stance-settle timing -- measure a REAL transition. Force NONCOMBAT and
    #    settle, then time NONCOMBAT -> MAGIC (a wand caster starts in MAGIC, so
    #    measuring MAGIC directly would read ~0).
    peace = force_stance(rig, COMBAT_MODE_NONCOMBAT)
    magic = force_stance(rig, COMBAT_MODE_MAGIC)
    bundle["stance_settle"] = {"to_noncombat": peace, "to_magic": magic}
    print(f"\nstance-settle: NONCOMBAT reached={peace['reached']} "
          f"({peace['settled_ms']} ms); MAGIC reached={magic['reached']} "
          f"({magic['settled_ms']} ms) from start_mode={magic['start_mode']}")

    # 2) cast issued too early -- drop to NONCOMBAT and settle, then request MAGIC
    #    and cast IMMEDIATELY (mid stance-transition, before combatMode==MAGIC).
    #    Records the mode at cast time so "too early" is a fact, not an assumption.
    if known:
        early_spell = self_spells[0] if self_spells else known[0]
        def drive_early():
            force_stance(rig, COMBAT_MODE_NONCOMBAT)
            rig.set_mode(COMBAT_MODE_MAGIC)  # request MAGIC...
            mode_at_cast = rig.combat_mode()  # ...but cast before it settles
            rig.cast_spell(early_spell)
            return {"spell": hex(early_spell),
                    "mode_at_cast": mode_at_cast.get("mode") if mode_at_cast else None,
                    "pending_at_cast": mode_at_cast.get("pending") if mode_at_cast else None}
        scen["cast_too_early"] = scenario(rig, "cast_too_early", drive_early)
        e = scen["cast_too_early"]
        print(f"cast_too_early: mode_at_cast={e['drive_result'].get('mode_at_cast')} "
              f"orders={len(cast_orders(e))} accepted(mana_drop)={e['mana_dropped']}")

    # 3) cast from a SETTLED wrong stance (NONCOMBAT) -- the clean stance test:
    #    does the packet still leave, and does the server accept it?
    if self_spells:
        cold = force_stance(rig, COMBAT_MODE_NONCOMBAT)
        s = self_spells[0]
        scen["cast_from_peace"] = scenario(rig, "cast_from_peace",
            lambda: (rig.cast_spell(s) or {"spell": hex(s), "settled_peace": cold["reached"]}))
        w = scen["cast_from_peace"]
        print(f"cast_from_peace: orders={len(cast_orders(w))} "
              f"accepted(mana_drop)={w['mana_dropped']}")

    # Settle into MAGIC for the success cases. combatMode flips client-synchronously
    # (~ms), but the SERVER stance transition (the settle the server actually gates a
    # cast on) is a slower animation -- so wait a real settle window here or the
    # "success" casts get refused mid-transition (the cast_too_early case).
    SERVER_STANCE_SETTLE_S = 3.0
    force_stance(rig, COMBAT_MODE_MAGIC)
    time.sleep(SERVER_STANCE_SETTLE_S)
    cm = rig.combat_mode()
    in_magic = bool(cm and cm.get("mode") == COMBAT_MODE_MAGIC)

    # 3) self-buff (0x4A at the player) ---------------------------------------
    if self_spells:
        s = self_spells[0]
        scen["self_buff"] = scenario(rig, "self_buff", lambda: (rig.cast_spell(s) or
                                     {"spell": hex(s)}))
        print(f"self_buff 0x{s:04X}: orders="
              f"{[hex(o['opcode']) for o in cast_orders(scen['self_buff'])]} "
              f"mana_dropped={scen['self_buff']['mana_dropped']}")
    else:
        bundle["blocked"].append("self_buff: no self-targeted spell known")

    # 4) targeted spell (0x4A at a selected object) ---------------------------
    target_done = False
    if other_spells:
        # Prefer a creature target the spell is compatible with; fall back to
        # casting at the player (still a targeted 0x4A) if none compatible.
        s = other_spells[0]
        tgt = _pick_compatible_target(rig, s, player)
        if tgt:
            def drive_targeted():
                rig.select(tgt)
                time.sleep(0.3)
                rig.cast_spell(s)
                return {"spell": hex(s), "target": f"0x{tgt:08X}"}
            scen["targeted"] = scenario(rig, "targeted", drive_targeted)
            target_done = bool(cast_orders(scen["targeted"]))
            print(f"targeted 0x{s:04X}->0x{tgt:08X}: "
                  f"orders={[hex(o['opcode']) for o in cast_orders(scen['targeted'])]}")
    if not target_done and "targeted" not in scen:
        bundle["blocked"].append(
            "targeted: no other-targeted spell with a compatible selectable target")

    # 5) untargeted opcode 0x48 -- the known spells are all targeted, so drive the
    #    client's OWN untargeted leaf (CM_Magic_Event_CastUntargetedSpell) to capture
    #    the 0x48 wire layout. This is the real producer of 0x48 (the CastSpell path
    #    only reaches it for genuinely untargeted spells, of which this book has none).
    if known:
        s = known[0]
        force_stance(rig, COMBAT_MODE_MAGIC)
        time.sleep(SERVER_STANCE_SETTLE_S)
        scen["untargeted_leaf"] = scenario(rig, "untargeted_leaf",
            lambda: (rig.cast_untargeted(s) or {"spell": hex(s), "via": "leaf"}))
        w = scen["untargeted_leaf"]
        print(f"untargeted_leaf 0x{s:04X}: "
              f"orders={[hex(o['opcode']) for o in cast_orders(w)]}")

    # 5b) RAW-LEAF UNDERFLOW -- the safety-critical comparison. The raw leaf sends a
    #     real cast the server acknowledges with a UseDone (m_cBusy-1) but NEVER
    #     increments (+1), so its server response drives m_cBusy BELOW baseline. A
    #     self-targeted spell driven as an untargeted leaf is reliably server-accepted
    #     (mana drops), so its UseDone lands and the underflow is witnessed directly.
    #     This is why the raw leaf is NOT a safe bridge entrypoint.
    if self_spells:
        s = self_spells[0]
        force_stance(rig, COMBAT_MODE_MAGIC)
        time.sleep(SERVER_STANCE_SETTLE_S)
        scen["raw_leaf_underflow"] = scenario(rig, "raw_leaf_underflow",
            lambda: (rig.cast_untargeted(s) or {"spell": hex(s), "via": "raw_untargeted_leaf"}),
            post_wait=9.0)
        w = scen["raw_leaf_underflow"]
        print(f"raw_leaf_underflow 0x{s:04X}: busy {w['busy']['busy_before']}->"
              f"{w['busy']['busy_after']} went_negative={w['busy']['went_negative']} "
              f"usedone={w['usedone_etypes']} accepted={w['mana_dropped']} "
              f"(unmatched decrement => underflow)")

    # 6) invalid spell (no-send) ----------------------------------------------
    invalid = 0xFFFF
    while invalid in spells:
        invalid -= 1
    scen["invalid"] = scenario(rig, "invalid", lambda: (rig.cast_spell(invalid) or
                               {"spell": hex(invalid)}), post_wait=1.5)
    print(f"invalid 0x{invalid:04X}: orders={len(cast_orders(scen['invalid']))} "
          f"counts={scen['invalid']['counts_delta']}")

    # 7) insufficient mana -----------------------------------------------------
    # Only a KNOWN spell whose actual cost exceeds current mana is a clean test.
    # On a high-skill caster the per-cast cost is a few points while mana is ~100+,
    # so this is not reachable without ~dozens of drain casts (which also burns
    # components) -- recorded BLOCKED rather than inferred. The server-authoritative
    # deduction observed in self_buff (mana dropped only after the server acked) is
    # the evidence that the client does not gate the send on mana.
    mana_now = rig.mana()
    costly = [s for s in known if info[s]["baseMana"] is not None
              and mana_now is not None and info[s]["baseMana"] > mana_now]
    if costly:
        s = max(costly, key=lambda x: info[x]["baseMana"])
        force_stance(rig, COMBAT_MODE_MAGIC)
        scen["insufficient_mana"] = scenario(
            rig, "insufficient_mana",
            lambda: (rig.cast_spell(s) or {"spell": hex(s), "cost": info[s]["baseMana"],
                                           "mana": mana_now}))
        w = scen["insufficient_mana"]
        print(f"insufficient_mana 0x{s:04X} cost={info[s]['baseMana']} mana={mana_now}: "
              f"orders={len(cast_orders(w))} mana_dropped={w['mana_dropped']}")
    else:
        bundle["blocked"].append(
            f"insufficient_mana: no known spell's base cost exceeds current mana "
            f"({mana_now}); actual per-cast cost is a few points after skill, so a "
            f"true insufficient-mana state needs ~dozens of drain casts (+components) "
            f"-- not attempted (kept reversible). See the server-authoritative note.")

    # 8) repeated ACCEPTED casts (busy STEADY-STATE) --------------------------
    #    Each cast is its own measurement window so we witness busy 0->1->0 per cast
    #    and prove no accumulation across a run -- the exact failure the bridge cast
    #    channel must avoid (a monotonically climbing m_cBusy that locks the UI).
    if self_spells:
        s = self_spells[0]
        force_stance(rig, COMBAT_MODE_MAGIC)
        time.sleep(SERVER_STANCE_SETTLE_S)
        reps = []
        for i in range(3):
            w = scenario(rig, f"repeat_{i+1}",
                         lambda: (rig.cast_spell(s) or {"spell": hex(s), "i": i + 1}),
                         post_wait=9.0)
            scen[f"repeat_{i+1}"] = w
            reps.append(w)
            print(f"repeat_{i+1} 0x{s:04X}: busy {w['busy']['busy_before']}->"
                  f"peak {w['busy']['busy_peak']}->{w['busy']['busy_after']} "
                  f"returned={w['busy']['returned_to_baseline']} "
                  f"usedone={w['usedone_etypes']} accepted={w['mana_dropped']}")
        bundle["repeat_summary"] = {
            "each_returned_to_baseline": [r["busy"]["returned_to_baseline"] for r in reps],
            "busy_after_each": [r["busy"]["busy_after"] for r in reps],
            "no_accumulation": all(r["busy"]["busy_after"] == reps[0]["busy"]["busy_before"]
                                   for r in reps if r["busy"]["busy_after"] is not None),
        }

    # 9) busy-counter SETTLE: read the ACTUAL m_cBusy value (not just call counts)
    #    after all scenarios and again after an idle window. If any refused casts
    #    leaked, m_cBusy sits above its cold baseline and does not recover.
    busy_pre = rig.busy_value()
    counts_pre = rig.counts()
    time.sleep(12.0)
    busy_post = rig.busy_value()
    counts_post = rig.counts()
    bundle["busy_settle"] = {
        "m_cBusy_after_all_scenarios": busy_pre,
        "m_cBusy_after_idle": busy_post,
        "counts_after_all_scenarios": counts_pre,
        "counts_after_idle": counts_post,
        # inc via IncrementBusyCount; the magic decrement is the inline useDone path,
        # so the meaningful balance is inc - useDone (DecrementBusyCount is unused here).
        "inc_minus_dec_calls": counts_post["inc"] - counts_post["dec"],
        "inc_minus_usedone_calls": counts_post["inc"] - counts_post["useDone"],
        "usedone_advanced_during_idle": counts_post["useDone"] - counts_pre["useDone"],
    }
    print(f"busy settle: m_cBusy {busy_pre} -> (12s idle) -> {busy_post}; "
          f"counts {counts_pre} -> {counts_post}")

    corr = _correlate(bundle)
    bundle["correlation"] = corr
    _print_correlation(corr)
    _finish(rig, bundle, args)


def _pick_compatible_target(rig, spell, player):
    """Return a selectable iid the spell is compatible with, or 0. Tries the current
    selection first, then the player (self as target is always a valid 0x4A)."""
    sel = rig.probe.exports_sync.selected()
    for cand in (sel, player):
        if cand and rig.compatible(cand, spell):
            return cand
    return 0


def _correlate(bundle):
    scen = bundle["scenarios"]
    out = {"opcodes_seen": {}, "producers": {}, "busy_balance": {}, "packet_vs_accept": {}}
    for name, win in scen.items():
        ops = sorted({o["opcode"] for o in cast_orders(win)})
        out["opcodes_seen"][name] = [hex(o) for o in ops]
        out["producers"][name] = summarize_producers(win)
        b = win.get("busy", {})
        out["busy_balance"][name] = {
            "delta": win["counts_delta"],
            # inc via IncrementBusyCount; magic's decrement is the inline useDone path.
            "net_busy_calls": win["counts_delta"]["inc"] - win["counts_delta"]["useDone"],
            "busy_before": b.get("busy_before"), "busy_peak": b.get("busy_peak"),
            "busy_after": b.get("busy_after"), "rose": b.get("rose"),
            "went_negative": b.get("went_negative"),
            "returned_to_baseline": b.get("returned_to_baseline"),
            "usedone_seen": win.get("usedone_seen"), "usedone_etypes": win.get("usedone_etypes"),
        }
        out["packet_vs_accept"][name] = {
            "packet_left": len(cast_orders(win)) > 0,
            "server_accepted_mana_drop": win["mana_dropped"],
            "mana_before": win["mana_before"], "mana_min": win["mana_min"],
        }
    out["verdict"] = _verdict(bundle)
    return out


def _verdict(bundle):
    """Decide the safe callable entrypoint + balancing rule from what the runs show.
    Records only observed facts; leaves UNPROVEN where a scenario was absent."""
    scen = bundle["scenarios"]

    def bal(win):
        return None if win is None else win.get("busy", {}).get("returned_to_baseline")

    def neg(win):
        return None if win is None else win.get("busy", {}).get("went_negative")

    def usedone(win):
        return None if win is None else win.get("usedone_seen")

    accepted = scen.get("self_buff")
    refused = scen.get("cast_from_peace")
    leaf = scen.get("raw_leaf_underflow")
    reps = bundle.get("repeat_summary", {})

    v = {
        # CastSpell/FreeHands path: increments (+1) and the server UseDone (0x1C7)
        # decrements (-1). Balances whether the cast is accepted or refused.
        "castspell_accepted_balances": bal(accepted),
        "castspell_accepted_usedone_seen": usedone(accepted),
        "castspell_refused_balances": bal(refused),
        "castspell_repeats_no_accumulation": reps.get("no_accumulation"),
        # Raw leaf: sends a cast the server acknowledges with a UseDone (-1) but never
        # increments (+1) -> the server response drives m_cBusy BELOW baseline.
        "raw_leaf_underflows_busy": neg(leaf),
        "raw_leaf_usedone_seen": usedone(leaf),
        "m_cBusy_after_idle": _s32(bundle.get("busy_settle", {}).get("m_cBusy_after_idle")),
    }
    castspell_safe = (v["castspell_accepted_balances"]
                      and v["castspell_refused_balances"] is not False
                      and v["castspell_repeats_no_accumulation"] is not False)
    if castspell_safe and v["raw_leaf_underflows_busy"]:
        v["rule"] = (
            "SAFE ENTRYPOINT = ClientMagicSystem::CastSpell (or FreeHandsAndCastSpell). "
            "It increments m_cBusy (+1) and the server's UseDone GameEvent (0x1C7) "
            "decrements it (-1) via Handle_Item__UseDone's inline m_cBusy-1 -- balanced "
            "for BOTH accepted and refused casts, with no accumulation over repeats and "
            "no manual balancing needed. DO NOT drive the raw leaves "
            "(CM_Magic_Event_Cast{Targeted,Untargeted}Spell) for a live cast: they skip "
            "the +1 but the server still answers with a UseDone (-1), so each raw-leaf "
            "cast UNDERFLOWS m_cBusy below zero -- and m_cBusy != 0 pins the UI to the "
            "busy cursor. The earlier 'drive the raw leaf, it is busy-neutral' guidance "
            "was wrong on the receive side.")
    elif castspell_safe:
        v["rule"] = (
            "SAFE ENTRYPOINT = CastSpell/FreeHands (balances via the server UseDone for "
            "accepted and refused casts; no accumulation). Raw-leaf underflow not "
            "reproduced this run -- treat the raw leaves as unproven, not safe.")
    else:
        v["rule"] = "UNPROVEN: CastSpell balance not established this run."
    return v


def _print_correlation(corr):
    print("\n=== correlation ===")
    for name in corr["opcodes_seen"]:
        pa = corr["packet_vs_accept"][name]
        bb = corr["busy_balance"][name]
        print(f"[{name}] opcodes={corr['opcodes_seen'][name]} "
              f"packet_left={pa['packet_left']} accepted(mana_drop)={pa['server_accepted_mana_drop']}")
        print(f"    busy {bb['busy_before']}->peak {bb['busy_peak']}->{bb['busy_after']} "
              f"rose={bb['rose']} neg={bb.get('went_negative')} "
              f"returned={bb['returned_to_baseline']} usedone={bb['usedone_etypes']} "
              f"net_calls={bb['net_busy_calls']} delta={bb['delta']}")
        for pr in corr["producers"][name]:
            print(f"    op {hex(pr['opcode'])} spell={pr['spell']} target={pr['target']} "
                  f"len={pr['len']} <- {pr['producer_sym']} [{pr['call_form']}]")
            print(f"       head: {pr['head']}")
            print(f"       bt: {pr['bt_syms']}")
    v = corr.get("verdict", {})
    print("\n=== verdict (busy-count lifecycle) ===")
    print(f"  CastSpell: accepted_balances={v.get('castspell_accepted_balances')} "
          f"(usedone={v.get('castspell_accepted_usedone_seen')}); "
          f"refused_balances={v.get('castspell_refused_balances')}; "
          f"repeats_no_accumulation={v.get('castspell_repeats_no_accumulation')}")
    print(f"  Raw leaf: underflows_busy={v.get('raw_leaf_underflows_busy')} "
          f"(usedone={v.get('raw_leaf_usedone_seen')}); "
          f"m_cBusy_after_idle={v.get('m_cBusy_after_idle')}")
    print(f"  RULE: {v.get('rule')}")


def _finish(rig, bundle, args):
    out = args.out or os.path.join(os.environ.get("TEMP", HERE), "magic_cast_bundle.json")
    try:
        with open(out, "w", encoding="ascii") as f:
            json.dump(bundle, f, indent=2)
        print(f"\ncapture bundle: {out}")
        if bundle.get("blocked"):
            print("BLOCKED items:")
            for b in bundle["blocked"]:
                print(f"  - {b}")
    except OSError as e:
        print(f"could not write bundle: {e}")


if __name__ == "__main__":
    main()
