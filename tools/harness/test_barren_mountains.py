"""Mountain scatter must resolve water and roads at the individual root."""
import math
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
import zlib

import numpy as np

from tools.biome import barren_mountains as mountains
from tools.biome import barren_mountains_tier as tier


class LevelGround:
    def sample(self, east, north):
        return np.zeros_like(east)


class ShoreAndRoad:
    def weights(self, east, south, groups):
        # Neither boundary coincides with a three-metre bake texel.
        return np.array((east % 192 < 51.7, -south % 192 > 127.4))


class MountainScatterTest(unittest.TestCase):
    def test_grass_on_a_steep_face_becomes_low_cover(self):
        class SteepFace:
            def sample(self, east, north):
                return 1.6*east

        band = np.ones((mountains.SIDE + 2, mountains.SIDE + 2))
        def placements(terrain):
            rows = mountains.instances(ShoreAndRoad(), 0x2424, [band], terrain, 0)
            return list(mountains.INSTANCE.iter_unpack(rows))

        flat, steep = placements(LevelGround()), placements(SteepFace())
        self.assertEqual({row[0] for row in flat}, {0})
        self.assertEqual({row[0] for row in steep}, {5})
        self.assertEqual([row[1:3] for row in flat], [row[1:3] for row in steep])

    def test_roots_respect_finer_exclusions_than_the_cover_field(self):
        band = np.ones((mountains.SIDE + 2, mountains.SIDE + 2))
        rows = mountains.instances(ShoreAndRoad(), 0x2424, [band], LevelGround(), 0)
        roots = list(mountains.INSTANCE.iter_unpack(rows))
        self.assertTrue(roots)
        self.assertTrue(all(x >= 51.7 and y <= 127.4 for _, x, y, *_ in roots))

    def test_pack_instances_round_trips_and_clamps_runtime_bounds(self):
        raw = b"".join([
            mountains.INSTANCE.pack(4, 12.345, 187.654, 42.5, -0.75, 1.25, -1.2, 2.35, 0.91),
            mountains.INSTANCE.pack(8, 191.9999, 191.9999, 10.0, 0.0, 0.0, math.pi, 9.9999, 2.0),
        ])
        packed = mountains.pack_instances(raw)
        rows = list(mountains.PACKED_INSTANCE.iter_unpack(packed))
        self.assertEqual(len(rows), 2)

        kind, eq, nq, height, gxq, gyq, yawq, lenq, widq = rows[0]
        self.assertEqual(kind, 4)
        self.assertAlmostEqual(eq / 200.0, 12.345, delta=0.005)
        self.assertAlmostEqual(nq / 200.0, 187.654, delta=0.005)
        self.assertAlmostEqual(height, 42.5, places=4)
        self.assertAlmostEqual(gxq / 4096.0, -0.75, delta=0.001)
        self.assertAlmostEqual(gyq / 4096.0, 1.25, delta=0.001)
        self.assertAlmostEqual(yawq * (math.tau / 65536.0), (-1.2) % math.tau, delta=0.001)
        self.assertAlmostEqual(lenq / 4096.0, 2.35, delta=0.001)
        self.assertAlmostEqual(widq / 16384.0, 0.91, delta=0.001)

        _, eq2, nq2, _, _, _, _, lenq2, widq2 = rows[1]
        self.assertLess(eq2 / 200.0, 192.0)
        self.assertLess(nq2 / 200.0, 192.0)
        self.assertGreater(lenq2 / 4096.0, 0.0)
        self.assertLess(lenq2 / 4096.0, 10.0)
        self.assertLessEqual(widq2 / 16384.0, 2.0)

    def test_tier_current_requires_acm2_magic_and_valid_checksum(self):
        identity = b"x" * 32
        body = b"page-payload"
        checksum = zlib.crc32(body)
        with TemporaryDirectory() as tmp:
            target = Path(tmp) / "ridges.acbm"
            target.write_bytes(tier.HEADER.pack(b"ACM2", identity, checksum) + body)
            self.assertTrue(tier.current(target, identity))
            target.write_bytes(tier.HEADER.pack(b"ACM1", identity, checksum) + body)
            self.assertFalse(tier.current(target, identity))
            target.write_bytes(tier.HEADER.pack(b"ACM2", identity, checksum ^ 1) + body)
            self.assertFalse(tier.current(target, identity))

    def test_world_context_feathers_affinity_to_zero_at_blocked_page_border(self):
        class SyntheticTerrain:
            def __init__(self):
                self.rock = np.zeros((9, 9), dtype=np.uint16)

            def record(self, word):
                bx, by = divmod(word, 256)
                if 10 <= bx <= 13 and 10 <= by <= 13:
                    return (None, self.rock)
                return None

        class SyntheticWorld:
            def __init__(self):
                self.terrain = SyntheticTerrain()

        class SyntheticHeights:
            def __init__(self):
                grid = np.zeros((255 * 8 + 1, 255 * 8 + 1), dtype=np.float32)
                # Give the 10..13 block massif > 19 m relief so it seeds barren rock.
                xs = np.arange(10 * 8, 14 * 8 + 1)
                grid[10 * 8:14 * 8 + 1, 10 * 8:14 * 8 + 1] = (((xs // 2) % 2) * 30.0)[None, :]
                self.grid = grid

        blocked_word = (12 << 8) | 11
        channels, words = mountains.world_context(
            SyntheticWorld(), SyntheticHeights(), blocked_words={blocked_word})
        self.assertNotIn(blocked_word, words)
        adjacent_word = (11 << 8) | 11
        self.assertIn(adjacent_word, words)
        aff = channels[..., 3]
        # Shared east edge of 0x0B0B (x = 12*8) must be identically 0 so the
        # higher-priority ground page and MI_BarrenMountains meet at base terrain.
        self.assertEqual(float(aff[11 * 8:12 * 8 + 1, 12 * 8].max()), 0.0)
        # Deeper inside 0x0B0B away from the blocked border, affinity ramps up smoothly.
        self.assertGreater(float(aff[11 * 8 + 4, 11 * 8]), 0.5)

    def test_world_context_blends_directly_into_tundra_without_blocking_overlap_pages(self):
        class SyntheticTerrain:
            def __init__(self):
                self.rock = np.zeros((9, 9), dtype=np.uint16)
                self.snow = np.full((9, 9), 15 << 2, dtype=np.uint16)

            def record(self, word):
                bx, by = divmod(word, 256)
                # 4x4 broad snowfield (>600 vertices) at bx=14..17, by=10..13.
                if 14 <= bx <= 17 and 10 <= by <= 13:
                    return (None, self.snow)
                # Adjacent barren rock massif at bx=10..13, by=10..13.
                if 10 <= bx <= 13 and 10 <= by <= 13:
                    return (None, self.rock)
                return None

        class SyntheticWorld:
            def __init__(self):
                self.terrain = SyntheticTerrain()

        class SyntheticHeights:
            def __init__(self):
                grid = np.zeros((255 * 8 + 1, 255 * 8 + 1), dtype=np.float32)
                xs = np.arange(10 * 8, 18 * 8 + 1)
                grid[10 * 8:14 * 8 + 1, 10 * 8:18 * 8 + 1] = (((xs // 2) % 2) * 30.0)[None, :]
                self.grid = grid

        channels, words = mountains.world_context(SyntheticWorld(), SyntheticHeights())
        # Overlap page 0x0D0B borders the snowfield (carrying tundra_slate) and must still
        # be emitted so M_BarrenMountains composes Tundra and Barren Mountains seamlessly.
        overlap_word = (13 << 8) | 11
        self.assertIn(overlap_word, words)
        aff = channels[..., 3]
        # Deep inside the snowfield interior, Barren Mountains yields completely to Tundra.
        self.assertEqual(float(aff[11 * 8 + 4, 16 * 8]), 0.0)
        # Adjacent dry barren rock beyond strong Tundra slate keeps strong Barren Mountains affinity.
        self.assertGreater(float(aff[11 * 8 + 4, 12 * 8]), 0.5)
