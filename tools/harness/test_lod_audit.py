"""The LOD audit (tools/lod/audit.py) over a small dump written the way the editor writes one."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'ue' / 'Tools'))
from tools.lod import audit  # noqa: E402
import dungeon_lod_budget  # noqa: E402
from tools.harness.test_lod_metrics import clump  # noqa: E402

DUNGEON_MESH = '/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/SM_Test.SM_Test'
FERN = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner/SM_Fern.SM_Fern'


def write_chain(path, levels):
    with open(path, 'wb') as handle:
        for level in levels:
            handle.write(struct.pack('<I', len(level)))
            handle.write(np.asarray(level, dtype='<f4').tobytes())


def write_attrs(path, uvs, normals):
    with open(path, 'wb') as handle:
        for uv, normal in zip(uvs, normals):
            count = len(uv) if uv is not None else len(normal)
            flags = (1 if uv is not None else 0) | (2 if normal is not None else 0)
            handle.write(struct.pack('<IB', count, flags))
            if uv is not None:
                handle.write(np.asarray(uv, dtype='<f4').tobytes())
            if normal is not None:
                handle.write(np.asarray(normal, dtype='<f4').tobytes())


class AuditTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.dump = Path(self.directory.name)
        # A gently thinned level: the pixel budget alone puts its swap a few metres out.
        chain = [clump([0.0, 30.0, 60.0], 10.0), clump([0.0, 30.0, 60.0], 9.0)]
        write_chain(self.dump / '0.bin', chain)
        write_chain(self.dump / '1.bin', chain)
        material = dict(path='/Game/M', dithered=True, blend_mode='BLEND_MASKED')
        meshes = [
            dict(path=FERN, lods=2, radius_cm=60.0, screen_sizes=[1.0, .5], triangles_file='0.bin',
                 materials=[material]),
            dict(path=DUNGEON_MESH, lods=2, radius_cm=60.0, screen_sizes=[1.0, .5], triangles_file='1.bin',
                 materials=[dict(material, dithered=False)]),
            dict(path='/Game/Mattekar/Rendition/Holtburg/SM_Single.SM_Single', lods=1, radius_cm=40.0,
                 screen_sizes=[1.0], materials=[]),
            dict(path='/Game/Mattekar/Rendition/Holtburg/SM_Broken', error='cannot read LOD1')]
        (self.dump / 'manifest.json').write_text(json.dumps(dict(root='/Game/Mattekar', meshes=meshes)))

    def tearDown(self):
        self.directory.cleanup()

    def test_the_report_ranks_every_measured_swap(self):
        self.assertEqual(audit.main([str(self.dump), '--workers', '1']), 0)
        results = json.loads((self.dump / 'report.json').read_text())['results']
        self.assertEqual(set(results), {FERN, DUNGEON_MESH})
        report = (self.dump / 'report.md').read_text()
        self.assertIn('/Game/Mattekar/Rendition/WorldArt/TemperateCorner/SM_Fern', report)
        self.assertIn('2 with LODs measured, 1 single-level, 1 errors', report)
        self.assertIn('SM_Broken: cannot read LOD1', report)

    def test_render_only_rewrites_the_summary_from_the_saved_results(self):
        audit.main([str(self.dump), '--workers', '1'])
        saved = json.loads((self.dump / 'report.json').read_text())
        swap = saved['results'][FERN]['swaps'][0]
        swap['silhouette_now'].update(changed_px=987654.0, near=True)
        (self.dump / 'report.json').write_text(json.dumps(saved))
        audit.main([str(self.dump), '--render-only'])
        report = (self.dump / 'report.md').read_text()
        # Nothing was measured again, and the folder row marks its rough worst count too.
        folder = next(line for line in report.splitlines() if line.startswith('| Rendition/WorldArt/TemperateCorner |'))
        self.assertIn('| ~987654 |', folder)

    def test_dungeon_kits_keep_their_floors(self):
        audit.main([str(self.dump), '--workers', '1'])
        results = json.loads((self.dump / 'report.json').read_text())['results']
        floor = dungeon_lod_budget.MIN_SWAP_CM[0] / 100
        self.assertGreaterEqual(results[DUNGEON_MESH]['swaps'][0]['budget_distance_m'], floor)
        self.assertLess(results[FERN]['swaps'][0]['budget_distance_m'], floor)

    def test_attrs_file_reports_uv_px_and_normal_deg(self):
        manifest = json.loads((self.dump / 'manifest.json').read_text())
        quad = np.array([[(0.0, 0.0, 0.0), (100.0, 0.0, 0.0), (100.0, 100.0, 0.0)],
                         [(0.0, 0.0, 0.0), (100.0, 100.0, 0.0), (0.0, 100.0, 0.0)]], dtype=np.float64)
        write_chain(self.dump / '0.bin', [quad, quad])
        uv0 = np.array([[(0.0, 0.0), (2.0, 0.0), (2.0, 1.0)],
                        [(0.0, 0.0), (2.0, 1.0), (0.0, 1.0)]], dtype=np.float64)
        uv1 = np.array([[(0.0, 0.0), (1.0, 0.0), (1.0, 1.0)],
                        [(0.0, 0.0), (1.0, 1.0), (0.0, 1.0)]], dtype=np.float64)
        n0 = np.broadcast_to(np.array([0.0, 0.0, 1.0]), (2, 3, 3)).copy()
        n1 = np.broadcast_to(np.array([0.0, 0.5, 0.8660254]), (2, 3, 3)).copy()
        write_attrs(self.dump / '0.attrs.bin', [uv0, uv1], [n0, n1])
        manifest['meshes'][0]['attrs_file'] = '0.attrs.bin'
        (self.dump / 'manifest.json').write_text(json.dumps(manifest))
        self.assertEqual(audit.main([str(self.dump), '--workers', '1']), 0)
        swap = json.loads((self.dump / 'report.json').read_text())['results'][FERN]['swaps'][0]
        self.assertGreater(swap['uv_px'], 10.0)
        self.assertAlmostEqual(swap['normal_deg'], 30.0, delta=.2)
        self.assertAlmostEqual(swap['bad_surface_pct'], 0.0, delta=.1)
        report = (self.dump / 'report.md').read_text()
        self.assertIn('## Worst UV swaps', report)
        self.assertIn('## Worst bad-surface swaps', report)


if __name__ == '__main__':
    unittest.main()
