"""ACBW v2 round trips, malformed inputs, conservative wear admission and the world producer."""

import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zlib
from contextlib import contextmanager, ExitStack
from types import SimpleNamespace

from tools.biome import town_index_v1 as town_index
from tools.biome import town_wear as producer, town_wear_v2 as c
from tools.biome import town_wear_geometry as g
from tools.biome import town_paths as paths
from tools.biome.contracts_v1 import MaskClass
from tools.harness.biome_production_fixtures import BiomeProductionFixtures
from tools.harness.test_town_paths import flat_block, make_grid
from tools.rendition import biome_town_wear_tier_v1 as tier

WORLD = tuple(hashlib.sha256(key.encode()).digest() for key in c.WORLD_INPUTS)
WORD = 0xA9B4
SPARSE_STREAM_SHA256 = '048f9303afb9b130422db84d0c3fd91418552db36d3626cf1d95f05f8e4d9794'
RAMP_STREAM_SHA256 = 'ea1b9db5119290c58e1d12797efb2ea5bb3271c6fd8a71c8d6bccc423bac18b1'


def encoded():
    pixels = bytes([128]) * c.PIXELS
    return c.encode({WORD: c.Block(0, pixels), WORD + 1: c.Block(2)}, WORLD, road_threshold_q8=producer.ROAD_THRESHOLD_Q8)


def source_block(word, building_mask=0):
    return producer.production.SourceBlock(word, 0, (0,) * 81, (0,) * 81, 0, 0, 0, building_mask, bytes(32))


def repair_hash(blob):
    """Reach structural validation after deliberately changing a payload/directory."""
    offset = c.HEADER.size + len(c.WORLD_INPUTS) * 32
    blob[offset:offset + 32] = hashlib.sha256(blob[offset + 32:]).digest()
    return bytes(blob)


