import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.biome import ground_cover_fields_v1 as fields
from tools.biome import ground_cover_regions_v1 as regions


BLOCK = regions.BLOCK_CM


def region_document(region_id="test", priority=0, layers=None):
    return {
        "schema": regions.SCHEMA, "id": region_id, "priority": priority, "reason": "test",
        "revision": 1, "review": "pending",
        "layers": layers or [layer()],
    }


def layer(layer_id="lawn", channel="coverage.density", op="multiply", value=2.5,
          shapes=None, feather=2400, **extra):
    document = {
        "id": layer_id, "origin": {"landblock": "0xA9B4"}, "feather_cm": feather,
        # Straddles the A8B4 | A9B4 border, as Holtburg's west edge does (#2484).
        "shapes": shapes or [{"kind": "rectangle", "min": [-3000, 3000], "max": [6000, 12000]}],
        "operations": [{"channel": channel, "op": op, "value": value}],
    }
    document.update(extra)
    return document


def raster_of(*documents):
    return fields.rasterize([regions.parse_region(document) for document in documents])


class RegionValidationTests(unittest.TestCase):
    def assert_rejected(self, document, fragment):
        with self.assertRaises(regions.RegionError) as caught:
            regions.parse_region(document)
        self.assertIn(fragment, str(caught.exception))

    def test_a_layer_without_a_real_feather_is_rejected(self):
        self.assert_rejected(region_document(layers=[layer(feather=799)]), "feather_cm")
        document = region_document(layers=[layer()])
        del document["layers"][0]["feather_cm"]
        self.assert_rejected(document, "feather_cm")

    def test_only_declared_channels_and_known_keys_are_accepted(self):
        self.assert_rejected(region_document(layers=[layer(channel="coverage.colour")]),
                             "no kit declares")
        self.assert_rejected(region_document(layers=[layer(channel=["coverage.density"])]),
                             "no kit declares")
        self.assert_rejected(region_document(layers=[layer(op="divide")]), "op must be")
        self.assert_rejected(region_document(layers=[layer(colour="green")]), "unknown keys")

    def test_the_file_name_is_the_region_id(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "other.json").write_text(json.dumps(region_document()), encoding="ascii")
            with self.assertRaises(regions.RegionError):
                regions.load_regions(Path(directory))


class FeatherTests(unittest.TestCase):
    def test_the_feather_ends_at_its_true_distance_from_an_elongated_ellipse(self):
        # The cheap ellipse approximation underestimates distance off-axis by up to ~30%,
        # which widened feathers unevenly; the exact distance ends them where authored.
        document = layer(shapes=[{"kind": "ellipse", "center": [0, 0], "radii": [5000, 300]}],
                         feather=4000, wobble={"amplitude_cm": 0})
        del document["origin"]
        fade = regions.parse_region(region_document(layers=[document])).layers[0]
        self.assertAlmostEqual(fade.shapes[0].distance(8200, 3500), 4735.0, delta=2.0)
        self.assertEqual(fade.weight(8200, 3500), 0.0)
        self.assertEqual(fade.weight(5100, 0), 1.0 - regions.smoothstep(0, 4000, 100))


