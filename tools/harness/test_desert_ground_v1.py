"""Desert placement decisions on synthetic terrain and placement exports."""
from itertools import product
from pathlib import Path
import random
import struct
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.biome import desert_ground_v1 as ground
from tools.biome import desert_pavement_v1 as pavement


class PavementTests(unittest.TestCase):
    def setUp(self):
        self.control = SimpleNamespace(resolution=128)
        self.block = SimpleNamespace(word=0x7F62, heights_cm=[1000] * 81, flags=0)
        self.parent = SimpleNamespace(admits=lambda x, y: True)
        self.road = self.enterContext(patch.object(pavement.production, "_coverage_road_masked", return_value=False))
        self.bank = self.enterContext(patch.object(pavement.production, "_coverage_water_bank_masked", return_value=False))
        desert = SimpleNamespace(dominant=pavement.family.DESERT)
        self.biome = self.enterContext(patch.object(pavement.family, "classify", return_value=desert))

    def make(self):
        return pavement.pavement_rows(self.block, self.parent, 0, self.control, (),
                                       lambda x, y, radius: False, 92, range(100, 116))

    def support(self, mask=0, destinations=()):
        return pavement._supported(self.block, [(2, 9600, 9600, 0, 1.)], self.parent, mask,
                                   self.control, destinations)

    def test_sparse_replay(self):
        selected = 0
        for word in range(0x8000, 0x8030):
            self.block.word = word
            rows, _ = self.make()
            if not rows:
                continue
            selected += 1
            self.assertEqual(self.make()[0], rows)
            self.assertTrue(all(100 <= r[1] < 116 and r[4] == 1000 for r in rows))
            self.assertEqual(len({(r[2], r[3]) for r in rows}), len(rows))
            for i, (_, shape, x, y, _, yaw, _) in enumerate(rows):
                for other in rows[:i]:
                    if (x - other[2]) ** 2 + (y - other[3]) ** 2 <= 206 ** 2:
                        self.assertNotEqual((shape, yaw), (other[1], other[5]))
        self.assertTrue(0 < selected < 24)

    def test_masks(self):
        self.assertTrue(self.support())
        self.assertFalse(self.support(1 << (64 * 128 + 62)))
        self.assertFalse(self.support(0, ((10200, 10800),)))
        self.road.side_effect = lambda _, word, x, y: x == 62 and y == 65
        self.assertFalse(self.support())
        self.road.side_effect = None
        self.bank.return_value = True
        self.assertFalse(self.support())
        self.bank.return_value = False
        self.biome.return_value = SimpleNamespace(dominant=pavement.family.SNOW)
        self.assertFalse(self.support())

    def test_matching_palm_sheds_on_dry_level_sand(self):
        def shed(scale):
            return list(ground._fronds(self.block, self.parent, self.control, (),
                                      [(9510, 9120, "palm", scale)], ground._Reserved()))

        self.assertFalse(shed(0))  # Broad leaf palm.
        palms = [(2500 + i * 2200, 9120, "palm", .9) for i in range(6)]
        rows = list(ground._fronds(self.block, self.parent, self.control, (), palms, ground._Reserved()))
        self.assertEqual(rows, list(ground._fronds(self.block, self.parent, self.control, (),
                                                   palms[::-1], ground._Reserved())))
        shapes = ground._VARIANTS["dry-frond"]
        self.assertGreaterEqual(sum(r[1] in shapes[:3] for r in rows), 2)
        self.assertTrue(any(r[1] in shapes[3:] for r in rows))
        self.assertTrue(all(min((r[2]-x)**2 + (r[3]-y)**2 for x, y, *_ in palms) < 215**2 for r in rows))

        def falls():
            return list(ground._fronds(self.block, self.parent, self.control, (), palms, ground._Reserved()))

        self.road.return_value = True
        self.assertFalse(falls())
        self.road.return_value = False
        self.bank.return_value = True
        self.assertFalse(falls())
        self.bank.return_value = False
        self.block.heights_cm = [i * 500 for i in range(9) for _ in range(9)]
        self.assertFalse(falls())

    def test_two_groves_shed_even_with_one_blocked_trunk(self):
        cover = [(x, y, "palm", 1.) for x in (3200, 14600) for y in range(2000, 15000, 2400)]
        occupied = ground._Reserved()
        occupied.add(3200, 2000, 200)
        pieces = list(ground._fronds(self.block, self.parent, self.control, (), cover, occupied))
        self.assertEqual({x < 9000 for _, _, x, *_ in pieces}, {True, False})
        self.assertTrue(all((x-3200)**2 + (y-2000)**2 > 500**2 for _, _, x, y, *_ in pieces))

    def test_young_plants_and_road_verge(self):
        def sample(x):
            row = (ground._KIT, ground._VARIANTS["cushion"][1], x, 4200, 1000, 0, 4096)
            reserved = ground._Reserved()
            reserved.add(x, 4200, 80)
            return list(ground._plants(self.block, self.parent, self.control, 0, reserved, row))

        sites = [x for x in range(2300, 12000, 53) if sample(x)]
        self.assertTrue(0 < len(sites) < 120)
        self.assertTrue(any(r[6] < 3000 for x in sites for r in sample(x)))
        for x in sites:
            rows = sample(x)
            self.assertIn(len(rows), (2, 3, 4))
            self.assertGreater(rows[0][6], 3900)
            for i, row in enumerate(rows):
                for other in rows[:i]:
                    self.assertGreater((row[2]-other[2])**2 + (row[3]-other[3])**2, 140**2)
        self.road.return_value = True
        self.assertFalse(sample(sites[0]))

    def test_short_wood_clears_scenery_and_final_limb_sizes(self):
        def root(x):
            return (ground._KIT, ground._ROOT, x, 9600, 1000, 0, 4096)

        def replace(first, second, spacing, mask=0, size=255):
            seeds = [bytes((choice, 0, size, 0)) for choice in (first, second)]
            with patch.object(ground.contracts, "_domain_hash", side_effect=seeds), \
                    patch.object(pavement, "pavement_rows", return_value=([], 0)):
                rows, _ = ground.ground_rows(self.block, self.parent, mask, self.control, (), (),
                                             [root(9600), root(9600 + spacing)])
            return [(row[1], row[2]) for row in rows]

        limb = ground._VARIANTS["fallen-limb"][0]
        short = ground._VARIANTS["broken-branch"][0]
        # Both direct and fallback branches overlap the full-size limb.
        self.assertEqual(replace(255, 0, 180), [(limb, 9600)])
        self.assertEqual(replace(255, 255, 180), [(limb, 9600)])
        # At the smallest scale the radii are 108 and 67 cm. At 180 cm
        # the pair fits only if both footprints use their final scale.
        self.assertEqual(replace(255, 255, 174, size=0), [(limb, 9600)])
        self.assertEqual(replace(255, 255, 180, size=0), [(limb, 9600), (short, 9780)])
        mask = 1 << (64 * 128 + 64)
        self.assertEqual(replace(0, 0, 500, mask), [(short, 10100)])
        self.assertEqual(replace(255, 0, 500, mask), [(short, 10100)])

    def test_only_replace_chip_piles_inside_an_accepted_field(self):
        tile = (ground._KIT, ground._VARIANTS["pavement"][0], 9600, 9600, 1000, 0, 4096)
        inside = [(2, chip, 9702, 9702, 1000, 0, 4096) for chip in sorted(ground._CHIPS)]
        outside = (2, inside[0][1], 9800, 9600, 1000, 0, 4096)
        rows = inside + [outside]
        with patch.object(pavement, "pavement_rows", side_effect=[([], 1), ([tile], 1)]):
            args = (self.block, self.parent, 0, self.control, (), (), rows)
            self.assertEqual(ground.ground_rows(*args)[0], rows)
            self.assertEqual(ground.ground_rows(*args)[0], [outside, tile])

    def test_slope_and_break(self):
        heights = self.block.heights_cm
        heights[:] = [1000 + i * 82 for i in range(9) for _ in range(9)]
        self.assertTrue(self.support())
        heights[:] = [1000 + i * 218 for i in range(9) for _ in range(9)]
        self.assertFalse(self.support())
        heights[:] = [1000 + abs(i - 4) * 60 for i in range(9) for _ in range(9)]
        self.assertFalse(self.support())
        heights[:] = [1000 + abs(i - 4) * 119 for i in range(9) for _ in range(9)]
        self.assertTrue(pavement._in_drainage(self.block, 9600, 9600))

    def test_edge_alignment(self):
        examples = [(9, 10, (1, 0, 0, 0)), (6, 8, (1, 0, 0, 1)),
                    (11, 12, (1, 1, 0, 1)), (13, 13, (1, 0, 1, 0))]
        for bits in product((0, 1), repeat=4):
            if sum(bits) in (0, 4):
                continue
            mesh, turn = pavement._contour(bits, random.Random(6))
            mask = next(m for low, high, m in examples if low <= mesh <= high)
            self.assertEqual(bits, mask[-turn:] + mask[:-turn])

    def test_leave_space(self):
        def avoid(x, y, radius):
            return (x - 9600) ** 2 + (y - 9600) ** 2 < (radius + 92) ** 2

        for i in range(30):
            rows = pavement._spread(random.Random(i), 9600, 9600, avoid)
            self.assertFalse(any(avoid(x, y, 153) for _, x, y, *_ in rows))


