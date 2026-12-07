"""Portable (dep-free) tests for STAGE T1: artifact identity + the fail-closed terrain staging gate.

Built entirely from synthetic ACTW/ACTC blobs. Proves the identity digests are correct AND that the
gate detects the regressions the old size-sample fingerprint missed:
  * a middle-of-file, SAME-SIZE terrain-blob mutation (the equal-size interior hole);
  * a stale / mismatched staged blob (destination digest != source);
  * a missing / partial blob (fail closed with a raise).
"""
import json
import os
import shutil
import unittest

from _helpers import TmpCase

from tools.terrain_conformance import artifact_identity as ai
from tools.terrain_conformance import synthetic as syn


def _write_world(d):
    data, _table = syn.build_actw({
        (10 << 8) | 20: (syn.synth_heights(10, 20), syn.synth_terrain(10, 20)),
        (11 << 8) | 20: (syn.synth_heights(11, 20), syn.synth_terrain(11, 20)),
    })
    with open(os.path.join(d, "terrain_world.bin"), "wb") as f:
        f.write(data)


def _write_control(d, res=8):
    blocks = {
        (10 << 8) | 20: syn.synth_control_planes((10 << 8) | 20, res, uniform=True),
        (11 << 8) | 20: syn.synth_control_planes((11 << 8) | 20, res, uniform=False),
    }
    with open(os.path.join(d, "terrain_control.bin"), "wb") as f:
        f.write(syn.build_actc_v3(blocks, res))


def _make_out(d, res=8):
    _write_world(d)
    _write_control(d, res)
    return ai.compute_identity(d)


class IdentityTests(TmpCase):
    def test_compute_identity_fields(self):
        ident = _make_out(self.tmp)
        self.assertEqual(ident["actw_version"], 1)
        self.assertEqual(ident["actc_version"], 3)
        self.assertEqual(ident["vertex_dim"], 9)
        self.assertEqual(ident["control_res"], 8)
        self.assertEqual(ident["landblock_count"], 2)
        self.assertAlmostEqual(ident["block_meters"], 192.0, places=3)
        self.assertEqual(len(ident["terrain_world_sha256"]), 64)
        self.assertEqual(len(ident["terrain_control_sha256"]), 64)

    def test_headers_reject_wrong_magic(self):
        p = os.path.join(self.tmp, "terrain_world.bin")
        with open(p, "wb") as f:
            f.write(b"XXXX" + b"\x00" * 20)
        with self.assertRaises(ai.TerrainStagingError):
            ai.read_actw_header(p)


class MiddleByteHoleTests(TmpCase):
    def test_middle_byte_same_size_mutation_changes_fingerprint(self):
        _write_world(self.tmp)
        _write_control(self.tmp, res=64)      # big enough to have a real interior
        fp0 = ai.terrain_stage_fingerprint(self.tmp)
        d0 = ai.source_digests(self.tmp)["terrain_control.bin"]

        path = os.path.join(self.tmp, "terrain_control.bin")
        size0 = os.path.getsize(path)
        with open(path, "r+b") as f:
            mid = size0 // 2
            f.seek(mid)
            b = f.read(1)
            f.seek(mid)
            f.write(bytes([b[0] ^ 0xFF]))
        self.assertEqual(os.path.getsize(path), size0, "mutation must preserve size")
        self.assertNotEqual(ai.terrain_stage_fingerprint(self.tmp), fp0,
                            "equal-size interior mutation slipped through")
        self.assertNotEqual(ai.source_digests(self.tmp)["terrain_control.bin"], d0)

    def test_world_bin_middle_byte_mutation_changes_fingerprint(self):
        _write_world(self.tmp)
        _write_control(self.tmp)
        fp0 = ai.terrain_stage_fingerprint(self.tmp)
        path = os.path.join(self.tmp, "terrain_world.bin")
        size0 = os.path.getsize(path)
        with open(path, "r+b") as f:
            mid = size0 // 2
            f.seek(mid)
            b = f.read(1)
            f.seek(mid)
            f.write(bytes([b[0] ^ 0x01]))
        self.assertEqual(os.path.getsize(path), size0)
        self.assertNotEqual(ai.terrain_stage_fingerprint(self.tmp), fp0)


class ManifestIdentityTests(TmpCase):
    def test_match_and_mismatch(self):
        ident = _make_out(self.tmp)
        with open(os.path.join(self.tmp, "terrain_world.json"), "w") as f:
            json.dump({"identity": ident}, f)
        self.assertIsNotNone(ai.verify_source_against_manifest(self.tmp))
        ident_bad = dict(ident)
        ident_bad["terrain_world_sha256"] = "0" * 64
        with open(os.path.join(self.tmp, "terrain_world.json"), "w") as f:
            json.dump({"identity": ident_bad}, f)
        with self.assertRaises(ai.TerrainStagingError):
            ai.verify_source_against_manifest(self.tmp)

    def test_no_identity_block_is_backcompat(self):
        _make_out(self.tmp)
        with open(os.path.join(self.tmp, "terrain_world.json"), "w") as f:
            json.dump({"landblockCount": 2}, f)
        self.assertIsNone(ai.verify_source_against_manifest(self.tmp))   # no-op, no raise


class DestinationVerifyTests(TmpCase):
    def test_detects_stale_and_partial(self):
        src = os.path.join(self.tmp, "src")
        dst = os.path.join(self.tmp, "dst")
        os.makedirs(src)
        os.makedirs(dst)
        _write_world(src)
        _write_control(src)
        digests = ai.source_digests(src)
        for name in ai.TERRAIN_BLOBS:
            shutil.copyfile(os.path.join(src, name), os.path.join(dst, name))
        ai.verify_destination(dst, digests)   # clean copy verifies
        with open(os.path.join(dst, "terrain_world.bin"), "r+b") as f:
            f.seek(30)
            f.write(b"\xAA")
        with self.assertRaises(ai.TerrainStagingError):
            ai.verify_destination(dst, digests)

    def test_missing_blob_fails_closed(self):
        _write_world(self.tmp)   # control missing
        with self.assertRaises(ai.TerrainStagingError):
            ai.source_digests(self.tmp)
        with self.assertRaises(ai.TerrainStagingError):
            ai.compute_identity(self.tmp)


if __name__ == "__main__":
    unittest.main()