class RasterTests(unittest.TestCase):
    def test_fields_are_continuous_across_the_landblock_edge(self):
        raster = raster_of(region_document())
        self.assertEqual(sorted(raster.blocks), [0xA8B4, 0xA9B4])
        index = regions.CHANNEL_INDEX["coverage.density"]
        west = fields.GRID.unpack(raster.blocks[0xA8B4][index])
        east = fields.GRID.unpack(raster.blocks[0xA9B4][index])
        side = fields.GRID_SIDE
        self.assertEqual([west[j * side + side - 1] for j in range(side)],
                         [east[j * side] for j in range(side)])
        artifact = fields.Fields(fields.to_bytes(raster))
        y = 0xB4 * BLOCK + 7000
        self.assertAlmostEqual(artifact.sample("coverage.density", 0xA9 * BLOCK - 0.01, y),
                               artifact.sample("coverage.density", 0xA9 * BLOCK + 0.01, y), places=4)
        # Across the whole feather the value moves by 1.5 (1 -> 2.5) with no step: no
        # 3 m sample-to-sample change carries even a third of it.
        line = [artifact.sample("coverage.density", 0xA8 * BLOCK + x, y)
                for x in range(0, 2 * BLOCK, 300)]
        self.assertEqual(line[0], 1.0)
        self.assertAlmostEqual(max(line), 2.5, places=3)
        self.assertLess(max(abs(b - a) for a, b in zip(line, line[1:])), 0.5)

    def test_a_stored_block_edge_is_neutral_wherever_its_neighbour_is_absent(self):
        # Continuity rests on this: an edge sample is only non-neutral where the block across
        # that edge is rasterized too. A long, rotated ellipse near a corner exercises it.
        shapes = [{"kind": "ellipse", "center": [18000, 18500], "radii": [9000, 400], "rotation_deg": 35}]
        raster = raster_of(region_document(layers=[layer(shapes=shapes, feather=800)]))
        side = fields.GRID_SIDE
        edges = {(1, 0): lambda k: k * side + side - 1, (-1, 0): lambda k: k * side,
                 (0, 1): lambda k: (side - 1) * side + k, (0, -1): lambda k: k}
        for word, grids in raster.blocks.items():
            for (dx, dy), at in edges.items():
                neighbour = (((word >> 8) + dx) << 8) | ((word & 0xFF) + dy)
                for index, grid in grids.items():
                    if index in raster.blocks.get(neighbour, {}):
                        continue
                    samples = fields.GRID.unpack(grid)
                    neutral = regions.CHANNELS[index].neutral_code
                    self.assertTrue(all(samples[at(k)] == neutral for k in range(side)),
                                    f"0x{word:04X} edge {dx},{dy} is not neutral")

    def test_untouched_ground_is_exactly_neutral(self):
        artifact = fields.Fields(fields.to_bytes(raster_of(region_document())))
        for channel in regions.CHANNELS:
            self.assertEqual(channel.decode(channel.neutral_code), channel.neutral)
        # A stored block's far corner, an absent block, and a channel no layer touches.
        self.assertEqual(artifact.sample("coverage.density", 0xA9 * BLOCK + 19000, 0xB4 * BLOCK + 19000), 1.0)
        self.assertEqual(artifact.sample("coverage.density", 0x10 * BLOCK, 0x10 * BLOCK), 1.0)
        self.assertEqual(artifact.sample("kit/temperate-meadow.olive_share", 0xA9 * BLOCK + 100, 0xB4 * BLOCK + 7000), 77.0)

    def test_composition_order_is_priority_then_id(self):
        low = region_document("a-low", 0, [layer(op="set", value=3.0)])
        high = region_document("b-high", 5, [layer(op="set", value=0.5)])
        tie = region_document("c-tie", 5, [layer(op="set", value=0.25)])
        point = (0xA9 * BLOCK + 1500, 0xB4 * BLOCK + 7000)
        for documents in ((low, high, tie), (tie, high, low)):
            artifact = fields.Fields(fields.to_bytes(raster_of(*documents)))
            self.assertAlmostEqual(artifact.sample("coverage.density", *point), 0.25, places=3)

    def test_wobble_moves_the_band_but_keeps_it_inside_its_reach(self):
        wobbly = region_document(layers=[layer(wobble={"amplitude_cm": 1200, "scale_cm": 3000})])
        artifact = fields.Fields(fields.to_bytes(raster_of(wobbly)))
        reach = 0xA9 * BLOCK - 3000 - 2400 - 1200
        for y in range(0xB4 * BLOCK + 3000, 0xB4 * BLOCK + 12000, 600):
            self.assertEqual(artifact.sample("coverage.density", reach - 1, y), 1.0)


