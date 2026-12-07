"""Regression checks for the barn partitions' visible obstacle silhouettes."""
import json
from pathlib import Path
import unittest
from tools.harness.optional_inputs import requires_authored_art

ROOT = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/Rendition/Holtburg/TownRemaster/Props'


@requires_authored_art
class BarnStallTests(unittest.TestCase):
    def test_uprights_and_board_tops_follow_the_collision_envelope(self):
        for name, along, post, extent in (('short_rail', 0, -105, 130), ('long_rail', 1, 45, 190)):
            with self.subTest(name=name):
                mesh = json.loads((ROOT / (name + '.json')).read_text())['mesh']
                vertices = mesh['vertices']
                upper = [p for p in vertices if p[2] > -39]
                self.assertTrue(upper)
                # Bounds alone missed the old post being on the wrong end.
                self.assertAlmostEqual(min(p[along] for p in upper), post - 25, places=3)
                self.assertAlmostEqual(max(p[along] for p in upper), post + 25, places=3)
                self.assertAlmostEqual(min(p[along] for p in vertices), -extent, places=3)
                self.assertAlmostEqual(max(p[along] for p in vertices), extent, places=3)
                boards = [p for p in vertices if abs(p[along] - post) > 25.01]
                self.assertAlmostEqual(max(p[2] for p in boards), -40, places=3)
                self.assertAlmostEqual(min(p[2] for p in boards), -140, places=3)
                self.assertLessEqual(max(abs(p[1 - along]) for p in boards), 10.001)

    def test_upright_oak_has_vertical_grain_without_atlas_wrap(self):
        for name in ('short_rail', 'long_rail'):
            mesh = json.loads((ROOT / (name + '.json')).read_text())['mesh']
            checked = 0
            for i in range(0, len(mesh['triangles']), 3):
                indices = mesh['triangles'][i:i + 3]
                points = [mesh['vertices'][j] for j in indices]
                uv = [mesh['uvs'][j] for j in indices]
                if any(u > 8 for u, v in uv) or max(p[2] for p in points) - min(p[2] for p in points) < 60:
                    continue
                # On upright faces V measures height; U remains inside one board.
                checked += 1
                for j in (1, 2):
                    self.assertAlmostEqual((uv[j][1] - uv[0][1]) * 182,
                                           points[j][2] - points[0][2], places=3)
                self.assertTrue(all(.01 < u * 3 < .99 for u, v in uv))
            self.assertGreater(checked, 20)

    def test_adjacent_boards_sample_different_lengths_of_the_oak(self):
        for name, along, post in (('short_rail', 0, -105), ('long_rail', 1, 45)):
            mesh = json.loads((ROOT / (name + '.json')).read_text())['mesh']
            phases = set()
            for i in range(0, len(mesh['triangles']), 3):
                indices = mesh['triangles'][i:i + 3]
                points = [mesh['vertices'][j] for j in indices]
                if max(p[2] for p in points) - min(p[2] for p in points) < 60:
                    continue
                if any(abs(p[along] - post) < 25.01 for p in points):
                    continue
                p = points[0]
                u, v = mesh['uvs'][indices[0]]
                if u < 8:phases.add(round((v * .65 - p[2] / 280) % 1, 4))
            # Different board bottoms should sample across the full grain tile,
            # rather than advancing by a small equal offset along the partition.
            self.assertGreater(len(phases), 8)
            ordered = sorted(phases)
            gaps = [b - a for a, b in zip(ordered, ordered[1:] + [ordered[0] + 1])]
            self.assertGreater(1 - max(gaps), .65)


if __name__ == '__main__':
    unittest.main()