class CodecTests(unittest.TestCase):
    def test_round_trip_identities_status_sampling_and_deterministic_order(self):
        data = encoded()
        result = c.parse(data, expected_world_hashes=WORLD)
        self.assertEqual(set(result.blocks), {WORD, WORD + 1})
        self.assertEqual(result.blocks[WORD + 1], c.Block(2))
        self.assertAlmostEqual(result.sample(WORD, 1200, 1200), 128 / 255)
        self.assertEqual(result.sample(WORD + 1, 1200, 1200), 0)
        self.assertEqual(result.sample(WORD + 2, 1200, 1200), 0)
        self.assertEqual(result.sample(WORD, -1, 1200), 0)
        self.assertEqual(c.encode(dict(reversed(list(result.blocks.items()))), WORLD, road_threshold_q8=producer.ROAD_THRESHOLD_Q8), data)
        with self.assertRaisesRegex(ValueError, 'stale'):
            c.parse(data, expected_world_hashes=tuple(reversed(WORLD)))
        with self.assertRaisesRegex(ValueError, 'expected scope'):
            c.parse(data, expected_words=(WORD,))

    def test_payload_stream_inflates_exactly_and_never_uses_the_host_deflate(self):
        ramp = bytes(range(256)) * 256
        sparse = bytearray(c.PIXELS)
        sparse[1000:1300] = bytes([7]) * 300
        sparse[4000:4006] = bytes([1, 2, 2, 2, 2, 3])
        samples = (bytes(1), bytes([9, 9]), bytes([9]) * 3, bytes([9]) * 4, bytes([5]) * 259,
                   bytes([5]) * 262, bytes(c.PIXELS), bytes([255]) * c.PIXELS, ramp, bytes(sparse),
                   bytes(hashlib.sha256(bytes([i])).digest()[0] >> 5 for i in range(256)) * 256)
        for raw in samples:
            with self.subTest(length=len(raw), head=raw[:4]):
                self.assertEqual(zlib.decompress(c.deflate(raw)), raw)
        # The ACBW hash is a content identity, so its bytes must not follow the zlib the
        # interpreter links (#1693). Encoding without the host compressor is the invariant.
        with patch.object(zlib, 'compress', side_effect=AssertionError('host deflate used')), \
                patch.object(zlib, 'compressobj', side_effect=AssertionError('host deflate used')):
            data = c.encode({WORD: c.Block(0, bytes(sparse)), WORD + 1: c.Block(2)}, WORLD,
                            road_threshold_q8=producer.ROAD_THRESHOLD_Q8)
        self.assertEqual(c.parse(data).blocks[WORD].pixels, bytes(sparse))
        # Pinned: identical on every interpreter; a change here is an ACBW producer revision.
        self.assertEqual(hashlib.sha256(c.deflate(bytes(sparse))).hexdigest(), SPARSE_STREAM_SHA256)
        self.assertEqual(hashlib.sha256(c.deflate(ramp)).hexdigest(), RAMP_STREAM_SHA256)

    def test_quantization_clamps_and_rounds_half_up_without_accepting_nan(self):
        values = [-1, 0, .5 / 255, 1.5 / 255, 1, 2] + [0] * (c.PIXELS - 6)
        self.assertEqual(c.quantize(values)[:6], bytes([0, 0, 1, 2, 255, 255]))
        values[0] = float('nan')
        with self.assertRaises(ValueError):
            c.quantize(values)

    def test_rejects_header_and_corruption(self):
        data = encoded()
        for changed in (data[:12], b'NOPE' + data[4:], data[:4] + struct.pack('<I', 1) + data[8:],
                        data[:-1], data[:-1] + bytes([data[-1] ^ 1])):
            with self.subTest(length=len(changed)), self.assertRaises(ValueError):
                c.parse(changed)

    def test_rejects_spans_statuses_duplicate_words_and_zlib_overrun(self):
        data = encoded()
        directory = c.HEADER.size + len(c.WORLD_INPUTS) * 32 + 32
        original = c.ENTRY.unpack_from(data, directory)
        changes = [
            (WORD, 1, 0, original[3], c.PIXELS, 0),
            (WORD, 1, 0, original[3], c.PIXELS, original[5] + 1),
            (WORD, 1, 4, original[3], c.PIXELS, original[5]),
            (WORD, 2, 0, 0, 0, 0),
            (WORD, 0, 0, 1, 0, 0),
            (WORD, 1, 0, original[3], c.PIXELS - 1, original[5]),
            (0xA9FF, 1, 0, original[3], c.PIXELS, original[5]),
        ]
        for entry in changes:
            blob = bytearray(data)
            c.ENTRY.pack_into(blob, directory, *entry)
            with self.subTest(entry=entry), self.assertRaises(ValueError):
                c.parse(repair_hash(blob))
        for raw in (bytes(c.PIXELS - 1), bytes(c.PIXELS + 1)):
            payload = zlib.compress(raw)
            blob = bytearray(data[:original[5]] + payload)
            c.ENTRY.pack_into(blob, directory, WORD, 1, 0, len(payload), c.PIXELS, original[5])
            with self.assertRaisesRegex(ValueError, 'inflated'):
                c.parse(repair_hash(blob))
        blob = bytearray(data)
        struct.pack_into('<H', blob, directory + c.ENTRY.size, WORD)
        with self.assertRaises(ValueError):
            c.parse(repair_hash(blob))
        with self.assertRaisesRegex(ValueError, 'trailing'):
            c.parse(repair_hash(bytearray(data + b'!')))
        with self.assertRaises(ValueError):
            c.encode({WORD: c.Block(2, bytes([1]) * c.PIXELS)}, WORLD, road_threshold_q8=producer.ROAD_THRESHOLD_Q8)


