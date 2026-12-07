"""Determinism regression for import_shard_static.merge_shards: the merged manifests must be
BYTE-IDENTICAL regardless of --workers, and must match solo import_assets.py's canonical key order
(families concatenated in run_pass call order -- setups then gfxobjs for setup_meshes.json --
each in sorted-source order). The manifests stage byte-for-byte into pakchunk1, so a worker-count-
dependent or non-solo order would change the chunk hash on fresh installs (ground rule 7).

Pure-logic: builds a fake source tree + synthetic per-worker shard files and runs the real merge.
No editor. See import_assets.py main() -- the sorted setup_0x*/gfxobj_0x* globs and their
run_pass("setups")/run_pass("gfxobjs") calls -- for the solo order this encodes."""
import glob
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools"))
import import_shard_static as iss  # noqa: E402

# Ids chosen so a NAIVE global sort would reorder families: gfxobjs are 0x01.. (sort BELOW) but solo
# writes setups (0x02..) FIRST. Within a family the ids are deliberately out of order to prove the
# merge sorts within the family too. 0x0200000A vs 0x02000010 also exercises hex string ordering.
# One setup carries a placement VARIANT (setup_<id>_p<key>) to exercise the split("_",1)[1] key.
SETUPS = ["0x02000002", "0x02000001", "0x02000010", "0x0200000A", "0x02000001_p3"]
GFXOBJS = ["0x01000002", "0x01000001", "0x0100000F"]
ENVCELLS = ["0x0A000003", "0x0A000001", "0x0A000002"]
LANDS = ["0x00FF", "0x0001", "0x0002"]

# (map basename, [(family filename-prefix, ids)]) in solo's run_pass call order.
MAP_FAMILIES = {
    "setup_meshes": [("setup", SETUPS), ("gfxobj", GFXOBJS)],
    "envcell_meshes": [("envcell", ENVCELLS)],
    "landblock_meshes": [("land", LANDS)],
}


def _objpath(key):
    return f"/Game/AcAssets/x/{key}.{key}"


def _make_src(src):
    """Empty glTFs named as the importers expect, so _canonical_key_order can glob + sort them."""
    for families in MAP_FAMILIES.values():
        for prefix, ids in families:
            for key in ids:
                open(os.path.join(src, f"{prefix}_{key}.gltf"), "w").close()


def _canonical_solo_keys(map_base):
    """The order solo would write: each family sorted by filename, families in call order."""
    order = []
    for prefix, ids in MAP_FAMILIES[map_base]:
        for f in sorted(f"{prefix}_{k}" for k in ids):
            order.append(f.split("_", 1)[1])
    return order


def _write_shards(manifests, n):
    """Write synthetic worker shard files exactly as import_assets.py run_pass would under
    AC_IMPORT_SHARD=i/n: worker i takes files[i::n] of each family's SORTED list, and its
    setup_meshes shard holds setups[i::n] THEN gfxobjs[i::n] (run_pass call order)."""
    for map_base, families in MAP_FAMILIES.items():
        for i in range(n):
            shard_map, shard_hash = {}, {}
            for prefix, ids in families:
                for f in sorted(f"{prefix}_{k}" for k in ids)[i::n]:
                    key = f.split("_", 1)[1]
                    shard_map[key] = _objpath(key)
                    shard_hash[key] = f"hash-{key}"
            with open(os.path.join(manifests, f"{map_base}.shard{i}.json"), "w", encoding="utf-8") as fh:
                json.dump(shard_map, fh)
            with open(os.path.join(manifests, f"{map_base}.hashes.shard{i}.json"), "w", encoding="utf-8") as fh:
                json.dump(shard_hash, fh)


def _canonical_orders(src):
    """Build the {map_base: source-order keys} snapshot exactly as main() does, via the module's
    own _canonical_key_order -- so the merge is driven by the real snapshot logic, not the test's."""
    return {mb: iss._canonical_key_order(mb, src) for mb in MAP_FAMILIES}


def _read_manifests(manifests):
    out = {}
    for p in sorted(glob.glob(os.path.join(manifests, "*.json"))):
        if ".shard" in os.path.basename(p):
            continue  # readable shards are removed after merge; guard anyway
        with open(p, "rb") as fh:
            out[os.path.basename(p)] = fh.read()
    return out


def _merge_for_workers(n, seed=None):
    """Run the real merge over n synthetic workers in an isolated manifests dir; return
    {filename: raw bytes} for every canonical file produced. `seed` optionally pre-writes an
    existing canonical map (id -> value) per map_base to exercise the incremental path."""
    with tempfile.TemporaryDirectory() as src, tempfile.TemporaryDirectory() as manifests:
        _make_src(src)
        for map_base, entries in (seed or {}).items():
            with open(os.path.join(manifests, f"{map_base}.json"), "w", encoding="utf-8") as fh:
                json.dump(entries, fh)
            with open(os.path.join(manifests, f"{map_base}.hashes.json"), "w", encoding="utf-8") as fh:
                json.dump({k: f"hash-{k}" for k in entries}, fh)
        _write_shards(manifests, n)
        with mock.patch.object(iss, "MANIFESTS", manifests):
            iss.merge_shards(_canonical_orders(src))
        return _read_manifests(manifests)


