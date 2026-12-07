import math
from pathlib import Path
import tempfile
import unittest
from tools.biome import contracts_v1 as contracts
from tools.biome import production_v1 as production
from tools.terrain_conformance import terrain_model
from tools.harness.biome_production_fixtures import (
    BiomeProductionFixtures,
)


class BiomeProductionDesertV1Tests(BiomeProductionFixtures, unittest.TestCase):
    def test_desert_coarse_rows_use_renderer_triangle_height(self):
        center = 0x211D
        desert_ring = {
            word: 10 for word in (
                center, *contracts._neighbor_landblocks(center),
            )
            if word != contracts.WORLD_BOUNDARY_LANDBLOCK
        }
        heights = [1000] * 81
        heights[2 * 9 + 4] = 1000
        heights[3 * 9 + 4] = 1200
        heights[2 * 9 + 5] = 1000
        heights[3 * 9 + 5] = 1400
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(
                tmp,
                terrain_types=desert_ring,
                height_values={center: heights},
            )
            water = self.write_water(tmp)
            output = Path(tmp) / "coarse-desert-height"
            with self.source_patch(source):
                production.write_output(source, water, output)
            acbd = contracts.parse_artifact(
                (output / "biome_dressing.acbd").read_bytes(), "ACBD",
            )
        coarse = [
            row for row in contracts._records(acbd, 2, contracts.PLACEMENT_RECORD)
            if row[2] == center and row[4] == 2 and row[5] == 4
            and not row[27] & contracts.PLACEMENT_FLAG_FINE_STATIC_CLEARANCE
        ]
        self.assertGreater(len(coarse), 0)
        for row in coarse:
            self.assertEqual(1100, row[13])
            # Pebbles follow the plane; an optional Meso dry tuft stays upright.
            self.assertEqual(434 if row[3] == contracts.Layer.MICRO else 0, row[16])
            self.assertEqual(0, row[17])
            self.assertEqual(production.RECIPE_REVISION, row[21])

    def test_desert_height_sampling_matches_renderer_triangle_splits(self):
        split_heights = [0] * 81
        split_heights[2 * 9 + 1] = 1000
        split_block = production.SourceBlock(
            0x211D, 0, tuple([0] * 81), tuple(split_heights),
            0, 0, 0, 0, b"x" * 32,
        )
        self.assertTrue(production._terrain_split(0x211D, 1, 0))
        self.assertEqual(
            0,
            production._position_height(
                split_block,
                production.CELL_CENTIMETERS + production.CELL_CENTIMETERS // 4,
                production.CELL_CENTIMETERS // 4,
            ),
        )
        split_upper_heights = [0] * 81
        split_upper_heights[1 * 9] = 1000
        split_upper_block = production.SourceBlock(
            0x211D, 0, tuple([0] * 81), tuple(split_upper_heights),
            0, 0, 0, 0, b"x" * 32,
        )
        self.assertEqual(
            0,
            production._position_height(
                split_upper_block,
                production.CELL_CENTIMETERS + production.CELL_CENTIMETERS * 3 // 4,
                production.CELL_CENTIMETERS * 3 // 4,
            ),
        )

        alternate_heights = [0] * 81
        alternate_heights[1 * 9 + 1] = 1000
        alternate_block = production.SourceBlock(
            0x211D, 0, tuple([0] * 81), tuple(alternate_heights),
            0, 0, 0, 0, b"x" * 32,
        )
        self.assertFalse(production._terrain_split(0x211D, 0, 0))
        self.assertEqual(
            250,
            production._position_height(
                alternate_block,
                production.CELL_CENTIMETERS * 3 // 4,
                production.CELL_CENTIMETERS // 4,
            ),
        )
        alternate_upper_heights = [0] * 81
        alternate_upper_heights[1 * 9] = 1000
        alternate_upper_block = production.SourceBlock(
            0x211D, 0, tuple([0] * 81), tuple(alternate_upper_heights),
            0, 0, 0, 0, b"x" * 32,
        )
        self.assertEqual(
            0,
            production._position_height(
                alternate_upper_block,
                production.CELL_CENTIMETERS // 4,
                production.CELL_CENTIMETERS * 3 // 4,
            ),
        )

    def test_desert_slope_policy_rejects_loose_scatter_before_rooted_species(self):
        heights = [0] * 81
        heights[2 * 9] = 1200
        block = production.SourceBlock(
            0x211D, 0, tuple([0] * 81), tuple(heights),
            0, 0, 0, 0, b"x" * 32,
        )
        x_cm = production.CELL_CENTIMETERS + production.CELL_CENTIMETERS // 4
        y_cm = production.CELL_CENTIMETERS // 4
        self.assertTrue(production._terrain_split(0x211D, 1, 0))
        self.assertIsNone(production._desert_surface_orientation(
            block, x_cm, y_cm, "species/desert-pebble",
        ))
        self.assertIsNone(production._desert_surface_orientation(
            block, x_cm, y_cm, "species/desert-story-scatter",
        ))
        sandstone = production._desert_surface_orientation(
            block, x_cm, y_cm, "species/sandstone-shard",
        )
        self.assertIsNotNone(sandstone)
        self.assertGreater(sandstone[0], 0)
        self.assertEqual(0, sandstone[1])
        self.assertEqual((0, 0), production._desert_surface_orientation(
            block, x_cm, y_cm, "species/desert-shrub",
        ))

        heights[2 * 9] = production.CELL_CENTIMETERS
        steep_block = production.SourceBlock(
            0x211D, 0, tuple([0] * 81), tuple(heights),
            0, 0, 0, 0, b"x" * 32,
        )
        self.assertIsNone(production._desert_surface_orientation(
            steep_block, x_cm, y_cm, "species/dry-tuft",
        ))

    def test_desert_slope_policy_constants_and_split_copy_match_their_sources(self):
        self.assertEqual(
            {
                species for species, (alignment, _degrees, _gradient) in
                production.DESERT_SLOPE_POLICIES.items() if alignment == "surface"
            },
            set(production.DESERT_SURFACE_SUPPORT_POLICIES),
        )
        for species, (_alignment, degrees, gradient_q16) in (
                production.DESERT_SLOPE_POLICIES.items()):
            with self.subTest(species=species):
                self.assertEqual(
                    round(math.tan(math.radians(degrees)) * 65536),
                    gradient_q16,
                )
        for word in production.PROOF_CENTERS:
            for cell_x in range(production.GRID_SIDE):
                for cell_y in range(production.GRID_SIDE):
                    with self.subTest(word=word, cell_x=cell_x, cell_y=cell_y):
                        self.assertEqual(
                            terrain_model.ac_split_dir(
                                word >> 8, word & 0xFF, cell_x, cell_y,
                            ),
                            production._terrain_split(word, cell_x, cell_y),
                        )

    def test_desert_surface_footprint_rejects_a_drop_across_landblock_edge(self):
        flat_heights = tuple([0] * 81)
        flat = production.SourceBlock(
            0x211D, 0, tuple([0] * 81), flat_heights,
            0, 0, 0, 0, b"x" * 32,
        )
        descending_heights = tuple(
            -1200 * vertex_x
            for vertex_x in range(9)
            for _vertex_y in range(9)
        )
        descending = production.SourceBlock(
            0x221D, 0, tuple([0] * 81), descending_heights,
            0, 0, 0, 0, b"y" * 32,
        )
        x_cm = production.GRID_SIDE * production.CELL_CENTIMETERS - 100
        y_cm = production.CELL_CENTIMETERS + 1200
        self.assertFalse(production._desert_surface_footprint_supported(
            {0x211D: flat, 0x221D: descending}, 0x211D, x_cm, y_cm,
            "species/desert-pebble", 65536,
        ))
        self.assertGreater(
            production._desert_surface_footprint_maximum_gap_numerator(
                {0x211D: flat, 0x221D: descending}, 0x211D, x_cm, y_cm,
                "species/desert-pebble", 65536,
            ),
            12 * production.CELL_CENTIMETERS,
        )
        flat_neighbor = production.SourceBlock(
            0x221D, 0, tuple([0] * 81), flat_heights,
            0, 0, 0, 0, b"z" * 32,
        )
        self.assertTrue(production._desert_surface_footprint_supported(
            {0x211D: flat, 0x221D: flat_neighbor}, 0x211D, x_cm, y_cm,
            "species/desert-pebble", 65536,
        ))
        self.assertFalse(production._desert_surface_footprint_supported(
            {0x211D: flat}, 0x211D, x_cm, y_cm,
            "species/desert-pebble", 65536,
        ))
        self.assertTrue(production._desert_surface_footprint_supported(
            {0x211D: flat}, 0x211D, x_cm, y_cm,
            "species/desert-shrub", 65536,
        ))
        self.assertIn(
            (50, 50),
            production._surface_support_sample_offsets(2350, 2350, 100),
        )


if __name__ == "__main__":
    unittest.main()
