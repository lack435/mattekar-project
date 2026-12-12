"""The export's loose-root tidy, developer root and player cache alike (#4455, #4666): retired paths are
pruned, current contract files and export byproducts stay, and anything else is reported rather than
deleted."""

import contextlib
import io
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.rendition import activation_v1 as activation
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import production_pack_v1 as production


def _touch(path: Path) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"x")
    return path


class LooseRootTidyTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.base = Path(temporary.name)
        self.root = self.base / "AcAssets"
        for name in production.RUNTIME_LOOSE_FILES:
            _touch(self.root / name)

    def tidy(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            pack.tidy_loose_root(
                self.root, pack.cookless_export_steps(self.base / "dat", self.root, self.base / "src"))
        return output.getvalue()

    def test_prunes_retired_paths_and_keeps_contract_and_byproducts(self):
        _touch(self.root / "landblock_olthoi_wide_rooms.bin")
        _touch(self.root / "payload" / "environment" / "biome" / "biome_town_wear_v1.acbw")
        _touch(self.root / "_biome_compact_a0b0" / "biome_production_source_v1.acbs")
        byproducts = [_touch(self.root / "gfxobj_0x01000007.gltf"),
                      _touch(self.root / "textures" / "0600378B.png"),
                      _touch(self.root / "payload" / "environment" / "water" / "reconstruction_report_v1.json")]

        output = self.tidy()

        self.assertFalse((self.root / "landblock_olthoi_wide_rooms.bin").exists())
        self.assertFalse((self.root / "payload" / "environment" / "biome" / "biome_town_wear_v1.acbw").exists())
        self.assertFalse((self.root / "_biome_compact_a0b0").exists())
        for name in production.RUNTIME_LOOSE_FILES:
            self.assertTrue((self.root / name).is_file(), name)
        for path in byproducts:
            self.assertTrue(path.is_file(), path)
        self.assertNotIn("WARNING", output)

    def test_unknown_file_is_reported_not_deleted(self):
        retired = _touch(self.root / "landblock_retired.bin")
        output = self.tidy()
        self.assertTrue(retired.is_file())
        self.assertIn("landblock_retired.bin", output)
        self.assertIn("RETIRED_LOOSE_PATHS", output)

    def test_never_removes_a_contract_file_or_a_path_outside_the_root(self):
        outside = _touch(self.base / "outside.bin")
        current = production.RUNTIME_LOOSE_FILES[0]
        with contextlib.redirect_stdout(io.StringIO()):
            removed = pack.prune_retired_loose_paths(self.root, ("../outside.bin", current, ".."))
        self.assertEqual(removed, [])
        self.assertTrue(outside.is_file())
        self.assertTrue((self.root / current).is_file())

    @unittest.skipUnless(sys.platform == "win32", "directory junctions are Windows-only")
    def test_a_junction_on_the_way_is_never_followed(self):
        import _winapi
        elsewhere = _touch(self.base / "elsewhere" / "environment" / "biome" / "biome_town_wear_v1.acbw")
        shutil.rmtree(self.root / "payload")
        _winapi.CreateJunction(str(self.base / "elsewhere"), str(self.root / "payload"))
        self.addCleanup(os.rmdir, self.root / "payload")
        with contextlib.redirect_stdout(io.StringIO()) as output:
            removed = pack.prune_retired_loose_paths(
                self.root, ("payload/environment/biome/biome_town_wear_v1.acbw",))
        self.assertEqual(removed, [])
        self.assertTrue(elsewhere.is_file())
        self.assertIn("under a link", output.getvalue())

    def test_a_player_cache_is_tidied_without_touching_a_version_that_links_the_file(self):
        # ADR 0047: an installed version's Local set hard-links (and seals) its artifacts from the
        # shared cache. Pruning the cache's name must leave that set's name and bytes as they were.
        retired = self.root / "landblock_olthoi_wide_rooms.bin"
        retired.write_bytes(b"older version's rooms")
        linked = self.base / "versions" / "older" / "Local" / "landblock_olthoi_wide_rooms.bin"
        linked.parent.mkdir(parents=True)
        if not activation._link_sealed(retired, linked):
            self.skipTest("this volume cannot hard-link and seal")
        with mock.patch.multiple(pack, CACHE_ROOT=self.base, CONTENT_ACASSETS=self.root), \
                contextlib.redirect_stdout(io.StringIO()) as output:
            pack._tidy_export_loose_root(self.base / "dat")
        self.assertIn("removed 1 retired", output.getvalue())
        self.assertFalse(retired.exists())
        self.assertEqual(linked.read_bytes(), b"older version's rooms")

    def test_a_removal_failure_is_reported_and_the_rest_continue(self):
        _touch(self.root / "landblock_envcell_sweep.bin")
        _touch(self.root / "landblock_olthoi_wide_rooms.bin")
        real_unlink = os.unlink

        def unlink(path, *args, **kwargs):
            if Path(path).name == "landblock_envcell_sweep.bin":
                raise PermissionError("held open")
            return real_unlink(path, *args, **kwargs)

        with mock.patch.object(activation.os, "unlink", unlink):
            output = self.tidy()
        self.assertIn("could not remove retired landblock_envcell_sweep.bin", output)
        self.assertFalse((self.root / "landblock_olthoi_wide_rooms.bin").exists())


if __name__ == "__main__":
    unittest.main()
