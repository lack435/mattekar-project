import math
from pathlib import Path
import re
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.biome import (
    hillside_outcrop_mesh_v1 as hillside_mesh,
    temperate_outcrop_v1 as temperate_outcrop,
    terrain_outcrops as fitting,
)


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

    def test_hillside_outcrop_members_are_finite_and_buried_at_perimeter(self):
        self.assertEqual(len(hillside_mesh.MEMBERS), 4)
        for spec in hillside_mesh.MEMBERS:
            verts, tris = hillside_mesh.build_member_mesh(spec.index)
            self.assertGreater(len(verts), 1000)
            self.assertGreater(len(tris), 1000)
            self.assertTrue(all(math.isfinite(c) for v in verts for c in v))
            nx, ny = spec.nx, spec.ny
            for ix in range(nx):
                self.assertEqual(verts[ix][2], hillside_mesh.SKIRT_DEPTH_CM)
                self.assertEqual(verts[(ny - 1) * nx + ix][2], hillside_mesh.SKIRT_DEPTH_CM)
            for iy in range(ny):
                self.assertEqual(verts[iy * nx][2], hillside_mesh.SKIRT_DEPTH_CM)
                self.assertEqual(verts[iy * nx + (nx - 1)][2], hillside_mesh.SKIRT_DEPTH_CM)

    def test_cpp_hillside_outcrop_profile_bounds_mirror_python_meshes(self):
        header = (
            Path(__file__).resolve().parents[2]
            / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcBiomeHillsideOutcropProfiles.h"
        ).read_text(encoding="ascii")
        for spec in hillside_mesh.MEMBERS:
            min_x, max_x, min_y, max_y = hillside_mesh.piece_bounds(spec.index)
            match = re.search(
                rf"Member{spec.index}\s*=\s*\{{\s*([-\d.]+)f,\s*([-\d.]+)f,\s*([-\d.]+)f,\s*([-\d.]+)f,",
                header,
            )
            self.assertIsNotNone(match, f"Member{spec.index} missing in C++ profile header")
            cpp_bounds = tuple(float(match.group(i)) for i in range(1, 5))
            for py_val, cpp_val in zip((min_x, max_x, min_y, max_y), cpp_bounds):
                self.assertAlmostEqual(py_val, cpp_val, places=2)

    def test_temperate_outcrop_terrain_types_exclude_desert_barren_snow_and_swamp(self):
        section = temperate_outcrop.recipe_section()
        self.assertEqual(set(section["grass_types"]), {1, 3})
        self.assertEqual(set(section["allowed_types"]), {1, 3, 9, 14, 21})
        for forbidden in (0, 2, 4, 6, 10, 11, 12, 13, 15, 23, 25, 26, 27):
            self.assertNotIn(forbidden, section["grass_types"])
            self.assertNotIn(forbidden, section["allowed_types"])


if __name__ == '__main__':
    unittest.main()
