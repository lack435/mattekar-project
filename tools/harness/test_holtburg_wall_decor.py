"""Behavior checks for the public wall-art source boundary."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'ue/Tools'))
from holtburg_wall_decor_source import ROOT, validate
from tools.harness.optional_inputs import requires_authored_art


class WallDecorSourceTests(unittest.TestCase):
    @requires_authored_art
    def test_promoted_payload(self):
        # CI deliberately leaves large artwork as LFS pointers; the editor
        # validator requires the real bytes before it mutates any saved assets.
        for image in (ROOT / 'artwork').glob('*.png'):
            with image.open('rb') as stream:
                if stream.read(64).startswith(b'version https://git-lfs.github.com/spec/v1'):
                    self.skipTest('Authored artwork is not hydrated in this checkout')
        self.assertTrue(validate().is_dir())

    def test_corrupt_and_escaping_payloads_are_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            asset = root / 'art.png'
            asset.write_bytes(b'original')
            record = dict(schema='mattekar.wall-decor.v1',
                          files={'art.png': hashlib.sha256(asset.read_bytes()).hexdigest()})
            manifest = root / 'manifest.json'
            manifest.write_text(json.dumps(record))
            self.assertEqual(validate(root), root.resolve())
            asset.write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                validate(root)
            record['files'] = {'../outside.png': 'unused'}
            manifest.write_text(json.dumps(record))
            with self.assertRaisesRegex(ValueError, 'escapes source boundary'):
                validate(root)


if __name__ == '__main__':
    unittest.main()