class DesertGroundTests(unittest.TestCase):
    def test_palm_just_over_the_border_in_either_stream(self):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        empty = struct.pack("<4sII", b"ACPL", 2, 0)
        tree = (struct.pack("<4sIIHIQ", b"ACPL", 2, 1, 0x8060, 1, 26)
                + struct.pack("<II8f", 42, ground.PALMS[0], 10, 90, 0, 1, 0, 0, 0, 1))
        for stream in ground.PLACEMENT_FILES:
            for name in ground.PLACEMENT_FILES:
                (directory / name).write_bytes(tree if stream == name else empty)
            cover = ground.canopy_index(directory, {0x7F60}, required=True)
            self.assertEqual(cover[0x7F60], ((20200, 9000, "palm", 1.),))

    def test_litter_follows_cover_type(self):
        row = (4, ground._FROND, 19000, 9000, 120, 42, 4096)
        dry = [(19000, 9010, "dry", 0.)]
        leaves = dry + [(19400, 9000, "leaf", 0.)]
        self.assertIsNone(ground._litter(row, [(20201, 9000, "palm", 1.)]))
        self.assertEqual(ground._litter(row, dry)[1], ground._TWIGS)
        self.assertEqual(ground._litter(row, leaves)[1], ground._LEAVES)
        self.assertIsNone(ground._litter(row, leaves + [(20200, 9000, "palm", 1.)]))

    def test_clay_in_level_lows_only(self):
        block = SimpleNamespace(word=0x7F62, heights_cm=[0] * 81)
        clay = ground._VARIANTS["clay-pan"]

        def samples(heights):
            for x in range(2050, 12000, 103):
                row = (2, ground._STORY, x, 4100, 0, 25, 4096)
                placed = ground._replace(block, row, 0, heights, ground._Reserved())
                if placed:
                    yield placed[1]

        self.assertTrue(set(samples((0, 100))).intersection(clay))
        self.assertFalse(set(samples((0, 0))).intersection(clay))
        block.heights_cm = [i * 200 for i in range(9) for _ in range(9)]
        self.assertFalse(set(samples((0, 100))).intersection(clay))
