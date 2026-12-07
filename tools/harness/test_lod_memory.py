"""The LOD audit's memory section (tools/lod/memory.py) over layouts written the way the editor dump writes them."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'ue' / 'Tools'))
from tools.lod import audit, memory  # noqa: E402

TREE = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner/tree/StaticMeshes/tree.tree'
HUT = '/Game/Mattekar/Rendition/WorldArt/Sho/Hut/SM_exterior.SM_exterior'


def level(vertices, triangles, *, uv_channels=1, full=False, high=False):
    return dict(vertices=vertices, triangles=triangles, sections=1, uv_channels=uv_channels,
                full_precision_uvs=full, high_precision_tangents=high)


class MemoryModelTests(unittest.TestCase):
    def test_streams_follow_the_vertex_layout(self):
        standard = memory.level_bytes(level(1000, 500), vertex_colors=True)
        self.assertEqual(standard, dict(position=12000, tangent=8000, uv=4000, color=4000, index=3000))
        wide = memory.level_bytes(level(70000, 100, uv_channels=3, full=True, high=True), vertex_colors=False)
        self.assertEqual(wide, dict(position=840000, tangent=1120000, uv=1680000, color=0, index=1200))

    def test_weak_levels_and_flags(self):
        mesh = dict(path=HUT, vertex_colors=True, tangent_reason='', levels=[
            level(1000, 1000), level(800, 700), level(700, 600), level(200, 100)])
        summary = memory.mesh_summary(mesh)
        # LOD1 keeps 70% of LOD0 and LOD2 86% of LOD1; LOD3 reduces enough.
        self.assertEqual([(weak['level'], round(weak['share'], 2)) for weak in summary['weak']], [(1, .7), (2, .86)])
        self.assertFalse(summary['high_precision_tangents'])
        self.assertEqual(summary['total'], sum(sum(memory.level_bytes(lod, True).values()) for lod in mesh['levels']))

    def test_each_level_has_its_own_color_stream(self):
        # UE keeps a color buffer per LOD; a reduced level can lose it.
        mesh = dict(path=HUT, vertex_colors=True, levels=[dict(level(1000, 500), vertex_colors=True),
                                                          dict(level(400, 200), vertex_colors=False)])
        self.assertEqual(memory.mesh_summary(mesh)['color'], 4 * 1000)
        # An older dump has only the mesh's flag, which then covers every level.
        older = dict(path=HUT, vertex_colors=True, levels=[level(1000, 500), level(400, 200)])
        self.assertEqual(memory.mesh_summary(older)['color'], 4 * 1400)

    def test_a_dump_without_layouts_has_no_memory_section(self):
        self.assertIsNone(memory.mesh_summary(dict(path=HUT, levels=[dict(triangles=10, sections=1)])))
        self.assertEqual(memory.section(dict(meshes=[dict(path=HUT, levels=[dict(triangles=10)])]), audit.group_of, 10), [])


class MemoryReportTests(unittest.TestCase):
    def test_the_report_lists_weak_levels_and_unexplained_tangents(self):
        with tempfile.TemporaryDirectory() as directory:
            dump = Path(directory)
            meshes = [
                dict(path=TREE, lods=1, radius_cm=500.0, screen_sizes=[1.0], vertex_colors=True, tangent_reason='',
                     levels=[level(100000, 60000, uv_channels=3, full=True, high=True)], materials=[]),
                dict(path=HUT, lods=1, radius_cm=900.0, screen_sizes=[1.0], vertex_colors=True,
                     tangent_reason='glossy lacquer bands at 8 bits',
                     levels=[level(50000, 40000, high=True)], materials=[])]
            (dump / 'manifest.json').write_text(json.dumps(dict(root='/Game/Mattekar', meshes=meshes)))
            self.assertEqual(audit.main([str(dump), '--memory-only']), 0)
            alone = (dump / 'memory.md').read_text()
            self.assertFalse((dump / 'report.json').exists())  # nothing was measured
            self.assertEqual(audit.main([str(dump), '--workers', '1']), 0)
            report = (dump / 'report.md').read_text()
        self.assertEqual(alone[alone.index('## Memory'):], report[report.index('## Memory'):report.index('## Memory') + len(alone[alone.index('## Memory'):])])
        memory_part = report[report.index('## Memory'):]
        unexplained = memory_part[memory_part.index('### High-precision tangents without a reason'):]
        self.assertIn('TemperateCorner/tree/StaticMeshes/tree', unexplained)
        self.assertNotIn('Sho/Hut', unexplained)
        largest = memory_part[memory_part.index('### Largest meshes'):].splitlines()
        self.assertIn('tree', largest[4])
        self.assertIn('HP tangents (glossy lacquer bands at 8 bits)', report)


if __name__ == '__main__':
    unittest.main()