class MergeDeterminism(unittest.TestCase):
    def test_byte_identical_across_worker_counts(self):
        b1, b2, b3 = _merge_for_workers(1), _merge_for_workers(2), _merge_for_workers(3)
        self.assertEqual(set(b1), {"setup_meshes.json", "setup_meshes.hashes.json",
                                   "envcell_meshes.json", "envcell_meshes.hashes.json",
                                   "landblock_meshes.json", "landblock_meshes.hashes.json"})
        self.assertEqual(b1, b2, "merged bytes differ between 1 and 2 workers")
        self.assertEqual(b2, b3, "merged bytes differ between 2 and 3 workers")

    def test_matches_solo_family_blocked_order(self):
        out = _merge_for_workers(3)
        for map_base in MAP_FAMILIES:
            keys = list(json.loads(out[f"{map_base}.json"]).keys())
            self.assertEqual(keys, _canonical_solo_keys(map_base),
                             f"{map_base}.json key order does not match solo's")
            hkeys = list(json.loads(out[f"{map_base}.hashes.json"]).keys())
            self.assertEqual(hkeys, _canonical_solo_keys(map_base),
                             f"{map_base}.hashes.json key order does not match solo's")

    def test_incremental_preserves_existing_order_then_appends_new(self):
        # Solo incremental keeps a skipped/unchanged entry in place and appends new keys in source
        # order -- it does NOT rebuild the whole map. Seed two setup keys in a NON-canonical order;
        # the merge must keep them first (in seed order), then append the rest in source order.
        seed_keys = ["0x02000010", "0x02000002"]   # 0x02000001 sorts first but is NEW here
        out = _merge_for_workers(3, seed={"setup_meshes": {k: f"OLD-{k}" for k in seed_keys}})
        keys = list(json.loads(out["setup_meshes.json"]).keys())
        expected = seed_keys + [k for k in _canonical_solo_keys("setup_meshes") if k not in seed_keys]
        self.assertEqual(keys, expected,
                         "incremental merge must preserve existing order then append new in source order")
        self.assertLess(keys.index("0x02000010"), keys.index("0x02000001"),
                        "a pre-existing later-sorting key must stay ahead of a new earlier-sorting key")

    def test_incremental_byte_identical_across_worker_counts(self):
        seed = {"setup_meshes": {"0x02000010": "OLD", "0x02000002": "OLD"}}
        self.assertEqual(_merge_for_workers(1, seed=seed), _merge_for_workers(3, seed=seed),
                         "incremental merge must be byte-identical across worker counts too")

    def test_fails_closed_on_source_drift_for_known_base(self):
        # A merged key absent from the up-front source snapshot (src drifted between snapshot and
        # merge) must RAISE for a known map base, not silently write an unproven byte order.
        with tempfile.TemporaryDirectory() as manifests:
            with open(os.path.join(manifests, "setup_meshes.shard0.json"), "w", encoding="utf-8") as fh:
                json.dump({"0xDEADBEEF": "/Game/x"}, fh)
            with mock.patch.object(iss, "MANIFESTS", manifests), \
                 mock.patch.object(iss, "MERGE_MAPS", ("setup_meshes.json",)):
                with self.assertRaises(RuntimeError):
                    iss.merge_shards({"setup_meshes": []})   # snapshot does not contain 0xDEADBEEF

    def test_matches_direct_one_worker_canonical_write(self):
        # A real --workers 1 run has SHARD_N==1, so import_assets.py writes the canonical map
        # DIRECTLY (no .shard files, merge is a no-op). The multi-worker merged bytes must therefore
        # equal a direct solo-order canonical write through the SAME serializer the importer uses.
        out3 = _merge_for_workers(3)
        with tempfile.TemporaryDirectory() as d:
            for map_base in MAP_FAMILIES:
                keys = _canonical_solo_keys(map_base)
                p = os.path.join(d, f"{map_base}.json")
                hp = os.path.join(d, f"{map_base}.hashes.json")
                iss.write_json_atomic(p, {k: _objpath(k) for k in keys}, indent=1, encoding="utf-8")
                iss.write_json_atomic(hp, {k: f"hash-{k}" for k in keys}, indent=1, encoding="utf-8")
                with open(p, "rb") as fh:
                    self.assertEqual(fh.read(), out3[f"{map_base}.json"],
                                     f"{map_base}.json merge bytes != direct 1-worker/solo write")
                with open(hp, "rb") as fh:
                    self.assertEqual(fh.read(), out3[f"{map_base}.hashes.json"],
                                     f"{map_base}.hashes.json merge bytes != direct 1-worker/solo write")

    def test_not_a_naive_global_sort(self):
        # setup_meshes holds setups (0x02..) and gfxobjs (0x01..). A global sort would put the
        # gfxobjs first; solo (and thus the merge) must keep the setups block first.
        keys = list(json.loads(_merge_for_workers(2)["setup_meshes.json"]).keys())
        self.assertTrue(keys[0].startswith("0x02"),
                        "first key should be a setup (family order), not the globally-smallest id")
        self.assertNotEqual(keys, sorted(keys), "order must be family-blocked, not a global sort")


if __name__ == "__main__":
    unittest.main()
