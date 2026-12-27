import math
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.biome import terrain_outcrops as fitting, holtburg_outcrops as holtburg


class TerrainOutcropTests(unittest.TestCase):
    def test_triangle_height_and_normal(self):
        word = 0xB9F1
        heights = [1000+x*600+y*1200 for x in range(9) for y in range(9)]
        blocks = {word: SimpleNamespace(word=word, heights_cm=heights)}
        for split in (False, True):
            for x, y in ((300, 900), (1200, 600), (1900, 2100)):
                with patch('tools.biome.production_v1._terrain_split', return_value=split):
                    height, nz = fitting.terrain_sample(blocks, 0xB9*19200+x, -(0xF1*19200+y))
                self.assertAlmostEqual(height, 1000+x*.25+y*.5)
                self.assertAlmostEqual(nz, 1/math.sqrt(1+.25**2+.5**2))
        with self.assertRaisesRegex(ValueError, 'missing'):
            fitting.terrain_sample({}, 3550412, -4648429)

    def test_fit_follows_different_slopes_and_headings(self):
        bounds = (-100, 100, -80, 80, -8, 30)
        # Different regions and downhill directions exercise the reusable fitter.
        for word, dx, dy in ((0x211D, 600, 1200), (0xA9B4, -900, 300), (0x26F0, 0, -1200)):
            heights = [20000+x*dx+y*dy for x in range(9) for y in range(9)]
            blocks = {word: SimpleNamespace(word=word, heights_cm=heights)}
            center = ((word >> 8)*19200+7200, -((word & 255)*19200+7200))
            for yaw in (0, 27, -110):
                target, gap = fitting.fit_vertex(blocks, (0, 0, 30), bounds, center, 1, yaw, 0)
                height, normal = fitting.terrain_sample(blocks, *target[:2])
                self.assertAlmostEqual((target[2]-height)*normal, gap)
                self.assertGreater(gap, 20)
                for point in ((-100, 0, 30), (100, 0, 30), (0, -80, 30), (0, 80, 30), (0, 0, -8)):
                    target, gap = fitting.fit_vertex(blocks, point, bounds, center, 1, yaw, 0)
                    height, _ = fitting.terrain_sample(blocks, *target[:2])
                    self.assertLess(target[2], height)

    def test_seams_break_the_face_and_relief_stays_bounded(self):
        bounds = (-100, 100, -100, 100, -8, 30)
        _, center = fitting.buried_relief((0, 0, 30), bounds, 0)
        for x in (-32, 43):
            _, seam = fitting.buried_relief((x, 0, 30), bounds, 0)
            self.assertLess(seam, center*.15)
        for x in range(-100, 101, 10):
            for y in range(-100, 101, 10):
                _, gap = fitting.buried_relief((x, y, 30), bounds, 0)
                self.assertGreaterEqual(gap, -12)
                self.assertLessEqual(gap, 47.4)

    def test_missing_neighbor_and_protected_interior_are_rejected(self):
        word, neighbor = 0x211D, 0x221D
        x, y = 0x22*19200-20, -(0x1D*19200+600)
        with patch('tools.biome.production_v1._temperate_control_sample', return_value=(14, 14, 0, 0)):
            self.assertFalse(fitting.footprint_admitted(None, {word: 0}, x, y, 85))
            self.assertTrue(fitting.footprint_admitted(None, {word: 0, neighbor: 0}, x, y, 85))
            # The rectangle contains an obstacle even though its four corners are clear.
            x, y = 0x21*19200+600, -(0x1D*19200+600)
            mask = 1 << (4*128+4)
            corners = [(x+dx, y+dy, 0) for dx in (-200, 200) for dy in (-200, 200)]
            self.assertFalse(fitting.check_envelope(None, {word: mask}, corners))
            self.assertTrue(fitting.check_envelope(None, {word: 0}, corners))
        for control in ((14, 14, 0, 6), (16, 16, 0, 0)):
            with patch('tools.biome.production_v1._temperate_control_sample', return_value=control):
                self.assertFalse(fitting.footprint_admitted(None, {word: 0}, x, y, 85))

    def test_promoted_samples_are_stable_and_finite(self):
        points, bounds = holtburg.source_points()
        self.assertEqual(points, sorted(set(points)))
        self.assertGreater(len(points), 1000)
        self.assertTrue(all(math.isfinite(v) for point in points for v in point))
        self.assertTrue(all(bounds[i] < bounds[i+1] for i in (0, 2, 4)))

    def test_positive_production_rows_and_whole_formation_rejection(self):
        from tools.biome import contracts_v1 as c
        word = holtburg.WORD
        block = SimpleNamespace(word=word, flags=0, raw_water_mask=0, heights_cm=[8000+x*300-y*600
                                for x in range(9) for y in range(9)])
        source = SimpleNamespace(blocks={word: block})
        cells = {(word, x, y): SimpleNamespace(zone_id=bytes([1])*32, profile='profile/temperate', exclusion_bits=0)
                 for x in range(8) for y in range(8)}
        names = ['profile/temperate', 'species/short-grass', holtburg.SPECIES[0]]
        keys = {name: index for index, name in enumerate(names)}
        with patch('tools.biome.production_v1._temperate_control_sample', return_value=(14, 14, 0, 0)):
            rows = holtburg.build_rows(source, cells, None, 0, keys)
            self.assertGreater(len(rows), 1)
            self.assertEqual(sum(names[row[10]] == holtburg.SPECIES[0] for row in rows), 1)
            for row in rows:
                self.assertTrue(c.town_scope_valid(row[23], row[2], names[row[10]].encode('ascii')))
                self.assertTrue(row[27] & c.PLACEMENT_FLAG_FINE_TOWN_CLEARANCE)
            self.assertEqual(holtburg.build_rows(source, cells, None, (1 << 16384)-1, keys), [])
            block.raw_water_mask = 1 << (3*8+2)
            self.assertEqual(holtburg.build_rows(source, cells, None, 0, keys), [])


if __name__ == '__main__':
    unittest.main()
