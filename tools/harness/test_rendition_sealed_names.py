"""Replacing and removing sealed export-cache names that report read-only (#7802).

Under Proton, Wine keeps a Local set's seal (a deny-write DACL) as Unix mode bits, so the shared
export-cache file it hard-links reports the read-only attribute, and the cache writers' renames
and deletes failed with "Access denied". Windows refuses the same operations on a read-only name,
so these fixtures reproduce it there: a hard-linked file pair carrying the attribute.
"""

from __future__ import annotations

import json
import os
import stat
import tempfile
import unittest
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import cookless_export_cache_v1 as export_cache
from tools.rendition import cookless_manifests_v1 as manifests


def _is_read_only(path: Path) -> bool:
    return bool(getattr(os.lstat(path), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_READONLY)


@unittest.skipUnless(os.name == "nt", "the read-only attribute is a Windows (and Wine) behavior")
class SealedNameTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.cache = self.root / "cache"
        self.local_set = self.root / "Local" / "sets" / "a"
        self.cache.mkdir()
        self.local_set.mkdir(parents=True)

    def _sealed_pair(self, name: str, data: bytes) -> tuple[Path, Path]:
        """The cache's name and the Local set's hard link to it, read-only as Wine reports a seal."""
        cached = self.cache / name
        cached.write_bytes(data)
        linked = self.local_set / name
        os.link(cached, linked)
        os.chmod(cached, stat.S_IREAD)
        self.assertTrue(_is_read_only(linked))
        return cached, linked

    def test_a_plain_replace_over_a_read_only_name_is_refused(self):
        # The failure the player hit, before the fix.
        cached, _ = self._sealed_pair("scene.json", b"old")
        fresh = self.cache / "fresh"
        fresh.write_bytes(b"new")
        with self.assertRaises(PermissionError):
            os.replace(fresh, cached)

    def test_a_rerun_step_replaces_the_sealed_output_and_the_set_keeps_its_bytes(self):
        cached, linked = self._sealed_pair("scene.json", b"old")
        priors = export_cache._set_aside_outputs([cached])
        cached.write_bytes(b"new")
        self.assertTrue(export_cache._settle_priors("scene", priors))
        self.assertEqual(cached.read_bytes(), b"new")
        self.assertFalse(export_cache._prior_path(cached).exists())
        self.assertEqual(linked.read_bytes(), b"old")

    def test_an_identical_rerun_puts_the_sealed_file_back(self):
        cached, linked = self._sealed_pair("scene.json", b"same")
        priors = export_cache._set_aside_outputs([cached])
        cached.write_bytes(b"same")
        self.assertTrue(export_cache._settle_priors("scene", priors))
        self.assertTrue(os.path.samefile(cached, linked))

    def test_a_step_left_with_a_prior_clears_a_sealed_name(self):
        cached, linked = self._sealed_pair("scene.json", b"stale")
        export_cache._prior_path(cached).write_bytes(b"older")
        priors = export_cache._set_aside_outputs([cached])
        self.assertFalse(cached.exists())
        self.assertEqual(linked.read_bytes(), b"stale")
        self.assertIn(cached, priors)

    def test_a_changed_particle_map_replaces_its_sealed_name(self):
        source = self.root / "source"
        source.mkdir()
        loose = self.cache
        for name, records in (("setup_particles.json", "setups"), ("script_particles.json", "scripts")):
            (source / name).write_text(json.dumps({"meshes": {"m": 1}, records: {"r": 1}}))
            self._sealed_pair(name, b"{}")
        manifests.stage_particle_playback_manifests(source, loose)
        for name in ("setup_particles.json", "script_particles.json"):
            self.assertEqual((loose / name).read_bytes(), (source / name).read_bytes())
            self.assertEqual((self.local_set / name).read_bytes(), b"{}")

    def test_removing_a_tree_of_sealed_links_keeps_the_other_names(self):
        cached, linked = self._sealed_pair("scene.json", b"kept")
        activation.remove_tree(self.local_set)
        self.assertFalse(self.local_set.exists())
        self.assertEqual(cached.read_bytes(), b"kept")

    def test_a_refusal_that_is_not_read_only_still_raises(self):
        target = self.cache / "busy"
        target.mkdir()
        fresh = self.cache / "fresh"
        fresh.write_bytes(b"new")
        with self.assertRaises(PermissionError):
            activation.replace_name(fresh, target)


if __name__ == "__main__":
    unittest.main()
