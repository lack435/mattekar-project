"""The tide crosses page edges and only seeds stones on an eligible shore."""

import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile
import zlib

import numpy as np

from tools.biome import desert_coast as coast
from tools.biome import desert_coast_bluffs as bluff
from tools.biome import desert_coast_upper as upper
from tools.biome import desert_coast_edge as edge
from tools.biome import desert_coast_tier as tier


class ShoreFixture:
    def __init__(self, water=18):
        self.water = water
        self.terrain = self

    def record(self, word):
        east = (word >> 8) * 8 + np.arange(9)[None, :]
        north = (word & 255) * 8 + np.arange(9)[:, None]
        shore = 514 + (east - 512) * 0.09
        types = np.where(
            north <= shore, self.water, np.where(north > shore + 3, 13, 10)
        )
        return np.zeros((9, 9), np.uint8), (types << 2).astype(np.uint16)

    def weights(self, x, y, groups):
        west, north = x / 24, -y / 24
        rock = np.clip(north - (517 + (west - 512) * 0.09), 0, 1)
        fields = {0: np.zeros_like(rock), 13: rock, 10: 1 - rock}
        return np.stack(
            [
                sum((fields.get(k, 0) for k in row), start=np.zeros_like(x))
                for row in groups
            ]
            + [np.zeros_like(x)]
        )

    def sample(self, x, north):
        return np.maximum(0.0, north - 12380) * 0.18


