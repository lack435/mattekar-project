"""World-art Base records keep their identity when an authored mesh is re-exported (ADR 0028)."""
import hashlib
import json
import tempfile
import unittest
from pathlib import Path

from tools.world_art import temperate_tree_catalog as trees
from tools.world_art import volcanic_deadwood_catalog as deadwood
from tools.world_art import volcanic_pillar_catalog as pillars


def _identities(records, bundles):
    return {record.core_id() for record in records} | {bundle.core_id() for bundle in bundles}


def _write_payload(root, name, payload):
    (root / name).write_bytes(payload)
    return {'relative_path': 'exports/test/' + name, 'sha256': hashlib.sha256(payload).hexdigest()}


def _write_mesh_source(root, assets, revision):
    """A minimal accepted source for the volcanic producers; `revision` changes every payload byte."""
    for asset in assets:
        payload = f'{asset} revision {revision}'.encode('ascii')
        provenance = {
            'asset_id': asset, 'status': 'integrated', 'provenance': 'ProjectAuthored',
            'spdx_license': 'MIT', 'authors': ['test'],
            'integration': {'generated_collision': 'None'},
            'promotion': _write_payload(root, asset + '.mesh.json', payload),
            'export': _write_payload(root, asset + '.glb', payload),
            'preview_import': _write_payload(root, asset + '.fbx', payload),
            'textures': {'basecolor': _write_payload(root, asset + '-basecolor.png', payload)},
        }
        (root / (asset + '.provenance.json')).write_text(json.dumps(provenance))


class WorldArtBaseIdentityTests(unittest.TestCase):
    def test_reexported_volcanic_meshes_keep_their_base_identity(self):
        for producer, prefix in ((pillars, 'volcanic-glass-'), (deadwood, 'volcanic-')):
            with self.subTest(producer=producer.__name__), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                assets = [prefix + size for size in producer.SETUPS]
                _write_mesh_source(root, assets, 1)
                before = _identities(*producer.build_specs(root))
                _write_mesh_source(root, assets, 2)
                self.assertEqual(_identities(*producer.build_specs(root)), before)

    def test_reexported_tree_keeps_its_base_identity(self):
        def specs(root, revision):
            glb = f'tree revision {revision}'.encode('ascii')
            (root / 'tree.glb').write_bytes(glb)
            (root / 'tree.provenance.json').write_text(json.dumps({
                'provenance': 'ProjectAuthored', 'spdx_license': 'MIT',
                'export': {'sha256': hashlib.sha256(glb).hexdigest()}}))
            return trees._tree_specs(root, 'tree', '/Game/Test/tree.tree', 0x02000246,
                                     'mattekar-tree-v1', 1)

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            before = _identities(*specs(root, 1))
            self.assertEqual(_identities(*specs(root, 2)), before)

    def test_distinct_meshes_keep_distinct_identities(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            _write_mesh_source(root, ['volcanic-glass-' + size for size in pillars.SETUPS], 1)
            records, bundles = pillars.build_specs(root)
            self.assertEqual(len(_identities(records, bundles)), len(records) + len(bundles))


if __name__ == '__main__':
    unittest.main()