GOLDEN = Path(__file__).resolve().parents[2] / "tests" / "biome" / "p0" / "ground_fields_v1"


def golden_fixture() -> tuple[bytes, dict]:
    """The committed golden ACBG (tests/biome/p0/ground_fields_v1/golden_v1.acbg) and the
    samples the C++ test Mattekar.Biome.GroundFields expects from it (golden_v1.json): a
    region straddling the A8B4 | A9B4 edge, as Holtburg's west edge does (#2484)."""
    lawn = layer(feather=2400, wobble={"amplitude_cm": 0},
                 shapes=[{"kind": "rectangle", "min": [-3000, 3000], "max": [6000, 12000]}])
    lawn["operations"].append({"channel": "kit/temperate-meadow.height", "op": "set", "value": 0.5})
    lawn["operations"].append({"channel": "coverage.height", "op": "multiply", "value": 1.5})
    lawn["operations"].append({"channel": "coverage.tint", "op": "set", "value": -0.25})
    data = fields.to_bytes(raster_of(region_document(layers=[lawn])))
    artifact = fields.Fields(data)
    points = [
        ("coverage.density", 0xA8 * BLOCK + 100, 0xB4 * BLOCK + 7000),       # untouched corner
        ("coverage.density", 0xA8 * BLOCK + 15050, 0xB4 * BLOCK + 7010),     # on the feather
        ("coverage.density", 0xA9 * BLOCK - 1, 0xB4 * BLOCK + 7123),         # either side of
        ("coverage.density", 0xA9 * BLOCK, 0xB4 * BLOCK + 7123),             # the landblock edge
        ("coverage.density", 0xA9 * BLOCK + 2950, 0xB4 * BLOCK + 9999),      # inside
        ("kit/temperate-meadow.height", 0xA9 * BLOCK + 1234, 0xB4 * BLOCK + 5678),
        ("kit/temperate-meadow.height", 0xA8 * BLOCK + 16000, 0xB4 * BLOCK + 2000),
        ("coverage.height", 0xA9 * BLOCK + 1234, 0xB4 * BLOCK + 5678),       # read by the C++
        ("coverage.height", 0xA9 * BLOCK + 15000, 0xB4 * BLOCK + 15000),     # planner test
        ("coverage.scale", 0xA9 * BLOCK + 1234, 0xB4 * BLOCK + 5678),        # stored nowhere
        ("coverage.density", 0x10 * BLOCK, 0x10 * BLOCK),                    # absent block
    ]
    samples = [{"channel": name, "x_cm": x, "y_cm": y, "value": artifact.sample(name, x, y)}
               for name, x, y in points]
    return data, {
        "file_sha256": hashlib.sha256(data).hexdigest(),
        "blocks": [f"0x{word:04X}" for word in sorted(artifact.blocks)],
        "channels": len(artifact.channels),
        "samples": samples,
    }


def write_golden() -> None:
    """Regenerate the committed golden fixture (run by hand after a deliberate format change)."""
    data, expected = golden_fixture()
    GOLDEN.mkdir(parents=True, exist_ok=True)
    (GOLDEN / "golden_v1.acbg").write_bytes(data)
    (GOLDEN / "golden_v1.json").write_bytes(
        (json.dumps(expected, indent=2, sort_keys=True) + "\n").encode("ascii"))


