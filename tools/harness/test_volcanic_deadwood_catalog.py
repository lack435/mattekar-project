"""Failures that could publish mismatched art or bind the wrong presentation family."""
import tempfile
import shutil
import unittest
from pathlib import Path

from tools.world_art import volcanic_deadwood_catalog as deadwood
from tools.rendition import catalog_v1 as catalog
from tools.rendition import authority_v1 as authority, build_p2_base
from tools.harness.optional_inputs import requires_authored_art


class VolcanicDeadwoodCatalogTests(unittest.TestCase):
    @requires_authored_art
    def test_accepted_family_is_remastered_world_art(self):
        records, bundles = deadwood.build_specs()
        self.assertEqual(len(records), 2)
        self.assertEqual(len(bundles), 2)
        for size, record in zip(deadwood.SETUPS, records):
            self.assertEqual(record.family, catalog.PresentationFamily.WORLD_ART)
            self.assertEqual(record.rendition, catalog.Rendition.REMASTERED)
            self.assertEqual(record.paths, (deadwood.mesh_path(size),))
            self.assertEqual(record.target_key.identity,
                             catalog.AssetIdentity.did32(deadwood.SETUPS[size]))

    @requires_authored_art
    def test_altered_import_texture_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            shutil.copytree(deadwood.SOURCE, root, dirs_exist_ok=True)
            (root / 'deadwood-normal.png').write_bytes(b'wrong texture')
            with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                deadwood.validate_source(root)

    @requires_authored_art
    def test_production_authority_selects_authored_trees_only_in_remastered(self):
        policy = authority.parse(build_p2_base.authority_policy_bytes())
        for record in deadwood.build_specs()[0]:
            self.assertEqual(policy.resolve(record.target_key, record.family,
                                            catalog.Rendition.REMASTERED),
                             authority.AuthorityMode.BASE_ONLY)
            self.assertEqual(policy.resolve(record.target_key, record.family,
                                            catalog.Rendition.CLASSIC),
                             authority.AuthorityMode.LOCAL_ONLY)
            self.assertNotEqual(policy.resolve(record.target_key, record.family,
                                               catalog.Rendition.RESTORED),
                                authority.AuthorityMode.BASE_ONLY)
