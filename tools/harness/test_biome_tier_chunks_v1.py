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


def _bake(producer, inputs, directory: Path, earlier=None, blocks=None):
    """(chunk bytes by name, keys, reused names); `earlier` is a bake to reuse from."""
    def reuse(name, key, destination):
        if earlier is None or earlier[1].get(name) != key:
            return False
        destination.write_bytes(earlier[0][name])
        return True

    _reports, keys, reused = tier_chunks.write_chunks(
        producer, inputs, directory, chunk_side=SIDE, pool_size=4, workers=4, reuse=reuse, blocks=blocks)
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
    def test_a_rebuilt_chunk_takes_its_unchanged_blocks_from_the_earlier_set(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        for tier in (coverage_tier, dressing_tier):
            self.enterContext(mock.patch.object(tier, "world_chunk_origins", lambda side: ORIGINS))
        blocks = {word: _block(word) for word in WORDS}
        uniform = {(x << 8) | y: TEMPERATE for x in range(2 * SIDE + 1) for y in range(2 * SIDE + 1)}
        # The world's corner: one block of chunk 0x0000 changes, and what reads it is at most 2x2.
        changed = ({**blocks, 0x0000: _block(0x0000, lift=500)}, {**uniform, 0x0500: DESERT})
        for producer, module in zip(_producers(), (compact, dressing)):
            with self.subTest(producer=producer.label):
                def bake(name, world, previous=None):
                    earlier = tier_chunks.EarlierBlocks(producer.tier, module.stored_rows, previous)
                    directory = root / producer.label / name
                    built = _bake(producer, _inputs(root, *world), directory / producer.tier.DIRECTORY_NAME,
                                  blocks=earlier)
                    earlier.write(directory)
                    return built[0], earlier.reused, directory

                first, reused, previous = bake("first", (blocks, uniform))
                self.assertEqual(reused, 0)
                same, reused, _ = bake("same", (blocks, uniform), previous)
                self.assertEqual((same, reused), (first, len(WORDS)))
                fresh, _, _ = bake("fresh", changed)
                self.assertNotEqual(fresh, first)
                rebuilt, reused, _ = bake("rebuilt", changed, previous)
                self.assertEqual(rebuilt, fresh)
                self.assertGreaterEqual(reused, len(WORDS) - 10)
                self.assertLess(reused, len(WORDS))
                # A damaged block, a chunk cut short and a missing one are built again.
                paths = [previous / producer.tier.DIRECTORY_NAME / name for name in sorted(first)]
                damaged = bytearray(paths[1].read_bytes())
                damaged[-1] ^= 0xFF
                paths[1].write_bytes(damaged)
                paths[2].write_bytes(paths[2].read_bytes()[:100])
                paths[3].unlink()
                rebuilt, fewer, _ = bake("damaged", changed, previous)
                self.assertEqual(rebuilt, fresh)
                # Four of the short chunk's nine were rebuilt anyway, for their terrain control.
                self.assertEqual(fewer, reused - 1 - (SIDE * SIDE - 4) - SIDE * SIDE)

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



class CoverageRecipeTests(unittest.TestCase):
    """A dressing recipe change that cannot reach the coverage keeps its chunks (#10011)."""

    def test_only_the_dressing_rules_coverage_reads_move_its_recipe(self):
        inputs = types.SimpleNamespace(fields_bytes=b"")
        coverage, dressed = compact.chunk_recipe(inputs), dressing.chunk_recipe(inputs)
        with mock.patch.object(dressing.temperate_outcrop, "recipe_section", lambda: {"changed": True}):
            self.assertNotEqual(dressing.chunk_recipe(inputs), dressed)
            self.assertEqual(compact.chunk_recipe(inputs), coverage)
        for module, name, value in (
                (dressing.compositions, "FOREST_ACCENT_MIN_MUSHROOMS", 99),
                (compact, "SETTLEMENT_CLEAR_OUTER_CM", 1),
                (production, "SCENERY_PRODUCER_REVISION", "changed")):
            with self.subTest(changed=name), mock.patch.object(module, name, value):
                self.assertNotEqual(compact.chunk_recipe(inputs), coverage)


class PoolGrowthTests(unittest.TestCase):
    """A bake that starts while other work holds the memory does not stay on a small pool."""

    def _bake(self, free_gib, *, workers=None):
        """(the pool size each chunk was built with, the size of every pool started);
        `free_gib` is the free memory at each reading, the last one repeating."""
        import io
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        readings = list(free_gib)
        sizes, pools = [], []
        block_pool = compact.block_pool

        def start_pool(inputs, size, initializer):
            pools.append(size)
            return block_pool(inputs, size, initializer)

        def available():
            return (readings.pop(0) if len(readings) > 1 else readings[0]) << 30

        def build_region(inputs, output, *, origin_word, pool, **_options):
            sizes.append(pool[1])
            output.mkdir(parents=True, exist_ok=True)
            (output / "chunk.acbc").write_bytes(origin_word.to_bytes(2, "big"))
            return {"accepted_placements": 0, "raw_bytes": 2}

        producer = tier_chunks.Producer(
            "coverage", coverage_tier, "chunk.acbc", lambda *args: None, build_region,
            lambda inputs, targets: ([targets[0]], frozenset()), lambda inputs: b"recipe")
        inputs = types.SimpleNamespace(source=types.SimpleNamespace(blocks={}), control_path=root / "c",
                                       control=types.SimpleNamespace(data=b"", entries={}), fields_bytes=b"")
        with mock.patch.object(coverage_tier, "world_chunk_origins", lambda side: ORIGINS), \
                mock.patch.object(compact.os, "cpu_count", lambda: 9), \
                mock.patch.object(compact, "available_memory_bytes", available), \
                mock.patch.object(compact, "block_pool", start_pool), \
                mock.patch("sys.stdout", new_callable=io.StringIO):
            reports, _keys, _reused = tier_chunks.write_chunks(
                producer, inputs, root / "tier", chunk_side=SIDE,
                pool_size=workers or compact.default_worker_count(), workers=workers)
        self.assertEqual(len(reports), len(ORIGINS))
        return sorted(sizes), pools

    def test_the_pool_grows_once_memory_is_free(self):
        # Readings: the first size, one before each of the first two chunks, then plenty.
        self.assertEqual(self._bake([2, 2, 2, 64]), ([1, 1, 8, 8], [1, 8]))

    def test_a_pool_keeps_its_size_without_room_for_twice_the_workers(self):
        self.assertEqual(self._bake([2]), ([1] * 4, [1]))
        # Workers that have not taken their memory yet leave it looking free.
        self.assertEqual(self._bake([8]), ([4] * 4, [4]))
        self.assertEqual(self._bake([64], workers=2), ([2] * 4, [2]))


class ResumableTierTests(unittest.TestCase):
    """A Base tier bake killed part way (W680: an agent's one-hour tool limit at chunk 158/225)
    keeps its finished chunks: the rerun builds only the rest."""

    def test_a_killed_tier_bake_resumes_from_its_journalled_chunks(self):
        import io
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(mock.patch.object(coverage_tier, "world_chunk_origins", lambda side: ORIGINS))
        self.enterContext(mock.patch("sys.stdout", new_callable=io.StringIO))
        inputs = types.SimpleNamespace(source=types.SimpleNamespace(blocks={}), control_path=root / "c",
                                       control=types.SimpleNamespace(data=b"", entries={}), fields_bytes=b"")
        built, killed_at = [], []

        def build_region(inputs, output, *, origin_word, **_options):
            if origin_word in killed_at:
                raise KeyboardInterrupt  # the process is stopped mid-bake
            built.append(origin_word)
            output.mkdir(parents=True, exist_ok=True)
            (output / "chunk.acbc").write_bytes(origin_word.to_bytes(2, "big"))
            return {}

        producer = tier_chunks.Producer(
            "coverage", coverage_tier, "chunk.acbc", lambda *args: None, build_region,
            lambda inputs, targets: ([targets[0]], frozenset()), lambda inputs: b"recipe")

        def write_tier(inputs, directory, *, reuse, placed):
            tier_chunks.write_chunks(producer, inputs, directory, chunk_side=SIDE, pool_size=1,
                                     workers=1, reuse=reuse, placed=placed)
            (directory / coverage_tier.VERSION_MARKER_NAME).write_text("marker")
            return {}

        directory = root / "Rendition" / coverage_tier.DIRECTORY_NAME
        journal = root / "Rendition" / f".{coverage_tier.DIRECTORY_NAME}.chunk-journal.txt"
        killed_at.append(ORIGINS[-1])
        with self.assertRaises(KeyboardInterrupt):
            tier_chunks.resumable_tier(write_tier, inputs, coverage_tier, directory)
        finished = set(built)
        self.assertTrue(finished)
        self.assertTrue(journal.is_file())
        self.assertFalse((directory / coverage_tier.VERSION_MARKER_NAME).exists())
        killed_at.clear()
        built.clear()
        tier_chunks.resumable_tier(write_tier, inputs, coverage_tier, directory)
        self.assertEqual(set(built), set(ORIGINS) - finished)
        self.assertTrue((directory / coverage_tier.VERSION_MARKER_NAME).is_file())
        self.assertFalse(journal.exists())  # a finished tier needs no journal
        # A complete bake run again (a recipe bump) builds every chunk: nothing is journalled.
        built.clear()
        tier_chunks.resumable_tier(write_tier, inputs, coverage_tier, directory)
        self.assertEqual(sorted(built), sorted(ORIGINS))


class ChunkStoreTests(unittest.TestCase):
    """The shared chunk store (issue #7956): the writer publishes what it builds, any other
    machine fetches those chunks instead of building them, and a damaged, foreign or unreachable
    store only costs a build."""

    def setUp(self):
        import io
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(mock.patch.object(coverage_tier, "world_chunk_origins", lambda side: ORIGINS))
        self.enterContext(mock.patch("sys.stdout", new_callable=io.StringIO))
        self.inputs = types.SimpleNamespace(source=types.SimpleNamespace(blocks={}), control_path=self.root / "c",
                                            control=types.SimpleNamespace(data=b"", entries={}), fields_bytes=b"")
        self.built = []
        self.recipe = b"recipe"

        def build_region(inputs, output, *, origin_word, **_options):
            self.built.append(origin_word)
            output.mkdir(parents=True, exist_ok=True)
            (output / "chunk.acbc").write_bytes(self.recipe + origin_word.to_bytes(2, "big"))
            return {}

        producer = tier_chunks.Producer(
            "coverage", coverage_tier, "chunk.acbc", lambda *args: None, build_region,
            lambda inputs, targets: ([targets[0]], frozenset()), lambda inputs: self.recipe)

        def write_tier(inputs, directory, *, reuse, placed):
            tier_chunks.write_chunks(producer, inputs, directory, chunk_side=SIDE, pool_size=1,
                                     workers=1, reuse=reuse, placed=placed)
            (directory / coverage_tier.VERSION_MARKER_NAME).write_text("marker")
            return {}
        self.write_tier = write_tier

    def bake(self, machine: str, store: Path, *, writer: bool = False) -> dict[str, bytes]:
        """Bake the tier on `machine` against `store`; its chunk files by name."""
        import os
        directory = self.root / machine / "Rendition" / coverage_tier.DIRECTORY_NAME
        self.built.clear()
        with mock.patch.dict(os.environ, {"MATTEKAR_TIER_CACHE": str(store),
                                          "MATTEKAR_TIER_CACHE_WRITE": "1" if writer else ""}):
            tier_chunks.resumable_tier(self.write_tier, self.inputs, coverage_tier, directory)
        return {path.name: path.read_bytes() for path in directory.iterdir()
                if path.name != coverage_tier.VERSION_MARKER_NAME}

    def test_a_reader_fetches_the_writers_chunks_and_builds_none(self):
        store = self.root / "TierCache"
        # A reader before any writer: it builds everything and publishes nothing.
        self.assertEqual(len(self.bake("early", store)), len(ORIGINS))
        self.assertFalse(store.exists())
        written = self.bake("builder", store, writer=True)
        self.assertEqual(sorted(self.built), sorted(ORIGINS))
        fetched = self.bake("laptop", store)
        self.assertEqual(self.built, [])
        self.assertEqual(fetched, written)
        # A recipe change has new keys: everything is built again.
        self.recipe = b"recipe 2"
        self.assertNotEqual(self.bake("laptop", store), written)
        self.assertEqual(sorted(self.built), sorted(ORIGINS))

    def test_a_damaged_chunk_or_an_unreachable_store_is_built(self):
        store = self.root / "TierCache"
        written = self.bake("builder", store, writer=True)
        chunks = sorted(path for path in store.rglob("*.acbc"))
        self.assertEqual(len(chunks), len(ORIGINS))
        chunks[0].write_bytes(b"damaged")
        Path(f"{chunks[1]}.sha256").write_bytes(b"\xff\xfe not a digest")
        self.assertEqual(self.bake("laptop", store), written)
        self.assertEqual(len(self.built), 2)
        # The writer's next bake repairs both entries, so readers fetch everything again.
        self.bake("builder again", store, writer=True)
        self.bake("desktop", store)
        self.assertEqual(self.built, [])
        # A store root that is a file stands in for an unreachable share; a writer still bakes.
        unreachable = self.root / "offline"
        unreachable.write_text("not a directory")
        self.assertEqual(self.bake("other", unreachable, writer=True), written)
        self.assertEqual(sorted(self.built), sorted(ORIGINS))


if __name__ == "__main__":
    unittest.main()
