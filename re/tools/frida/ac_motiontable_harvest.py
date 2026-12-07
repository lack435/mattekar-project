#!/usr/bin/env python3
"""Harvest the setup_id -> motion_table_id map LIVE from the client.

The client DAT does NOT store which MotionTable a creature setup uses (the server assigns
it per object at spawn; Setup.DefaultMotionTable is 0 for almost all setups). But every
spawned object's MotionTableManager holds its active table, so we read setup_id +
motion_table_id off each live object and accumulate a map. Run it repeatedly while roaming
(or near a town/spawn) -- it MERGES into out/setup_motiontable.json, so coverage grows over
sessions. datpipe `export-runtime-rig-corpus --map <that json>` uses the harvested pairs.

Pure reads (safe live). Prereq: a character in-world (ac_login.py) + nothing else needed.

  py ac_motiontable_harvest.py [--out <json>] [--probe-only]
"""
import argparse
import json
import os
import sys

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

HERE = os.path.dirname(os.path.abspath(__file__))
# HERE is <repo>/re/tools/frida, so ../../.. is the repo root; map lands in <repo>/out.
DEFAULT_OUT = os.path.abspath(os.path.join(HERE, "..", "..", "..", "out", "setup_motiontable.json"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=DEFAULT_OUT, help="map JSON to merge into")
    ap.add_argument("--probe-only", action="store_true", help="just validate the offset chain, don't harvest")
    args = ap.parse_args()

    s = ac_frida_target.attach()
    sc = s.create_script(open(os.path.join(HERE, "motiontable_harvest.js")).read())
    sc.on("message", lambda mo, d: print("  [js]", mo.get("payload"), file=sys.stderr)
          if mo.get("type") == "send" and mo["payload"].get("type") != "ready" else None)
    sc.load()

    # 1) Validate the chain + DID offset on a player (its table must be 0x09000001).
    probe = sc.exports_sync.probe()
    print("== offset probe (player table should be 0x09000001 at off 40) ==")
    print(json.dumps(probe, indent=2))
    players = probe.get("players", [])
    ok = any(p.get("scan", {}).get("didAt40", "").lower() == "0x9000001" for p in players)
    print(f"\n+40 reads 0x09000001 for a player: {'YES' if ok else 'NO -- check scan.hits for the right offset'}")
    if args.probe_only:
        s.detach()
        return 0 if ok else 1

    # 2) Harvest all live objects.
    res = sc.exports_sync.harvest()
    s.detach()
    if "err" in res:
        sys.exit(f"harvest failed: {res['err']}")
    objs = res["objs"]

    # 3) Merge distinct (setup -> mtable) pairs (non-zero mtable only) into the map file.
    existing = {"kind": "setup_id -> motion_table_id (harvested live; first-seen wins, "
                        "resolve conflicts by hand-editing)", "map": {}, "samples": {}}
    if os.path.exists(args.out):
        try:
            existing = json.load(open(args.out))
            existing.setdefault("map", {})
            existing.setdefault("samples", {})
        except (ValueError, OSError) as e:
            # Do NOT fall through: we'd overwrite the (gitignored, un-recoverable) accumulated map
            # with an empty one. Abort so the user can restore/inspect a truncated or bad file.
            sys.exit(f"ERROR: {args.out} exists but could not be read ({e}); refusing to overwrite. "
                     f"Restore it from a backup, or delete it to start a fresh harvest, then re-run.")
    mp, samples = existing["map"], existing["samples"]

    added, conflicts, seen_setups = 0, [], set()
    for o in objs:
        setup, mtable, oid = o["setup"], o["mtable"], o["id"]
        if not setup or not mtable:
            continue
        seen_setups.add(setup)
        key = f"0x{setup:08X}"
        val = f"0x{mtable:08X}"
        if key not in mp:
            mp[key] = val
            samples[key] = f"0x{oid:08X}"
            added += 1
        elif mp[key] != val:
            conflicts.append((key, mp[key], val, f"0x{oid:08X}"))

    # Atomic write (tmp + replace): an interrupted write can't truncate/corrupt the accumulated map.
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    existing["count"] = len(mp)
    tmp = args.out + ".tmp"
    with open(tmp, "w") as fh:
        json.dump(existing, fh, indent=2)
    os.replace(tmp, args.out)

    print(f"\nharvest: {len(objs)} objects, {len(seen_setups)} distinct animated setups this pass; "
          f"+{added} new pair(s) -> {len(mp)} total in {args.out}")
    if conflicts:
        print(f"  WARNING: {len(conflicts)} setup(s) seen with a DIFFERENT table than recorded:")
        for k, old, new, oid in conflicts[:10]:
            print(f"    {k}: have {old}, saw {new} (obj {oid})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
