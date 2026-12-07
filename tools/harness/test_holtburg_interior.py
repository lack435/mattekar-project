"""Public source integrity for the selected rugs and global interior props."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'ue/Tools'))
from holtburg_interior_source import ROOT, validate
from tools.harness.optional_inputs import requires_authored_art


class InteriorSourceTests(unittest.TestCase):
    @requires_authored_art
    def test_shipped_source_passes_the_validator(self):
        for path in (ROOT / 'artwork').glob('*.png'):
            if path.read_bytes().startswith(b'version https://git-lfs.github.com/spec/v1'):
                self.skipTest('CI artwork is not hydrated')
        self.assertTrue(validate().is_dir())

    def test_corruption_and_path_escape(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'rug').write_bytes(b'original')
            manifest = dict(schema='mattekar.interior-dressing.v1',
                            files={'rug': hashlib.sha256(b'original').hexdigest()})
            (root / 'manifest.json').write_text(json.dumps(manifest))
            self.assertEqual(validate(root), root.resolve())
            (root / 'rug').write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                validate(root)
            manifest['files'] = {'../escape': 'unused'}
            (root / 'manifest.json').write_text(json.dumps(manifest))
            with self.assertRaisesRegex(ValueError, 'escapes source boundary'):
                validate(root)


if __name__ == '__main__':
    unittest.main()