class GeometryTests(unittest.TestCase):
    def test_floor_clipping_detects_a_thin_wedge_between_sample_points(self):
        # A 1 cm strip through a texel would be missed by sparse subsampling.
        triangles = [(0, 0, .36, 0, .36, .75), (0, 0, .36, .75, 0, .75),
                     (.37, 0, .75, 0, .75, .75), (.37, 0, .75, .75, .37, .75)]
        self.assertFalse(g.floor_coverage(triangles)[0])
        self.assertTrue(g.floor_coverage([(0, 0, .75, 0, .75, .75), (0, 0, .75, .75, 0, .75)])[0])
        self.assertEqual(g.clip_square([(0, 0), (75, 0), (0, 75)], 100, 100), [])

    def test_steep_triangle_contact_counts_and_flat_block_remains_admitted(self):
        self.assertTrue(g.intersects_square([(75, 0), (150, 0), (75, 75)], 0, 0))
        self.assertFalse(g.intersects_square([(76, 0), (150, 0), (76, 75)], 0, 0))
        self.assertFalse(any(g.steep_mask(flat_block())))
        block = flat_block()
        block.heights_cm = tuple(6600 + x * 3000 for x in range(9) for _ in range(9))
        self.assertTrue(all(g.steep_mask(block)))

    def test_admission_refines_semantics_but_keeps_physical_exclusions(self):
        coarse = [0] * 64
        coarse[0] = 1 << MaskClass.SEMANTIC
        coarse[1] = 1 << MaskClass.ROAD
        coarse[2] = 1 << MaskClass.STATIC
        coarse[3] = (1 << MaskClass.SEMANTIC) | (1 << 31)  # Unknown exclusions stay closed.
        static = 1 << (64 * 128 + 64)
        with patch('tools.biome.production_v1._temperate_control_sample',
                   side_effect=lambda control, word, x, y: (x, y)), patch(
                'tools.biome.production_v1._temperate_terrain_type_coverage',
                side_effect=lambda sample, terrain: int(sample == (50, 50))), patch(
                'tools.biome.production_v1._coverage_water_bank_masked',
                side_effect=lambda control, word, x, y: x == 80 and y == 80), patch(
                'tools.biome.holtburg_grass_study.road_coverage',
                side_effect=lambda control, x, y, word: 1 if x >= 15000 else 0):
            clearance, mask = g.admission_masks(flat_block(), None, static, None, coarse,
                                               road_threshold_q8=producer.ROAD_THRESHOLD_Q8)
        self.assertEqual(clearance[100 * 256 + 220], 1)  # Roads remain routable.
        self.assertEqual(clearance[128 * 256 + 128], 0)  # Physical exclusions do not.
        for x, y in ((112, 16), (100, 100), (160, 160), (201, 100), (255, 100)):
            self.assertEqual(mask[y * 256 + x], 0)
        # Coarse destinations do not imply a physical surface exclusion.
        for x, y in ((10, 10), (48, 16), (80, 16), (110, 110)):
            self.assertEqual(mask[y * 256 + x], 1)
        # A static steers routing only: the wear may run under it.
        self.assertEqual(mask[128 * 256 + 128], 1)
        # The wear meets the road: the last texel before road coverage is admitted.
        self.assertEqual([mask[100 * 256 + x] for x in (198, 199, 200)], [1, 0, 0])
        artifact = c.parse(c.encode({WORD: c.Block(0, bytes(v * 255 for v in mask))}, WORLD, road_threshold_q8=producer.ROAD_THRESHOLD_Q8))
        # No block-edge gutter: a trail runs on into the next block.
        self.assertEqual(mask[100 * 256], 1)
        self.assertGreater(artifact.sample(WORD, 0, 7500), 0)
        self.assertGreater(artifact.sample(WORD, 8250, 8250), .9)

    def test_floors_and_statics_steer_routing_but_do_not_stop_the_wear(self):
        # Two 1.5 m post nodes with two free nodes (3 m) between them, as at Shoushi's courtyard
        # gates, and a building floor (terrain cut away) from texel x=130 on.
        posts = (1 << (64 * 128 + 60)) | (1 << (64 * 128 + 63))
        floor = bytearray([1]) * c.PIXELS
        for y in range(256):
            for x in range(130, 160):
                floor[y * 256 + x] = 0
        with patch('tools.biome.production_v1._temperate_control_sample',
                   side_effect=lambda control, word, x, y: (x, y)), patch(
                'tools.biome.production_v1._temperate_terrain_type_coverage',
                side_effect=lambda sample, terrain: 0), patch(
                'tools.biome.production_v1._coverage_water_bank_masked',
                side_effect=lambda control, word, x, y: False), patch(
                'tools.biome.holtburg_grass_study.road_coverage',
                side_effect=lambda control, x, y, word: 0), patch.object(
                g, 'floor_coverage', return_value=floor):
            clearance, mask = g.admission_masks(flat_block(), None, posts, [()], [0] * 64,
                                                road_threshold_q8=producer.ROAD_THRESHOLD_Q8)
        row = 128 * 256
        self.assertTrue(all(mask[row + x] for x in range(118, 140)))
        self.assertEqual(clearance[row + 121], 0)  # The post and the floor stay out of routing.
        self.assertEqual(clearance[row + 135], 0)

    def test_grid_cannot_route_diagonally_between_blocked_corners(self):
        grid = make_grid(static_nodes=(1, 128))
        self.assertEqual(list(grid.neighbours(0)), [])
        single = make_grid(static_nodes=(1,))
        self.assertEqual([node for node, _ in single.neighbours(0)], [128])