class GoldenTests(unittest.TestCase):
    def test_layout_constants_mirror_the_cpp_reader(self):
        import re
        header = (Path(__file__).resolve().parents[2] / "ue/Plugins/AcBridge/Source/AcBridge/Public"
                  / "AcBiomeGroundFields.h").read_text(encoding="ascii")

        def constant(name):
            return int(re.search(rf"\b{name} = ([0-9]+);", header).group(1))

        self.assertEqual(constant("HeaderBytes"), fields.HEADER.size)
        self.assertEqual(constant("EntryBytes"), fields.ENTRY.size)
        self.assertEqual(constant("GridSide"), fields.GRID_SIDE)
        self.assertEqual(constant("SpacingCm"), fields.SPACING_CM)
        self.assertEqual(constant("MaximumChannels"), fields.MAX_CHANNELS)

    def test_the_golden_artifact_shared_with_the_cpp_reader_is_reproducible(self):
        data, expected = golden_fixture()
        self.assertEqual((GOLDEN / "golden_v1.acbg").read_bytes(), data,
                         "regenerate with test_biome_ground_cover_fields_v1.write_golden()")
        self.assertEqual(json.loads((GOLDEN / "golden_v1.json").read_text(encoding="ascii")), expected)
        values = [sample["value"] for sample in expected["samples"]]
        self.assertEqual(values[0], 1.0)
        self.assertTrue(1.0 < values[1] < 2.5)
        self.assertAlmostEqual(values[2], values[3], places=4)
        self.assertEqual(values[-2:], [1.0, 1.0])


class FormatTests(unittest.TestCase):
    def test_round_trip_and_block_digests(self):
        raster = raster_of(region_document())
        data = fields.to_bytes(raster)
        artifact = fields.Fields(data)
        self.assertEqual(artifact.inputs, raster.inputs)
        self.assertEqual(sorted(artifact.block_digests), [0xA8B4, 0xA9B4])
        # A layer that only touches A9B4's far side leaves A8B4's digest alone.
        extra = layer("far", shapes=[{"kind": "ellipse", "center": [15000, 15000], "radii": [500, 500]}],
                      channel="kit/temperate-meadow.scale", op="set", value=2.0)
        changed = fields.Fields(fields.to_bytes(raster_of(region_document(layers=[layer(), extra]))))
        self.assertEqual(changed.block_digests[0xA8B4], artifact.block_digests[0xA8B4])
        self.assertNotEqual(changed.block_digests[0xA9B4], artifact.block_digests[0xA9B4])

    def test_reader_rejects_damage(self):
        data = bytearray(fields.to_bytes(raster_of(region_document())))
        for damaged in (data[:-1], data + b"\0", data[:-2] + bytes((data[-2] ^ 1, data[-1]))):
            with self.assertRaises(fields.FieldError):
                fields.Fields(bytes(damaged))
        # Self-consistent but non-canonical: a stored channel that is neutral everywhere.
        raster = raster_of(region_document())
        density = regions.CHANNEL_INDEX["coverage.density"]
        neutral = regions.CHANNELS[density].neutral_code
        raster.blocks[0x1010] = {density: fields.GRID.pack(*[neutral] * fields.SAMPLES)}
        with self.assertRaises(fields.FieldError):
            fields.Fields(fields.to_bytes(raster))

    def test_build_writes_an_empty_artifact_without_regions(self):
        with tempfile.TemporaryDirectory() as directory:
            report = fields.build(Path(directory, "out.acbg"), Path(directory, "none"))
            self.assertEqual(report["blocks"], [])
            artifact = fields.Fields.read(Path(directory, "out.acbg"))
            self.assertEqual(artifact.blocks, {})
            self.assertEqual(len(artifact.channels), len(regions.CHANNELS))

    def test_load_follows_an_edited_region(self):
        # load() memoizes the raster by the region files' bytes (#4160); an edit must miss it.
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "test.json")
            path.write_text(json.dumps(region_document()), encoding="ascii")
            first = fields.load(Path(directory))
            self.assertEqual(fields.load(Path(directory)).data, first.data)
            path.write_text(json.dumps(region_document(layers=[layer(value=0.5)])), encoding="ascii")
            edited = fields.load(Path(directory))
            self.assertNotEqual(edited.data, first.data)
            self.assertEqual(edited.data, fields.to_bytes(raster_of(
                region_document(layers=[layer(value=0.5)]))))


if __name__ == "__main__":
    unittest.main()
