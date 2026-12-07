"""Failures that could publish mismatched art or bind the wrong presentation family."""
import tempfile
import shutil
import unittest
from pathlib import Path

from tools.world_art import volcanic_pillar_catalog as pillars
from tools.rendition import catalog_v1 as catalog
from tools.harness.optional_inputs import requires_authored_art


class VolcanicPillarCatalogTests(unittest.TestCase):
    @requires_authored_art
    def test_accepted_family_is_remastered_world_art(self):
        records, bundles = pillars.build_specs()
        expected = {
            0x02000D66: 'short', 0x02000D67: 'medium', 0x02000D68: 'tall',
            0x020003C1: 'obelisk', 0x02000B2C: 'obelisk', 0x020015CE: 'obelisk',
            0x02001790: 'obelisk-tip', 0x02001799: 'obelisk-side-half',
            0x0200179A: 'obelisk-side-full',
        }
        self.assertEqual(len(records), len(expected))
        self.assertEqual(len(bundles), len(expected))
        self.assertEqual(len({bundle.key for bundle in bundles}), len(expected))
        by_identity = {record.target_key.identity: record for record in records}
        for setup, size in expected.items():
            record = by_identity[catalog.AssetIdentity.did32(setup)]
            self.assertEqual(record.family, catalog.PresentationFamily.WORLD_ART)
            self.assertEqual(record.rendition, catalog.Rendition.REMASTERED)
            self.assertEqual(record.paths, (pillars.mesh_path(size),))

    @requires_authored_art
    def test_altered_import_texture_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            shutil.copytree(pillars.SOURCE, root, dirs_exist_ok=True)
            (root / 'pillar-normal.png').write_bytes(b'wrong texture')
            with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                pillars.validate_source(root)
