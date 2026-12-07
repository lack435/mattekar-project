#!/usr/bin/env python3
"""ADR 0017 P9b0: capture the uncaptured half of AppraisalProfile from a live examine.

  py ac_item_detail.py                 # examine the currently selected object
  py ac_item_detail.py 0x80000abc      # examine an explicit iid
  py ac_item_detail.py 0xA 0xB 0xC     # examine several in one run (the usual case)

Reports, per examined object:
  * the item spell list at AppraisalProfile+0x30 (the offset P9b0 exists to prove);
  * every SType ordinal that the client's own typed accessors actually answer, which is
    what turns the requirement ordinals into evidence instead of an ACE guess; and
  * the eight armor mods RAW, so the electric/nether tail order can be reconciled
    against two pieces whose tail values differ.

The armor question came back OVERTURNING the committed record: the in-memory order is
electric then nether, and the bridge's transposition has been removed. Re-running this
now guards against a regression of that. It does NOT speak to the order on the wire --
see re/offsets/item-detail-appraisal.md before using it for that.

Requires the client WITHOUT the bridge: the bridge inline-hooks SetAppraiseInfo and the
probe refuses to stack on it. Launch with launch_client(bridge=false).

Two samples per claim, and they must DISAGREE. A single sample cannot detect a swapped
pair, and an ordinal that reads plausibly on one item proves nothing about its meaning.
"""
import json
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves the probe's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))
KINDS = ("int", "int64", "bool", "float", "did")


def _fmt_spellbook(sb):
    """Render the spell list, keeping UNKNOWN distinct from known-empty.

    `ok` is the probe's all-or-nothing verdict. Without it there was no validity state
    at all, and the failure modes did not even look alike: a null or failed read left
    the count unset, while a partial element read could retain a count already taken
    plus however many values had been decoded before the fault. Either could be read as
    a statement about the item's spells -- the substitution ADR 0017 invariant 6
    forbids -- and neither is one.
    """
    if not sb:
        return "    spellbook: UNKNOWN (probe reported nothing)"
    ok = bool(sb.get("ok"))
    num = sb.get("num")
    verdict = "OK" if ok else "UNKNOWN - not evidence"
    lines = [f"    spellbook [{verdict}]: ptr={sb.get('ptr')} data={sb.get('data')} num={num}"]
    if sb.get("cap") is not None:
        lines.append(f"      capacity: {sb['cap']}")
    if sb.get("note"):
        lines.append(f"      note: {sb['note']}")
    spells = sb.get("spells") or []
    if not ok:
        lines.append("      -> treat as UNKNOWN. Do NOT record this item as having no spells.")
    elif spells:
        lines.append(f"      spells ({len(spells)}): {', '.join(spells)}")
    else:
        lines.append("      -> KNOWN EMPTY: successful appraisal, no spells on this item.")
    return "\n".join(lines)


def _fmt_props(props):
    lines = []
    for kind in KINDS:
        hits = (props or {}).get(kind) or {}
        if not hits:
            continue
        # Sort numerically; JSON turned the ordinals into strings.
        items = sorted(hits.items(), key=lambda kv: int(kv[0]))
        rendered = ", ".join(f"{k}={v}" for k, v in items)
        lines.append(f"      {kind:<6} {rendered}")
    return "\n".join(lines) if lines else "      <no properties answered>"


def _fmt_props_failed(failed):
    """Ordinals the accessor answered but whose value could not be decoded.

    Kept strictly out of the answered list. An ordinal here is NOT an observation --
    the client said it has the property and we failed to read it, which is a probe
    defect to chase, not evidence about what the ordinal means.
    """
    lines = []
    for kind in KINDS:
        hits = (failed or {}).get(kind) or {}
        if not hits:
            continue
        items = sorted(hits.items(), key=lambda kv: int(kv[0]))
        rendered = ", ".join(f"{k} ({v})" for k, v in items)
        lines.append(f"      {kind:<6} {rendered}")
    if not lines:
        return None
    return ("    ordinals that ANSWERED but could not be read -- NOT evidence:\n"
            + "\n".join(lines))


def main():
    targets = [int(a, 0) for a in sys.argv[1:]]
    events = []

    def on_message(mo, data):
        if mo.get("type") != "send":
            print(f"  [JS ERR] {mo}")
            return
        p = mo["payload"]
        kind = p.get("type")
        if kind == "pump":
            if p.get("ok"):
                print(f"pump: EndScene @ {p['endScene']} (d3d9+{p['rva']})")
            else:
                print(f"  [PUMP FAILED] {p.get('error')} -- examine() will be refused")
        elif kind == "ready":
            print(f"ready: selected=0x{p['selected']:08X} alreadyHooked={p['alreadyHooked']}")
            if p.get("alreadyHooked"):
                print("  the bridge owns SetAppraiseInfo -- relaunch with bridge=false")
        elif kind == "warn":
            print(f"  [WARN] {p.get('msg')}")
        elif kind == "detail":
            events.append(p)
            print(f"\n  [DETAIL] iid={p['iid']} success={p.get('success')}")
            print(f"    creature={p.get('creature')} weapon={p.get('weapon')} "
                  f"armor={p.get('armor')} hook={p.get('hook')}")
            mods = p.get("armorModsRaw")
            if p.get("armor") in (None, "0x0"):
                print("    armor mods: <no ArmorProfile on this item>")
            elif not mods:
                # readArmorMods is all-or-nothing: null means a failed or non-finite read.
                # Saying nothing here would leave the tail comparison below looking like
                # it simply had no opinion, when in fact the read did not happen.
                print("    armor mods: UNKNOWN - read failed or a value was not finite. "
                      "NOT evidence about tail order.")
            else:
                # Printed in RAW in-memory order on purpose -- this is the evidence
                # the tail order rests on, and normalizing it here would destroy it.
                print(f"    armor mods RAW (client order): "
                      f"[{', '.join('%.4f' % v for v in mods)}]")
                print(f"      -> raw[6]={mods[6]} raw[7]={mods[7]} "
                      f"({'DIFFER - usable evidence' if mods[6] != mods[7] else 'EQUAL - proves nothing about order'})")
            print(_fmt_spellbook(p.get("spellbook")))
            print("    properties answered by the client's own accessors:")
            print(_fmt_props(p.get("props")))
            unreadable = _fmt_props_failed(p.get("propsFailed"))
            if unreadable:
                print(unreadable)
            if p.get("error"):
                print(f"    [ERROR] {p['error']}")
        else:
            print(f"  {p}")

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("item_detail_probe", HERE))
    sc.on("message", on_message)
    sc.load()
    time.sleep(0.3)
    try:
        if not targets:
            sel = sc.exports_sync.selected()
            if not sel:
                print("nothing selected and no iid given -- select an item or pass iids")
                return 1
            targets = [sel]
        for iid in targets:
            print(f"\n>>> examine(0x{iid:08X})")
            r = sc.exports_sync.examine(iid)
            print(f"    examine -> {r}; waiting for the server's SetAppraiseInfo...")
            time.sleep(4.0)
    finally:
        try:
            sc.unload()
        except Exception:
            pass
        try:
            s.detach()
        except Exception:
            pass

    print(f"\n==== RESULT: {len(events)} appraisal(s) captured ====")
    if events:
        out = os.path.join(HERE, "item_detail_capture.json")
        with open(out, "w", encoding="ascii") as fh:
            json.dump(events, fh, indent=2, sort_keys=True)
        print(f"raw capture written to {out}")
    return 0 if events else 1


if __name__ == "__main__":
    sys.exit(main())