class ProducerTests(unittest.TestCase):
    def test_producer_applies_admission_to_destination_splats_before_quantization(self):
        grid = make_grid(road_columns=(100,))
        allowed = bytearray(c.PIXELS)
        allowed[40 * 256 + 40] = 1
        instances = [{'kind': 'well', 'name': 'well', 'cell': 0, 'pos_m': [30, 30, 66], 'link_child': False}]
        with patch.object(paths, 'Grid', return_value=grid), patch.object(producer, 'admission_masks',
                return_value=(bytearray([1]) * c.PIXELS, allowed)):
            block, report, *_ = producer.produce_block([], instances, flat_block(), object(), 0, None, [0] * 64)
        self.assertEqual(block.status, 0)
        self.assertGreater(block.pixels[40 * 256 + 40], 128)
        self.assertEqual(sum(v > 0 for v in block.pixels), 1)
        self.assertGreater(report['candidate_wear_texels'], 1)

    def test_a_block_without_a_terrain_cut_is_full_terrain(self):
        # datpipe writes no ACTX entry where no building floor meets the terrain (huts, tents).
        hut = {'ordinal': 0, 'model': '0x0100221E', 'portals': []}
        with patch.object(paths, 'Grid', return_value=make_grid()), patch.object(
                producer, 'admission_masks', return_value=(bytearray([1]) * c.PIXELS, bytearray([1]) * c.PIXELS)):
            block, report, *_ = producer.produce_block([hut], [], flat_block(), object(), 0, None, [0] * 64)
        self.assertEqual((block.status, report['status']), (0, 0))

    def test_a_trail_leaves_its_block_for_a_road_in_the_next_one(self):
        # The town block has no road; its east neighbour has one 30 m in. A well near the east
        # edge is routed across the block edge and its wear spills into the neighbour.
        east, north = WORD + 0x100, WORD + 1
        grids = {east: EAST_ROAD}

        class RingGrid(REAL_GRID):
            def __new__(cls, *args, **kwargs):
                if not args:
                    return super().__new__(cls)
                return _copy_grid(grids.get(args[0].word, FLAT))

        instances = [{'kind': 'well', 'name': 'well', 'cell': 0, 'pos_m': [185, 96, 66], 'link_child': False}]
        neighbours = {(1, 0): (flat_block(east), 0, None, [0] * 64),
                      (0, 1): (flat_block(north), 0, None, [0] * 64)}
        with patch.object(paths, 'Grid', RingGrid), patch.object(
                producer, 'admission_masks', return_value=(bytearray([1]) * c.PIXELS, bytearray([1]) * c.PIXELS)), \
                patch.object(producer, '_block_has_road', side_effect=lambda control, word: word == east):
            block, report, preview, spill = producer.produce_block(
                [], instances, flat_block(), object(), 0, None, [0] * 64, neighbours=neighbours)
        self.assertEqual((block.status, report['gaps']), (0, []))
        grid, routes, *_ = preview
        entry = routes[0]['nodes'][-1]
        self.assertGreaterEqual(entry % grid.side, 2 * paths.SIDE)  # the road is in the east block
        self.assertIn(east, spill)
        self.assertNotIn(north, spill)                               # no trail went north
        self.assertGreater(block.pixels[128 * c.SIDE + 250], 0)     # the trail leaves the town block

    def test_missing_evidence_emits_distinct_zero_statuses(self):
        base = ([], [], flat_block(), object(), 0, None, [0] * 64)
        result, *_ = producer.produce_block(*base, footprint_failed=True)
        self.assertEqual(result, c.Block(2))
        missing = list(base)
        missing[6] = None
        block, report, *_ = producer.produce_block(*missing)
        self.assertEqual(block, c.Block(4))
        self.assertIn('exclusion evidence', report['error'])
        missing = list(base)
        missing[0] = None
        self.assertEqual(producer.produce_block(*missing)[0], c.Block(3))
        missing = list(base)
        missing[3] = None
        block, report, *_ = producer.produce_block(*missing)
        self.assertEqual(block, c.Block(4))
        self.assertIn('terrain-control', report['error'])


FLAT = make_grid()
EAST_ROAD = make_grid(road_columns=(20,))
REAL_GRID = paths.Grid


