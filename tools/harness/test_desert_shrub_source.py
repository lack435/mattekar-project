"""Reject broken public shrub payloads before building their permanent bindings."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.world_art.desert_shrub_catalog import ASSET,SETUPS,validate_source


class DesertShrubSourceTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.source = Path(temporary.name)
        for level in range(4):
            name = ASSET+('-lod'+str(level) if level else '')
            record = dict(asset_id=name,provenance='ProjectAuthored',spdx_license='MIT',
                          target_setups=[hex(setup) for setup in SETUPS],
                          integration={'generated_collision':'None'})
            for suffix,key in (('.glb','export'),('.mesh.json','promotion')):
                data = (name+suffix).encode('ascii')
                (self.source/(name+suffix)).write_bytes(data)
                record[key] = {'sha256':hashlib.sha256(data).hexdigest()}
            if level==0:
                for filename in ('leaf-atlas.png','leaf-normal.png'):
                    (self.source/filename).write_bytes(filename.encode('ascii'))
                record['needle_atlas'] = dict(file='leaf-atlas.png',
                    sha256=hashlib.sha256(b'leaf-atlas.png').hexdigest())
                record['leaf_surface'] = dict(normal_file='leaf-normal.png',
                    normal_sha256=hashlib.sha256(b'leaf-normal.png').hexdigest())
            (self.source/(name+'.provenance.json')).write_text(json.dumps(record),encoding='ascii')

    def test_complete_source(self):
        self.assertEqual(validate_source(self.source)['asset_id'],ASSET)

    def test_corrupt_normal_is_rejected(self):
        (self.source/'leaf-normal.png').write_bytes(b'corrupt')
        with self.assertRaisesRegex(ValueError,'leaf map hash mismatch'):
            validate_source(self.source)

    def test_corrupt_distance_mesh_is_rejected(self):
        (self.source/(ASSET+'-lod3.glb')).write_bytes(b'corrupt')
        with self.assertRaisesRegex(ValueError,'payload hash mismatch'):
            validate_source(self.source)

    def test_missing_leaf_atlas_is_rejected(self):
        (self.source/'leaf-atlas.png').unlink()
        with self.assertRaises(FileNotFoundError):
            validate_source(self.source)
