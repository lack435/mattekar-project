#!/usr/bin/env python3
"""Build the COMPLETE setup_id -> motion_table_id map from the ACE world database.

The client DAT does not store which MotionTable a creature/NPC setup uses (Setup.DefaultMotionTable
is 0 for almost all setups); the server assigns it per object at spawn. The authoritative source is
the ACE *world* database: every weenie carries DID properties Setup (PropertyDataId 1) and
MotionTable (PropertyDataId 2). Pairing those across all weenies yields every animated setup in the
game -- the same setup_id -> motion_table_id map the live Frida harvest produces, but complete and
offline (no roaming, no running server).

The output JSON is exactly what `datpipe export-runtime-rig-corpus --map <json>` consumes:
    { "kind": "...", "count": N, "map": { "0x0200XXXX": "0x0900XXXX", ... },
      "alternates": { "0x0200XXXX": ["0x0900XXXX", ...], ... } }
`map` holds each setup's most common table (the idle datpipe bakes). A setup that weenies pair with
several tables keeps the others under `alternates`, most common first, so datpipe can also bake the
raw animations only those tables reach (issue #1731) -- human NPC setups alone carry 19 tables.

Get the world dump from the community ACE-World releases, e.g.:
    gh release download v0.9.294 --repo ACEmulator/ACE-World-16PY-Patches --pattern "*.sql.zip"
    unzip ACE-World-Database-v0.9.294.sql.zip

Then:
    py extract_world_motiontables.py --sql ACE-World-Database-v0.9.294.sql --out setup_motiontable.world.json

Pure offline text parsing -- no DB connection needed.
"""
import argparse
import collections
import json
import os
import re
import sys

# weenie_properties_d_i_d columns are (id, object_Id, type, value) -- so each dumped tuple has 4
# ints. type 1 = Setup, type 2 = MotionTable (ACE PropertyDataId); object_Id is the weenie class id.
TUPLE_RE = re.compile(r"\((\d+),(\d+),(\d+),(\d+)\)")
TYPE_SETUP = 1
TYPE_MOTIONTABLE = 2


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sql", required=True, help="path to the decompressed ACE-World *.sql dump")
    ap.add_argument("--out", required=True, help="output map JSON (feeds datpipe export-runtime-rig-corpus --map)")
    args = ap.parse_args()

    if not os.path.exists(args.sql):
        sys.exit(f"SQL dump not found: {args.sql}")

    setup_of, mtable_of = {}, {}
    insert_lines = 0
    with open(args.sql, "r", encoding="utf-8", errors="replace") as fh:
        for line in fh:
            if "INSERT INTO `weenie_properties_d_i_d`" not in line:
                continue
            insert_lines += 1
            for _id, obj, typ, val in TUPLE_RE.findall(line):
                obj, typ, val = int(obj), int(typ), int(val)
                if typ == TYPE_SETUP:
                    setup_of[obj] = val
                elif typ == TYPE_MOTIONTABLE:
                    mtable_of[obj] = val

    payload = build_payload(setup_of, mtable_of, os.path.basename(args.sql))
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    tmp = args.out + ".tmp"
    with open(tmp, "w", encoding="ascii", newline="\n") as fh:  # LF on every host, like the committed map
        json.dump(payload, fh, indent=2)
    os.replace(tmp, args.out)

    print(f"weenies: {len(setup_of)} with Setup DID, {len(mtable_of)} with MotionTable DID")
    print(f"distinct animated setups (0x02 -> 0x09): {payload['count']}  "
          f"({len(payload['alternates'])} had multiple tables)")
    print(f"-> {args.out}")


def build_payload(setup_of, mtable_of, source):
    """Pair each weenie's Setup with its MotionTable. `map` keeps each setup's most common table
    (ties keep the first weenie seen, so the committed map is stable); `alternates` lists the rest,
    most common first."""
    per_setup = collections.defaultdict(collections.Counter)
    for obj, setup in setup_of.items():
        mt = mtable_of.get(obj)
        if mt and (setup >> 24) == 0x02 and (mt >> 24) == 0x09:
            per_setup[setup][mt] += 1

    mp, alternates = {}, {}
    for setup, ctr in per_setup.items():
        ranked = [mt for mt, _ in ctr.most_common()]
        mp[f"0x{setup:08X}"] = f"0x{ranked[0]:08X}"
        if len(ranked) > 1:
            alternates[f"0x{setup:08X}"] = [f"0x{mt:08X}" for mt in ranked[1:]]

    return {
        "kind": "setup_id -> motion_table_id (from ACE world weenies; most-common table per setup, "
                "the other tables per setup under alternates)",
        "source": source,
        "count": len(mp),
        "map": dict(sorted(mp.items())),
        "alternates": dict(sorted(alternates.items())),
    }


if __name__ == "__main__":
    main()
