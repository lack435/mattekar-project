"""Asset-backed tests (asset-equipped / nightly runner only -- self-skip without retail data).

Exercises the FULL terrain-proof pipeline against the real known-area manifest, and proves the suite
catches an end-to-end regression: mutating one height sample inside a pinned landblock's staged blob
must fail the check (via the export-vs-DAT identity invariant).
"""
import json
import os
import shutil
import struct
import unittest

from _helpers import TmpCase, asset_paths

from tools.terrain_conformance import terrain_proof as tp
from tools.terrain_conformance.datfile import DatFile, all_landblock_words, load_landblock

ASSETS = asset_paths()


@unittest.skipUnless(ASSETS is not None, "asset-equipped runner only (no DATs / staged terrain blobs)")
class KnownAreasDatTests(TmpCase):
    def test_check_passes_against_frozen_baseline(self):
        rep = os.path.join(self.tmp, "report.json")
        rc = tp.run("check", ASSETS["dat"], ASSETS["out"], ASSETS["manifest"], rep)
        report = json.load(open(rep))
        self.assertEqual(rc, 0, f"terrain-proof --check failed: {report['failures']} area(s)")
        self.assertEqual(report["failures"], 0)
        self.assertTrue(all(a["status"] == "OK" for a in report["areas"]))
        self.assertGreaterEqual(len(report["areas"]), 8)

    def test_dat_reader_matches_export_broadly(self):
        dat = DatFile(os.path.join(ASSETS["dat"], "client_cell_1.dat"))
        world = tp.WorldBlob(os.path.join(ASSETS["out"], "terrain_world.bin"))
        words = all_landblock_words(dat)
        self.assertEqual(len(words), world.count)
        bad = 0
        for w in words[::777]:
            lb = load_landblock(dat, w)
            rec = world.record(w)
            if rec is None or rec[0] != lb.height or rec[1] != lb.terrain:
                bad += 1
        self.assertEqual(bad, 0)

    def test_mutation_changed_height_in_staged_blob_is_caught(self):
        out = self.tmp
        for name in ("terrain_world.bin", "terrain_control.bin", "terrain_world.json"):
            src = os.path.join(ASSETS["out"], name)
            if os.path.exists(src):
                shutil.copyfile(src, os.path.join(out, name))

        manifest = json.load(open(ASSETS["manifest"]))
        word = int(manifest["areas"][0]["center_word"], 16)   # holtburg_center

        path = os.path.join(out, "terrain_world.bin")
        with open(path, "rb") as f:
            data = bytearray(f.read())
        table_len, = struct.unpack_from("<I", data, 18)
        base = 22 + table_len * 4
        rec = 2 + 81 + 81 * 2
        count, = struct.unpack_from("<I", data, 14)
        hit = False
        for i in range(count):
            o = base + i * rec
            w = (data[o] << 8) | data[o + 1]
            if w == word:
                data[o + 2] ^= 0x3F
                hit = True
                break
        self.assertTrue(hit, "pinned landblock not found in staged blob")
        with open(path, "wb") as f:
            f.write(data)

        rep = os.path.join(out, "report.json")
        rc = tp.run("check", ASSETS["dat"], out, ASSETS["manifest"], rep)
        self.assertEqual(rc, 1, "a changed height sample in a pinned landblock was NOT caught")
        report = json.load(open(rep))
        holt = next(a for a in report["areas"] if a["name"] == "holtburg_center")
        self.assertEqual(holt["status"], "MISMATCH")
        self.assertIn("export_matches_dat=False", holt["invariants"])


if __name__ == "__main__":
    unittest.main()