def _copy_grid(template):
    grid = object.__new__(REAL_GRID)
    grid.__dict__.update({key: list(value) if isinstance(value, list) else value
                          for key, value in template.__dict__.items()})
    return grid


class FlatGrid(REAL_GRID):
    """Every block a flat, open routing grid (a fresh copy of FLAT); `stitch` stays the real one."""

    def __new__(cls, *args, **kwargs):
        return _copy_grid(FLAT) if args else super().__new__(cls)


@contextmanager
def world_fixture(words=(WORD, WORD + 1), exported=(WORD, WORD + 1), *, water_source=None):
    """Real input files and publishing; tiny stand-ins for the world decoders."""
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        root = Path(folder)
        world = {}
        for key in c.WORLD_INPUTS:
            world[key] = root / f'{key}.bin'
            world[key].write_bytes(key.encode())
        rows = [['well', 0, 3000, 3000, 0, 0, 'Well']]
        world['index'].write_bytes(town_index.encode({
            'schema': town_index.SCHEMA, 'provenance': 'test', 'units': 'cm', 'row': list(town_index.ROW),
            'blocks': {f'0x{word:04X}': rows for word in words}}))
        world['apertures'].write_text(json.dumps({
            'words': [f'0x{word:04X}' for word in exported],
            'blocks': {f'0x{word:04X}': {'buildings': []} for word in exported}}), encoding='ascii')
        source = SimpleNamespace(blocks={word: flat_block(word) for word in words})
        scenery = SimpleNamespace(fine_masks={128: {word: 0 for word in words}}, failed_words=set())
        stack.enter_context(patch.object(producer.production, 'read_source', return_value=source))
        stack.enter_context(patch.object(producer, 'parse_footprints', return_value=scenery))
        stack.enter_context(patch.object(paths, 'read_terrain_cuts', return_value={w: None for w in words}))
        if water_source is None:
            stack.enter_context(patch.object(producer.production, 'read_water_cells', return_value=({}, b'')))
        else:
            world['water'] = BiomeProductionFixtures().write_water(root, source_identity=water_source)
        stack.enter_context(patch.object(producer, 'coarse_cells', return_value=(0,) * 64))
        stack.enter_context(patch.object(producer.production, 'read_terrain_control', return_value=object()))
        stack.enter_context(patch.object(producer.production, '_bank_neighbours_present', return_value=True))
        stack.enter_context(patch.object(paths, 'Grid', FlatGrid))
        stack.enter_context(patch.object(producer, '_block_has_road', return_value=False))
        admission = stack.enter_context(patch.object(producer, 'admission_masks',
            return_value=(bytearray([1]) * c.PIXELS, bytearray(c.PIXELS))))
        yield root, world, admission