class DesertCoastTests(unittest.TestCase):
    def test_streamed_page_preserves_both_placement_formats_and_flags_damage(self):
        pebble = coast.PEBBLE.pack(2, 17, 62, 100.0, 18, 256, 180, 150)
        bush = upper.CATCH.pack(5, 81, 73, 109.0, -30, 15, 12, 240, 231, 200)
        identity = bytes(range(32))
        with TemporaryDirectory() as scratch:
            archive = Path(scratch) / "section.zip"
            target = Path(scratch) / "shore.acds"
            with ZipFile(archive, "w") as source:
                source.writestr("4040/swash.png", b"shore field")
                source.writestr("4040/upper.png", b"dry sand field")
                source.writestr("4040/dune.png", b"dune field")
                source.writestr("4040/grass.z", zlib.compress(bytes(128*128)))
                source.writestr("4040/pebbles.bin", pebble)
                source.writestr("4040/catches.bin", bush)
            self.assertEqual(tier.pack(archive, [0x4040, 0x4140], target, identity), 1)
            self.assertTrue(tier.current(target, identity))
            self.assertFalse(tier.current(target, bytes(32)))
            with target.open("rb") as stream:
                stream.seek(tier.HEADER.size)
                word, swash, bluff, dry, dune, grass, pebbles, catches, size = tier.PAGE.unpack(
                    stream.read(tier.PAGE.size)
                )
                self.assertEqual((word, bluff, pebbles, catches), (0x4040, 0, 1, 1))
                self.assertEqual(stream.read(swash), b"shore field")
                self.assertEqual(stream.read(dry), b"dry sand field")
                self.assertEqual(stream.read(dune), b"dune field")
                self.assertEqual(zlib.decompress(stream.read(grass)), bytes(128*128))
                self.assertEqual(zlib.decompress(stream.read(size)), pebble + bush)
                self.assertFalse(stream.read())
            with target.open("r+b") as stream:
                stream.seek(-1, 2)
                stream.truncate()
            self.assertFalse(tier.current(target, identity))

    def test_dune_contacts_join_across_pages_and_clear_grass(self):
        class Dune(ShoreFixture):
            def weights(self, x, y, groups):
                sand = np.clip((y + 12384) / 12 + .5, 0, 1)
                weights = {1: 1 - sand, 10: sand}
                return np.stack([
                    sum((weights.get(k, 0) for k in row), start=np.zeros_like(x))
                    for row in groups
                ] + [np.zeros_like(x)])

        world = Dune()
        contacts = [(12480, -12348)]
        def build(word, footprint=0):
            return edge.build(world, world, word, contacts, footprint, None, None)
        left, trim, catches = build(0x4040)
        right, _, _ = build(0x4140)
        np.testing.assert_array_equal(np.asarray(left)[:, -4:], np.asarray(right)[:, :4])
        # The streamer's local north axis increases in the opposite direction to image rows.
        field = np.asarray(left)[2:-2, 2:-2] / 255.
        mask = np.frombuffer(zlib.decompress(trim), np.uint8).reshape(128, 128)
        self.assertTrue(np.any(mask == 255))
        valid = (field[:, :, 3] >= .66).reshape(128,2,128,2).any(axis=(1,3))
        self.assertFalse(np.any((mask[::-1] > 0) & ~valid))
        self.assertIn(16, {row[0] for row in upper.CATCH.iter_unpack(catches)})
        self.assertFalse(build(0x4040, (1 << 16384)-1)[2])
        self.assertEqual(edge.build(world, world, 0x4040, [], 0, None, None), (None, b"", b""))

    def test_neighbouring_pages_share_swash_and_bluff_gutters(self):
        world = ShoreFixture()
        west, east = 0x4040, 0x4140
        a, b = (coast.shore_fields(world, word)[0] for word in (west, east))
        g = 2 * coast.GUTTER
        self.assertTrue((a[:, -g:, 3] > 0.5).any())
        np.testing.assert_allclose(a[:, -g:], b[:, :g], atol=1e-9)
        a, b = (
            np.asarray(
                bluff.build(world, world, word, bluff.beach_contacts(world, word))
            )
            for word in (west, east)
        )
        self.assertGreater(a[:, -g:, 0].max(), 150)
        np.testing.assert_array_equal(a[:, -g:], b[:, :g])

    def test_stony_sand_thins_the_strand_and_footprints_exclude_it(self):
        world, word = ShoreFixture(), 0x4040
        fields = coast.shore_fields(world, word)
        rgba, shore, sand, stony, x, y = fields
        clear = coast.strand(fields, world, word, 0)
        gravel = coast.strand((rgba, shore, stony, sand, x, y), world, word, 0)
        self.assertGreater(len(gravel), 0)
        self.assertLess(len(gravel), len(clear) * 0.22)
        self.assertEqual(coast.strand(fields, world, word, (1 << 16384) - 1), b"")

    def test_upper_beach_crosses_page_edges_and_respects_footprints(self):
        world = ShoreFixture()
        pages = []
        for word in (0x4040, 0x4140):
            contacts = bluff.beach_contacts(world, word)
            field, catches = upper.build(world, world, word, contacts, 0)
            self.assertTrue(catches)
            self.assertFalse(
                upper.build(world, world, word, contacts, (1 << 16384) - 1)[1]
            )
            pages.append(np.asarray(field))
        self.assertGreater(pages[0][:, -4:, 3].max(), 150)
        np.testing.assert_array_equal(pages[0][:, -4:], pages[1][:, :4])
        self.assertEqual(upper.build(world, world, 0x4048, [], 0), (None, b""))

    def test_freshwater_and_far_inland_rock_emit_neither_layer(self):
        for world, word in [(ShoreFixture(17), 0x4040), (ShoreFixture(), 0x4048)]:
            with self.subTest(word=word):
                contacts = bluff.beach_contacts(world, word)
                self.assertIsNone(coast.shore_fields(world, word, contacts))
                self.assertIsNone(bluff.build(world, world, word, contacts))

    def test_discover_words_finds_sand_sea_contacts_and_respects_blocked(self):
        class MiniWorld:
            def __init__(self):
                self.sea = np.full((9, 9), 18 << 2, dtype=np.uint16)
                self.sand = np.full((9, 9), 10 << 2, dtype=np.uint16)
                self.contact = self.sand.copy()
                self.contact[0:3, :] = 18 << 2

            def record(self, word):
                bx, by = divmod(word, 256)
                if (bx, by) == (20, 20):
                    return np.zeros((9, 9), np.uint8), self.contact
                if (bx, by) == (20, 19):
                    return np.zeros((9, 9), np.uint8), self.sea
                if 18 <= bx <= 22 and 18 <= by <= 22:
                    return np.zeros((9, 9), np.uint8), self.sand
                return None

        world = MiniWorld()
        blocked = {(21 << 8) | 20}
        words = bluff.discover_words(world, blocked_words=blocked)
        self.assertIn((20 << 8) | 20, words)
        # Adjacent block within 196 m of the sand-sea contact is included.
        self.assertIn((20 << 8) | 21, words)
        # Outer +-2 blocks beyond 196 m of every contact are excluded.
        self.assertNotIn((22 << 8) | 20, words)
        self.assertNotIn((20 << 8) | 22, words)
        # Pure-sea and blocked higher-priority landblocks are excluded.
        self.assertNotIn((20 << 8) | 19, words)
        self.assertNotIn((21 << 8) | 20, words)

    def test_border_clearance_feathers_to_zero_at_blocked_neighbour_edge(self):
        world = ShoreFixture()
        word = 0x4040
        blocked = {0x4140}
        contacts = bluff.beach_contacts(world, word)
        unblocked = coast.shore_fields(world, word, contacts)[0]
        feathered = coast.shore_fields(world, word, contacts, blocked)[0]
        # Shared east edge and gutter must reach zero before the blocked neighbour.
        self.assertGreater(float(unblocked[:, -4:, 3].max()), 0.5)
        self.assertEqual(float(feathered[:, -4:, 3].max()), 0.0)
        # Interior away from the blocked neighbour preserves full swash coverage.
        self.assertGreater(float(feathered[:, :128, 3].max()), 0.5)
