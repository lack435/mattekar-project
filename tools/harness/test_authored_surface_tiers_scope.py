"""A scoped authored surface tier refresh publishes only tier sets that exist (issue #3195).

authored_surface_tiers.build runs in the editor; `unreal` is stubbed with a fake asset registry and
the two editor-bound steps (discovery, MIC authoring) are replaced, so the manifest it writes is the
behavior under test.
"""
import importlib
import json
import os
import sys
import tempfile
import types
import unittest
from unittest import mock

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
TOOLS = os.path.join(REPO, "ue", "Tools")
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

import surface_shader_variants as contract  # noqa: E402

ARCANUM = "/Game/Mattekar/Rendition/WorldArt/Gharundim/Arcanum25E3/M_timber"
BAZAAR = "/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/M_Arcade"
TENT = "/Game/Mattekar/Rendition/WorldArt/Gharundim/TentF06/M_Canvas"


class ScopedBuild(unittest.TestCase):
    def build(self, saved, masters, entry="build"):
        """Run build() (or the save hook's refresh_saved) over three discovered masters, `saved` of
        which already have their four tier MICs on disk; refreshing a master saves its set. Returns
        (manifest sources, refreshed), or (None, refreshed) when no manifest was written."""
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        on_disk = {contract.authored_variant_path(master, tier)
                   for master in saved for tier in contract.TIERS}
        warnings = []
        fake = types.ModuleType("unreal")
        fake.EditorAssetLibrary = types.SimpleNamespace(does_asset_exist=lambda path: path in on_disk)
        fake.Paths = types.SimpleNamespace(project_content_dir=lambda: temp.name)
        fake.log = lambda _message: None
        fake.log_warning = warnings.append
        refreshed = []

        def refresh(master):
            refreshed.append(master)
            on_disk.update(contract.authored_variant_path(master, tier) for tier in contract.TIERS)

        with mock.patch.dict(sys.modules, {"unreal": fake}):
            sys.modules.pop("authored_surface_tiers", None)
            tiers = importlib.import_module("authored_surface_tiers")
            with mock.patch.object(tiers, "discover_masters", return_value=(ARCANUM, BAZAAR, TENT)), \
                    mock.patch.object(tiers, "refresh", side_effect=refresh):
                getattr(tiers, entry)(masters)
            if not os.path.exists(tiers.manifest_file()):
                return None, refreshed
            with open(tiers.manifest_file(), encoding="ascii") as handle:
                manifest = json.load(handle)
        self.assertTrue(contract.validate_authored_manifest(manifest))
        for row in manifest["materials"]:
            self.assertTrue(set(row["variants"]) <= on_disk, f"{row['source']} names missing tier MICs")
        self.warnings = warnings
        return [row["source"] for row in manifest["materials"]], refreshed

    def test_scoped_refresh_leaves_out_an_unsaved_bundle(self):
        sources, refreshed = self.build(saved={BAZAAR}, masters=[ARCANUM])
        self.assertEqual(refreshed, [ARCANUM])
        self.assertEqual(sources, [contract.object_path(ARCANUM), contract.object_path(BAZAAR)])
        self.assertEqual(len(self.warnings), 1)
        self.assertIn(TENT, self.warnings[0])

    def test_scoped_refresh_of_the_unsaved_master_publishes_it(self):
        sources, _ = self.build(saved={ARCANUM, BAZAAR}, masters=[TENT])
        self.assertEqual(sources, [contract.object_path(m) for m in (ARCANUM, BAZAAR, TENT)])
        self.assertEqual(self.warnings, [])

    def test_saved_masters_refresh_only_the_tier_gated_ones(self):
        # The save hook passes every saved lit world master: curated sources and ungated masters
        # are not discovered, so they are skipped rather than refused (issue #4591).
        curated = "/Game/Mattekar/RuntimeContent/M_AcCurated"
        sources, refreshed = self.build(saved={ARCANUM}, masters=[curated, TENT, TENT],
                                        entry="refresh_saved")
        self.assertEqual(refreshed, [TENT])
        self.assertEqual(sources, [contract.object_path(ARCANUM), contract.object_path(TENT)])

    def test_saving_only_ungated_masters_leaves_the_manifest_alone(self):
        sources, refreshed = self.build(saved=set(), masters=["/Game/Mattekar/Rendition/M_Dry"],
                                        entry="refresh_saved")
        self.assertEqual((sources, refreshed), (None, []))

    def test_full_refresh_authors_and_lists_every_master(self):
        sources, refreshed = self.build(saved=set(), masters=None)
        self.assertEqual(refreshed, [ARCANUM, BAZAAR, TENT])
        self.assertEqual(len(sources), 3)


if __name__ == "__main__":
    unittest.main()
