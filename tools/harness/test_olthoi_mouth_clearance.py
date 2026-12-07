"""Regression: authored room panels must leave the native tunnel aperture open."""
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT/'ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive'


def clip_across(points, boundary, positive):
    result = []
    for a, b in zip(points, points[1:]+points[:1]):
        da = (a[0]-boundary)*(1 if positive else -1)
        db = (b[0]-boundary)*(1 if positive else -1)
        if da >= -1e-8:
            result.append(a)
        if (da < 0) != (db < 0):
            t = da/(da-db)
            result.append(tuple(x+(y-x)*t for x, y in zip(a, b)))
    return result


@unittest.skipUnless((ROOT/'ue/SourceArt/Mattekar/Rendition/WorldArt').is_dir(),
                     'Code-only public export omits authored World Art payloads')
class OlthoiMouthClearanceTests(unittest.TestCase):
    def test_all_levels_clear_crown_and_shoulders(self):
        profile = [(-266.67, 210), (-230.29, 310), (-145, 375),
                   (145, 375), (230.29, 310), (266.67, 210)]
        checked = 0
        for group, across, pieces in [('MouthA', 0, ('WallSide2', 'WallSide3', 'Lower')),
                                      ('MouthB', 1, ('WallSide0', 'WallSide1', 'Lower'))]:
            for piece in pieces:
                path = SOURCE/'Meshes'/f'{group}_{piece}.json'
                with path.open('rb') as stream:
                    if stream.read(64).startswith(b'version https://git-lfs.github.com/spec/v1'):
                        self.skipTest('Authored mouth geometry is an unhydrated LFS pointer')
                levels = json.loads(path.read_text(encoding='ascii'))['levels']
                self.assertEqual(len(levels), 4)
                for level, data in enumerate(levels):
                    points = [(p[across], p[2]) for p in data['vertices']]
                    indices = data['triangles']
                    for i in range(0, len(indices), 3):
                        triangle = [points[index] for index in indices[i:i+3]]
                        minimum, maximum = min(p[0] for p in triangle), max(p[0] for p in triangle)
                        for (left, zleft), (right, zright) in zip(profile, profile[1:]):
                            if minimum > right or maximum < left:
                                continue
                            polygon = clip_across(triangle, left, True)
                            if not polygon:
                                continue
                            polygon = clip_across(polygon, right, False)
                            if not polygon:
                                continue
                            slope = (zright-zleft)/(right-left)
                            gap = min(z-(zleft+(x-left)*slope) for x, z in polygon)
                            self.assertGreaterEqual(gap, -1e-5, (group, piece, level, left))
                            checked += 1
        self.assertGreater(checked, 100)


if __name__ == '__main__':
    unittest.main()
