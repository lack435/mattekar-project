import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.aluvian_plaster_payload import load


class AluvianPlasterPayloadTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        content = {
            'material.json': json.dumps({'export_identity': 'test-plaster'}),
            'weathering.hlsl': 'float age = 0;',
            'surface.hlsl': 'float roughness = .91;',
        }
        for name, text in content.items():
            (self.root / name).write_text(text, encoding='ascii')
        self.payload = {
            'schema': 'mattekar.aluvian-plaster.v1', 'spdx_license': 'MIT', 'identity': 'test-plaster',
            'clean_texture': '/Game/Accepted/Clean',
            'materials': {'Panel': {'shader': 'surface.hlsl', 'kind': 0}},
            'files': {name: hashlib.sha256((self.root / name).read_bytes()).hexdigest() for name in content},
        }
        self.write_manifest()

    def write_manifest(self):
        (self.root / 'payload.json').write_text(json.dumps(self.payload), encoding='ascii')

    def test_self_contained_payload_loads(self):
        self.assertEqual(load(self.root), self.payload)

    def test_changed_shader_is_rejected(self):
        (self.root / 'surface.hlsl').write_text('changed', encoding='ascii')
        with self.assertRaisesRegex(ValueError, 'hash mismatch'):
            load(self.root)

    def test_source_cannot_escape_the_payload(self):
        self.payload['files'] = {'../outside.hlsl': '0' * 64}
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, 'escapes payload'):
            load(self.root)

    def test_private_dependency_is_rejected(self):
        self.payload['clean_texture'] = 'C:/private/source.png'
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, 'public game asset'):
            load(self.root)