class WorldProducerTests(unittest.TestCase):
    def test_custom_water_requires_opt_in_and_still_validates_the_mask(self):
        custom_source = hashlib.sha256(b'custom water source').digest()
        with world_fixture(words=(WORD,), exported=(WORD,), water_source=custom_source) as (root, world, _), \
                patch.object(producer, 'town_words', return_value=(WORD,)):
            destination = root / tier.DIRECTORY_NAME
            with self.assertRaisesRegex(producer.production.ProductionError, 'another source corpus'):
                producer.build_tier(destination, world, workers=1)
            self.assertFalse(destination.exists())

            producer.build_tier(destination, world, workers=1, allow_custom_water_source=True)
            artifact = c.read(destination / tier.chunk_file_name(0, 255))
            self.assertEqual(artifact.blocks[WORD].status, 0)

            world['water'].write_bytes(b'bad water mask')
            with self.assertRaisesRegex(producer.production.ProductionError, 'ACWM is invalid'):
                producer.build_tier(destination, world, workers=1, allow_custom_water_source=True)

    def test_every_scoped_town_is_one_block_and_the_artifact_binds_its_inputs(self):
        with world_fixture(exported=(WORD,)) as (_root, world, admission):
            data, report = producer.generate(world, words=(WORD, WORD + 1), road_threshold_q8=96, workers=1)
            artifact = c.parse(data, expected_world_hashes=tuple(
                hashlib.sha256(world[key].read_bytes()).digest() for key in c.WORLD_INPUTS))
        self.assertEqual(set(artifact.blocks), {WORD, WORD + 1})
        self.assertEqual(artifact.blocks[WORD].status, 0)
        # A town the aperture export never covered is a missing input, never bare admission.
        self.assertEqual(artifact.blocks[WORD + 1], c.Block(3))
        self.assertEqual(artifact.road_threshold_q8, 96)
        # No neighbour has a road, so the town is routed alone: one admission.
        self.assertEqual([call.kwargs['road_threshold_q8'] for call in admission.call_args_list], [96])
        self.assertEqual(report['statuses']['missing-town-input'], 1)
        self.assertEqual(report['blocks'][f'0x{WORD:04X}']['status_name'], 'complete')

    def test_spilled_wear_keeps_the_most_worn_value_and_never_touches_a_failed_town(self):
        town = c.Block(0, bytes([10]) * c.PIXELS)
        failed = c.Block(3)
        spill_a = bytes([50]) + bytes(c.PIXELS - 1)
        spill_b = bytes([20]) * c.PIXELS
        results = [(WORD, town, {}, None, {WORD + 1: spill_a, WORD + 2: spill_a}),
                   (WORD + 1, failed, {}, None, {WORD: spill_a, WORD + 2: spill_b})]
        merged = producer.merge_spill({WORD: town, WORD + 1: failed}, results)
        self.assertEqual(merged[WORD].pixels[:2], bytes([50, 10]))     # max with the town's own wear
        self.assertEqual(merged[WORD + 1], failed)                     # a failed town stays zero
        self.assertEqual(merged[WORD + 2].pixels[:2], bytes([50, 20]))  # a non-town block joins

    def test_generation_refuses_inputs_changed_during_the_bake(self):
        with world_fixture() as (_root, world, admission):
            def mutate(*args, **kwargs):
                world['control'].write_bytes(world['control'].read_bytes() + b' ')
                return bytearray([1]) * c.PIXELS, bytearray(c.PIXELS)
            admission.side_effect = mutate
            with self.assertRaisesRegex(ValueError, 'inputs changed'):
                producer.generate(world, words=(WORD,), workers=1)

    def test_the_tier_holds_one_world_chunk_and_a_marker_binding_the_index(self):
        with world_fixture() as (root, world, _admission):
            directory = root / tier.DIRECTORY_NAME
            directory.mkdir()
            (directory / tier.chunk_file_name(0x0000, 255)).write_bytes(b'stale')
            with patch.object(producer, 'town_words', return_value=(WORD,)):
                producer.build_tier(directory, world, report_path=root / 'report.json', workers=1)
            index = tier.build_index(directory)
            self.assertEqual(index.versions, tier.VersionMarker(
                c.VERSION, producer.RECIPE_REVISION, 255, 0, town_index.TownIndex(world['index'].read_bytes()).tag()))
            self.assertEqual(set(c.read(directory / tier.chunk_file_name(0x0000, 255)).blocks), {WORD})
            self.assertTrue((root / 'report.json').is_file())
            # The shipped marker agrees with the checked-in producer and index.
            self.assertEqual(tier.source_versions().towns_tag, town_index.load().tag())

    def test_the_scope_is_every_landblock_holding_a_town_destination(self):
        block = source_block(WORD, building_mask=1 << (3 * 8 + 3))
        far = source_block(WORD + 1)
        source = SimpleNamespace(blocks={WORD: block, WORD + 1: far})
        index = SimpleNamespace(blocks={
            WORD: (town_index.Instance('well', 0, 9600, 9600, 0, False, 'Well'),),
            WORD + 1: (town_index.Instance('portal', 0, 9600, 9600, 0, False, 'Wild Portal'),)})
        self.assertEqual(producer.town_words(source, index), (WORD,))

    def test_exclusions_fail_closed_with_their_evidence(self):
        block = source_block(WORD)
        source = SimpleNamespace(blocks={WORD: block})
        with patch.object(producer.production, 'classify_block',
                          return_value=([SimpleNamespace(exclusion_bits=(1 << MaskClass.WATER) | (1 << MaskClass.ROAD))] * 64, False)), \
                patch.object(producer.production, 'exclusion_dependencies_incomplete', return_value=False):
            self.assertEqual(producer.coarse_cells(source, {}, (set(), set()), set(), WORD),
                             (1 << MaskClass.WATER,) * 64)
        with patch.object(producer.production, 'exclusion_dependencies_incomplete', return_value=True):
            self.assertIsNone(producer.coarse_cells(source, {}, (set(), set()), set(), WORD))


if __name__ == '__main__':
    unittest.main()
