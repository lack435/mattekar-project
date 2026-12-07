"""Promoted drag art integrity and per-rendition provider selection."""
import hashlib
import json
import shutil
import tempfile
import unittest
from pathlib import Path

from tools.interface_art import remastered_drop_marks as marks
from tools.rendition import authority_v1 as authority, build_p2_base, catalog_v1 as catalog
from tools.harness.optional_inputs import requires_authored_art


class RemasteredDropMarksTests(unittest.TestCase):
    def test_item_targets_have_independent_remastered_bundles(self):
        records, bundles = marks.build_specs()
        built = catalog.build_catalog(records, bundles)
        self.assertEqual(built.record_count, 4)
        self.assertEqual(built.bundle_count, 4)
        expected = {0x060011F7, 0x060011F8, 0x060011F9, 0x060011FA}
        self.assertEqual({record.target_key.identity for record in records},
                         {catalog.AssetIdentity.did32(did) for did in expected})
        for record in records:
            self.assertEqual(record.family, catalog.PresentationFamily.INTERFACE_ART)
            self.assertEqual(record.rendition, catalog.Rendition.REMASTERED)
            self.assertEqual(record.target_key.qualifiers,
                             (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, 'item'),))
            self.assertEqual(record.expected_class, '/Script/Engine.Texture2D')
        self.assertTrue(all(len(bundle.members) == 1 for bundle in bundles))

    def test_changed_pixels_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            shutil.copytree(marks.SOURCE, root, dirs_exist_ok=True)
            (root / 'accept.png').write_bytes(b'wrong art')
            with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                marks.build_specs(root)

    def test_a_repainted_mark_keeps_its_base_identity(self):
        def identities(records, bundles):
            return {record.core_id() for record in records} | {bundle.core_id() for bundle in bundles}

        before = identities(*marks.build_specs())
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            shutil.copytree(marks.SOURCE, root, dirs_exist_ok=True)
            manifest = json.loads((root / 'provenance.json').read_text())
            manifest['authored_revision'] += 1
            mark = manifest['textures'][0]
            (root / mark['file']).write_bytes(b'repainted')
            mark['sha256'] = hashlib.sha256(b'repainted').hexdigest()
            (root / 'provenance.json').write_text(json.dumps(manifest))
            self.assertEqual(identities(*marks.build_specs(root)), before)

    @requires_authored_art
    def test_base_owns_only_remastered_marks(self):
        policy = authority.parse(build_p2_base.authority_policy_bytes())
        for record in marks.build_specs()[0]:
            self.assertEqual(policy.resolve(record.target_key, record.family,
                                            catalog.Rendition.REMASTERED),
                             authority.AuthorityMode.BASE_ONLY)
            for rendition in (catalog.Rendition.CLASSIC, catalog.Rendition.RESTORED):
                self.assertEqual(policy.resolve(record.target_key, record.family, rendition),
                                 authority.AuthorityMode.LOCAL_ONLY)
