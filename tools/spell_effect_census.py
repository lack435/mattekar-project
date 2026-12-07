"""How ambiguous is a spell seen from the outside? (#2345 S0)

A landed spell plays its TargetEffect (a PScriptType) on the target for everyone in range, with a
speed taken from the first scarab in its formula (ACE SpellFormula.ScarabScale). This census reads
datpipe's spell table export and counts, for each TargetEffect, how many spell families (DAT
categories) share it, and how many levels of one family share each speed.

    datpipe --dat <dir> export-spell-table --out <dir>
    py -B tools/spell_effect_census.py <dir>/spell_table.json [--json] [--top N]

The export comes from the player's own DATs and is never committed; this tool links nothing from
ACE (only the scarab table below is restated, as numbers).
"""

from __future__ import annotations

import argparse
import json
import sys
from collections import defaultdict
from pathlib import Path

# DAT spell bitfield (ACE SpellFlags).
FLAG_BENEFICIAL = 0x4
FLAG_SELF_TARGETED = 0x8

# Scarab component id -> the script speed it sends (ACE SpellFormula.ScarabScale; live-verified
# for I-VII on 2026-10-05, re/offsets/chat.md "Estimated effects (#2345)").
SCARAB_SPEED = {1: 0.05, 2: 0.2, 3: 0.4, 4: 0.5, 5: 0.6, 6: 1.0, 110: 1.0, 112: 1.0, 192: 1.0, 193: 1.0}


def script_speed(formula: list[int]) -> float | None:
    """The speed a cast of this formula sends with its scripts, or None without a scarab."""
    for component in formula:
        if component in SCARAB_SPEED:
            return SCARAB_SPEED[component]
    return None


def observable(spell: dict, *, harmful_only: bool) -> bool:
    """A timed enchantment cast on someone else that plays a script on its target."""
    if not spell.get("target_effect") or spell.get("duration", 0) <= 0:
        return False
    bitfield = spell.get("bitfield", 0)
    if bitfield & FLAG_SELF_TARGETED:
        return False
    return not (harmful_only and bitfield & FLAG_BENEFICIAL)


def census(spells: list[dict], *, harmful_only: bool) -> dict:
    """Per TargetEffect: its families and spells, and the worst level collision at one speed."""
    by_effect: dict[int, dict[int, list[dict]]] = defaultdict(lambda: defaultdict(list))
    for spell in spells:
        if observable(spell, harmful_only=harmful_only):
            by_effect[spell["target_effect"]][spell["category"]].append(spell)

    effects = []
    for effect, families in by_effect.items():
        worst_collision = 0
        for members in families.values():
            per_speed: dict[float | None, set[int]] = defaultdict(set)
            for spell in members:
                per_speed[script_speed(spell.get("formula", []))].add(spell["power"])
            worst_collision = max(worst_collision, max(len(powers) for powers in per_speed.values()))
        sample = sorted({members[0]["name"] for members in families.values()})
        effects.append({
            "target_effect": effect,
            "family_count": len(families),
            "spell_count": sum(len(members) for members in families.values()),
            "max_powers_per_speed": worst_collision,
            "sample_families": sample[:6],
        })
    effects.sort(key=lambda row: (-row["family_count"], row["target_effect"]))

    buckets = {"1": 0, "2-3": 0, "4-10": 0, "11+": 0}
    for row in effects:
        count = row["family_count"]
        key = "1" if count == 1 else "2-3" if count <= 3 else "4-10" if count <= 10 else "11+"
        buckets[key] += 1
    families_total = sum(row["family_count"] for row in effects)
    unique_families = sum(row["family_count"] for row in effects if row["family_count"] == 1)
    return {
        "scope": "harmful" if harmful_only else "all",
        "effect_count": len(effects),
        "family_count": families_total,
        "families_alone_on_their_effect": unique_families,
        "effects_by_family_count": buckets,
        "effects": effects,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("spell_table", type=Path, help="datpipe export-spell-table output")
    parser.add_argument("--json", action="store_true", help="print the full census as JSON")
    parser.add_argument("--top", type=int, default=15, help="effects to list per scope")
    args = parser.parse_args(argv)

    spells = json.loads(args.spell_table.read_text(encoding="utf-8"))["spells"]
    results = [census(spells, harmful_only=True), census(spells, harmful_only=False)]
    if args.json:
        print(json.dumps(results, indent=2))
        return 0
    for result in results:
        print(f"[{result['scope']}] {result['family_count']} families on {result['effect_count']} "
              f"target effects; {result['families_alone_on_their_effect']} alone on theirs; "
              f"effects by family count {result['effects_by_family_count']}")
        for row in result["effects"][:args.top]:
            print(f"  effect {row['target_effect']:>3}: {row['family_count']:>3} families, "
                  f"{row['spell_count']:>4} spells, <= {row['max_powers_per_speed']} levels per speed; "
                  f"e.g. {', '.join(row['sample_families'][:3])}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
