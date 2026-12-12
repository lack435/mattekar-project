"""Chunk reuse in the world tier bakes (issue #7822): a rebake copies exactly the chunks whose
inputs did not change, and they are the bytes a fresh bake writes."""

import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

from tools.biome import compact_coverage_v1 as compact
from tools.biome import family_dressing_v1 as dressing
from tools.biome import production_v1 as production
from tools.biome import tier_chunks_v1 as tier_chunks
from tools.harness import slow_tests
from tools.harness.test_biome_family_dressing_v1 import DESERT, TEMPERATE, write_actc
from tools.rendition import biome_coverage_tier_v1 as coverage_tier
from tools.rendition import biome_family_dressing_tier_v1 as dressing_tier

SIDE = 3
WORDS = [(x << 8) | y for x in range(2 * SIDE) for y in range(2 * SIDE)]
ORIGINS = (0x0000, 0x0003, 0x0300, 0x0303)


def _block(word, lift=0):
    heights = tuple(((word * 37 + index * 11) % 90) * 10 + lift for index in range(81))
    return production.SourceBlock(word, 0, (0,) * 81, heights, 0, 0, 0, 0, bytes(32))


def _inputs(directory: Path, blocks: dict, uniform: dict):
    control_path = directory / "terrain_control.bin"
    write_actc(control_path, uniform)
    masks = {word: 0 for word in WORDS}
    return types.SimpleNamespace(
        source=production.SourceDocument(bytes(32), bytes(32), bytes(32), 1, dict(blocks), ()),
        scenery=types.SimpleNamespace(
            fine_masks={side: masks for side in {compact.GRID_SIDE, dressing.LATTICE_SIDE,
                                                 dressing.SCENERY_MASK_SIDE}},
            failed_words=frozenset(), report_sha256=bytes(32)),
        control=production.read_terrain_control(control_path), control_path=control_path,
        building_cells=set(), care_destinations={}, fields_bytes=b"",
    )


def _producers():
    return (
        tier_chunks.Producer("coverage", coverage_tier, "biome_compact_coverage.acbc",
                             compact._worker_init, compact._build_region, compact.region_tasks,
                             compact.chunk_recipe),
        tier_chunks.Producer("dressing", dressing_tier, "biome_family_dressing.acbk",
                             dressing._worker_init, dressing._build_region, dressing.region_tasks,
                             dressing.chunk_recipe),
    )


def _bake(producer, inputs, directory: Path, earlier=None):
    """(chunk bytes by name, keys, reused names); `earlier` is a bake to reuse from."""
    def reuse(name, key, destination):
        if earlier is None or earlier[1].get(name) != key:
            return False
        destination.write_bytes(earlier[0][name])
        return True

    _reports, keys, reused = tier_chunks.write_chunks(
        producer, inputs, directory, chunk_side=SIDE, pool_size=4, workers=4, reuse=reuse)
    return {name: (directory / name).read_bytes() for name in keys}, keys, reused


class TierChunkReuseTests(unittest.TestCase):
    @slow_tests.slow
    def test_rebake_rebuilds_only_the_chunks_whose_inputs_changed(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        # The fixture world is the 6x6 corner: four chunks stand in for the tier's 225.
        for tier in (coverage_tier, dressing_tier):
            self.enterContext(mock.patch.object(tier, "world_chunk_origins", lambda side: ORIGINS))
        blocks = {word: _block(word) for word in WORDS}
        uniform = {(x << 8) | y: TEMPERATE for x in range(2 * SIDE + 1) for y in range(2 * SIDE + 1)}
        # Blocks 0x0101 and 0x0104 and their neighbours lie inside chunks 0x0000 and 0x0003.
        lifted = {**blocks, 0x0101: _block(0x0101, lift=500)}
        desert = {**uniform, 0x0104: DESERT}
        cases = (("source block", lifted, uniform, {"0000"}),
                 ("terrain control", blocks, desert, {"0003"}))
        for producer in _producers():
            first = _bake(producer, _inputs(root, blocks, uniform), root / producer.label / "first")
            self.assertEqual(first[2], [])
            unchanged = _bake(producer, _inputs(root, blocks, uniform), root / producer.label / "same", first)
            self.assertEqual(sorted(unchanged[2]), sorted(first[0]))
            for label, changed_blocks, changed_uniform, rebuilt in cases:
                with self.subTest(producer=producer.label, change=label):
                    fresh = _bake(producer, _inputs(root, changed_blocks, changed_uniform),
                                  root / producer.label / label / "fresh")
                    rebake = _bake(producer, _inputs(root, changed_blocks, changed_uniform),
                                   root / producer.label / label / "rebake", first)
                    names = {producer.tier.chunk_file_name(int(origin, 16), SIDE) for origin in rebuilt}
                    self.assertEqual(set(first[0]) - set(rebake[2]), names)
                    self.assertEqual(rebake[0], fresh[0])
                    self.assertTrue(any(first[0][name] != fresh[0][name] for name in names))

    @slow_tests.slow
    def test_block_builds_read_terrain_control_only_within_the_key_reach(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        uniform = {(x << 8) | y: TEMPERATE if (x + y) % 3 else DESERT
                   for x in range(2 * SIDE + 1) for y in range(2 * SIDE + 1)}
        inputs = _inputs(root, {word: _block(word) for word in WORDS}, uniform)
        for producer in _producers():
            producer.worker_init(str(inputs.control_path))
            module = compact if producer.label == "coverage" else dressing
            control = module._WORKER_CONTROL
            tasks, _failed = producer.region_tasks(inputs, [0x0202])
            read = set()
            decode = control.decode
            with mock.patch.object(control, "decode", lambda word: read.add(word) or decode(word)):
                module._build_block(tasks[0])
            with self.subTest(producer=producer.label):
                self.assertTrue(read)
                self.assertLessEqual(read, set(tier_chunks.reach([0x0202], tier_chunks.CONTROL_REACH)))


if __name__ == "__main__":
    unittest.main()
