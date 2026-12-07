"""Cactus public payloads reject a missing or corrupt shared skin bake."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.world_art.desert_cactus_catalog import SETUPS, validate_source


class CactusSourceTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.source = Path(self.temporary.name)
        for size, setup in SETUPS.items():
            for level in range(4):
                name = 'desert-cactus-'+size+('-lod'+str(level) if level else '')
                record = dict(asset_id=name, target_setup=hex(setup),
                              provenance='ProjectAuthored', spdx_license='MIT',
                              integration={'generated_collision': 'None'})
                for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
                    data = (name+suffix).encode('ascii')
                    (self.source/(name+suffix)).write_bytes(data)
                    record[key] = {'sha256': hashlib.sha256(data).hexdigest()}
                self.write_record(name, record)
        for name in ('cactus-skin-fields', 'cactus-cork-normal'):
            data = name.encode('ascii')
            (self.source/(name+'.png')).write_bytes(data)
            self.write_record(name, dict(asset_id=name, provenance='ProjectAuthored',
                spdx_license='MIT', repeat_height_m=4,
                export={'sha256': hashlib.sha256(data).hexdigest()}))

    def write_record(self, name, record):
        (self.source/(name+'.provenance.json')).write_text(json.dumps(record), encoding='ascii')

    def test_complete_family(self):
        self.assertEqual(set(validate_source(self.source)), set(SETUPS))

    def test_corrupt_skin_is_rejected(self):
        (self.source/'cactus-skin-fields.png').write_bytes(b'corrupt')
        with self.assertRaisesRegex(ValueError, 'skin hash mismatch'):
            validate_source(self.source)

    def test_missing_cork_map_is_rejected(self):
        (self.source/'cactus-cork-normal.png').unlink()
        with self.assertRaises(FileNotFoundError):
            validate_source(self.source)


if __name__ == '__main__':
    unittest.main()
