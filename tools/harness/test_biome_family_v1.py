from fractions import Fraction
import unittest
from unittest import mock

from tools.biome import family_v1 as family
from tools.biome import production_v1 as production


def control_with(uniform: bytes, words) -> production.TerrainControl:
    return production.TerrainControl(
        b"", 128,
        {word: production.TerrainControlEntry(0, uniform, 0, 0) for word in words},
        bytes(32),
    )


class FamilyVocabularyTests(unittest.TestCase):
    def test_every_terrain_identity_is_claimed_once_and_deviations_are_listed(self):
        family.validate_vocabulary()
        claimed = (
            set(family.TERRAIN_FAMILY) | family.WATER_TERRAIN_TYPES
            | family.UNCLASSIFIED_TERRAIN_TYPES
        )
        self.assertEqual(claimed, set(range(32)))
        inventory_class = {
            terrain_type: name
            for name, types in family.TERRAIN_CLASSES.items()
            for terrain_type in types
        }
        for terrain_type, (expected, actual, _reason) in family.INVENTORY_DEVIATIONS.items():
            self.assertEqual(inventory_class[terrain_type], expected)
            self.assertEqual(family.TERRAIN_FAMILY.get(terrain_type), actual)

    def test_unlisted_drift_from_the_inventory_is_refused(self):
        drifted = dict(family.FAMILY_TERRAIN_TYPES)
        drifted[family.DESERT] = drifted[family.DESERT] | {9}
        drifted[family.TEMPERATE] = drifted[family.TEMPERATE] - {9}
        with mock.patch.object(family, "FAMILY_TERRAIN_TYPES", drifted), \
                mock.patch.object(family, "TERRAIN_FAMILY", family._terrain_family()):
            with self.assertRaises(family.FamilyError):
                family.validate_vocabulary()

    def test_water_types_are_never_dressable(self):
        self.assertEqual(family.WATER_TERRAIN_TYPES, frozenset((0x10, 0x11, 0x12, 0x13, 0x14, 0x16)))
        self.assertTrue(family.WATER_TERRAIN_TYPES.isdisjoint(family.TERRAIN_FAMILY))

    def test_malformed_or_out_of_range_deviation_rows_are_refused(self):
        em_dash = chr(0x2014)
        for bad in (
            {32: ("unknown", None, "outside the region's 32 identities")},
            {0: ("alpine", family.SNOW)},
            {0: ("alpine", family.SNOW, "")},
            {0: ("alpine", family.SNOW, "non-ascii " + em_dash + " reason")},
            {0: ("nonsense", family.SNOW, "class not in the inventory")},
            {0: ("alpine", "family/mars", "family not in the vocabulary")},
            {0: ("alpine", [], "unhashable family value")},
        ):
            rows = {**family.INVENTORY_DEVIATIONS, **bad}
            with mock.patch.object(family, "INVENTORY_DEVIATIONS", rows):
                with self.assertRaises(family.FamilyError, msg=repr(bad)):
                    family.validate_vocabulary()
        # A boolean key compares equal to 0 but is not a terrain identity.
        rows = {k: v for k, v in family.INVENTORY_DEVIATIONS.items() if k != 0}
        rows[False] = family.INVENTORY_DEVIATIONS[0]
        with mock.patch.object(family, "INVENTORY_DEVIATIONS", rows):
            with self.assertRaises(family.FamilyError):
                family.validate_vocabulary()

    def test_classifier_hash_binds_every_vocabulary_member(self):
        before = family.classifier_hash()
        self.assertEqual(before, family.classifier_hash())
        moved_types = dict(family.FAMILY_TERRAIN_TYPES)
        moved_types[family.SWAMP] = moved_types[family.SWAMP] | {24}
        mutations = (
            ("REVISION", family.REVISION + 1),
            ("FAMILY_TERRAIN_TYPES", moved_types),
            ("WATER_TERRAIN_TYPES", family.WATER_TERRAIN_TYPES | {23}),
            ("UNCLASSIFIED_TERRAIN_TYPES", family.UNCLASSIFIED_TERRAIN_TYPES - {24}),
            ("INTERPOLATED_PARAMETERS", family.INTERPOLATED_PARAMETERS | {"scale"}),
            ("DOMINANT_OWNED_PARAMETERS", family.DOMINANT_OWNED_PARAMETERS - {"layer"}),
            ("VOLCANIC_CONTEXT_TERRAIN_TYPES", family.VOLCANIC_CONTEXT_TERRAIN_TYPES - {25}),
            ("VOLCANIC_CONTEXT_FAMILY", {14: family.DESERT}),
        )
        for name, value in mutations:
            with mock.patch.object(family, name, value):
                self.assertNotEqual(before, family.classifier_hash(), name)


class FamilyTexelTests(unittest.TestCase):
    def test_pure_and_same_family_blends_have_no_secondary(self):
        pure = family.classify_texel((3, 3, 0, 0))
        self.assertEqual(pure, family.FamilySample(family.TEMPERATE, None, Fraction(0)))
        mixed_within = family.classify_texel((1, 9, 100, 0))
        self.assertEqual(mixed_within.dominant, family.TEMPERATE)
        self.assertIsNone(mixed_within.secondary)
        self.assertEqual(mixed_within.blend, 0)

    def test_dominant_is_the_heavier_family_and_blend_is_the_lighter_weight(self):
        # primary desert 155/255, secondary temperate 100/255.
        sample = family.classify_texel((10, 3, 100, 0))
        self.assertEqual(sample.dominant, family.DESERT)
        self.assertEqual(sample.secondary, family.TEMPERATE)
        self.assertEqual(sample.blend, Fraction(100, 255))
        # Flip the weights: the same two types, temperate now dominates.
        flipped = family.classify_texel((10, 3, 200, 0))
        self.assertEqual(flipped.dominant, family.TEMPERATE)
        self.assertEqual(flipped.blend, Fraction(55, 255))

    def test_exact_ties_cannot_occur_with_byte_weights(self):
        for blend_byte in (127, 128):
            sample = family.classify_texel((10, 3, blend_byte, 0))
            self.assertIsNotNone(sample.dominant)
            self.assertLess(sample.blend, Fraction(1, 2))
        self.assertEqual(family.classify_texel((10, 3, 127, 0)).dominant, family.DESERT)
        self.assertEqual(family.classify_texel((10, 3, 128, 0)).dominant, family.TEMPERATE)

    def test_zero_weight_types_are_not_evidence_but_nonzero_water_or_unknown_fail_the_texel(self):
        # Secondary water at zero weight: still temperate.
        self.assertEqual(family.classify_texel((3, 16, 0, 0)).dominant, family.TEMPERATE)
        # Primary unknown at zero weight (blend 255): the secondary alone decides.
        self.assertEqual(family.classify_texel((31, 10, 255, 0)).dominant, family.DESERT)
        for water in family.WATER_TERRAIN_TYPES:
            self.assertFalse(family.classify_texel((3, water, 1, 0)).classified)
        for unknown in family.UNCLASSIFIED_TERRAIN_TYPES:
            self.assertFalse(family.classify_texel((unknown, 3, 254, 0)).classified)
        # Outside-world sample and an identity above the 32 the region defines.
        self.assertFalse(family.classify_texel((0xFF, 0xFF, 0, 0)).classified)
        self.assertFalse(family.classify_texel((32, 3, 0, 0)).classified)
        # The road byte is not a family signal.
        self.assertEqual(family.classify_texel((3, 3, 0, 255)).dominant, family.TEMPERATE)

    def test_folded_alpine_and_volcanic_types_dress_with_snow_and_obsidian(self):
        self.assertEqual(family.classify_texel((0, 2, 60, 0)).dominant, family.SNOW)
        self.assertIsNone(family.classify_texel((0, 2, 60, 0)).secondary)
        self.assertEqual(family.classify_texel((25, 6, 60, 0)).dominant, family.OBSIDIAN)
        self.assertEqual(family.classify_texel((27, 27, 0, 0)).dominant, family.SNOW)

    def test_semibarren_rock_is_temperate_unless_its_landblock_is_volcanic(self):
        self.assertEqual(family.classify_texel((14, 14, 0, 0)).dominant, family.TEMPERATE)
        self.assertEqual(
            family.classify_texel((14, 14, 0, 0), volcanic_context=True).dominant, family.OBSIDIAN,
        )
        # Context reads the whole block; a zero-weight slot is not evidence.
        self.assertFalse(family.volcanic_context(control_with(bytes((14, 14, 0, 0)), {0xA0A0}), 0xA0A0))
        self.assertFalse(family.volcanic_context(control_with(bytes((14, 26, 0, 0)), {0xA0A0}), 0xA0A0))
        ash_trace = control_with(bytes((14, 26, 1, 0)), {0xA0A0})
        self.assertTrue(family.volcanic_context(ash_trace, 0xA0A0))
        self.assertEqual(family.classify(ash_trace, 0xA0A0, 5, 5).dominant, family.OBSIDIAN)
        plain = control_with(bytes((14, 14, 0, 0)), {0xA0A0})
        self.assertEqual(family.classify(plain, 0xA0A0, 5, 5).dominant, family.TEMPERATE)
        # Dry ObsidianPlain (6) without lava/ash does not convert SemiBarrenRock outside Aerlinthe.
        dry_obsidian = control_with(bytes((14, 6, 1, 0)), {0xA0A0})
        self.assertFalse(family.volcanic_context(dry_obsidian, 0xA0A0))
        self.assertEqual(family.classify(dry_obsidian, 0xA0A0, 5, 5).dominant, family.TEMPERATE)
        # Aerlinthe study blocks stay volcanic across the whole island.
        aerlinthe_14 = control_with(bytes((14, 14, 0, 0)), {0xB9EE})
        self.assertTrue(family.is_volcanic_study_landblock(0xB9EE))
        self.assertTrue(family.volcanic_context(aerlinthe_14, 0xB9EE))
        self.assertEqual(family.classify(aerlinthe_14, 0xB9EE, 5, 5).dominant, family.OBSIDIAN)

    def test_semibarren_rock_volcanic_context_is_local_to_active_lava_or_ash(self):
        # One active lava/ash patch in the SW corner (x=0..4, y=0..4) of a 128x128 block:
        # texels within 48 m (32 texels) are volcanic obsidian; texels beyond 48 m (like
        # 0x710A's coastal SemiBarrenRock strip) stay temperate (#7327).
        import zlib
        side = 128
        idx = bytearray(b"\x0e\x0e" * (side * side))
        wt = bytearray(b"\x00\x00" * (side * side))
        for y in range(4):
            for x in range(4):
                off = (y * side + x) * 2
                idx[off] = 26
                idx[off + 1] = 26
        payload = zlib.compress(bytes(idx) + bytes(wt))
        entry = production.TerrainControlEntry(1, bytes(4), len(payload), 0)
        neighbour_entry = production.TerrainControlEntry(0, bytes((14, 14, 0, 0)), 0, 0)
        control = production.TerrainControl(
            payload, side, {0x710A: entry, 0x700A: neighbour_entry, 0x7109: neighbour_entry}, bytes(32),
        )
        # Inside 48 m of the ash corner -> OBSIDIAN.
        self.assertEqual(family.classify(control, 0x710A, 10, 10).dominant, family.OBSIDIAN)
        # Across the west boundary within 48 m -> OBSIDIAN.
        self.assertEqual(family.classify(control, 0x700A, side - 5, 2).dominant, family.OBSIDIAN)
        # 96 m north (64 texels away) -> TEMPERATE.
        self.assertEqual(family.classify(control, 0x710A, 10, 64).dominant, family.TEMPERATE)
        # Far side of neighbour -> TEMPERATE.
        self.assertEqual(family.classify(control, 0x700A, 10, 10).dominant, family.TEMPERATE)

    def test_classify_wraps_into_neighbours_and_fails_outside_the_world(self):
        words = {0xA0A0, 0xA1A0, 0xA0A1, 0x9FA0}
        control = control_with(bytes((10, 10, 0, 0)), words)
        self.assertEqual(family.classify(control, 0xA0A0, 0, 0).dominant, family.DESERT)
        self.assertEqual(family.classify(control, 0xA0A0, 128, 5).dominant, family.DESERT)
        self.assertEqual(family.classify(control, 0xA0A0, -1, 5).dominant, family.DESERT)
        edge = control_with(bytes((10, 10, 0, 0)), {0x0000})
        self.assertFalse(family.classify(edge, 0x0000, -1, 0).classified)
        # A wrap into a neighbour the control omits is a producer error, not a guess.
        with self.assertRaises(production.ProductionError):
            family.classify(control, 0xA0A0, 0, -1)

    def test_interpolate_blends_only_when_a_secondary_family_contributes(self):
        pure = family.classify_texel((3, 3, 0, 0))
        self.assertEqual(family.interpolate(0.36, 0.10, pure), 0.36)
        mixed = family.classify_texel((10, 3, 51, 0))  # secondary temperate at 1/5
        self.assertAlmostEqual(family.interpolate(0.10, 0.36, mixed), 0.10 * 0.8 + 0.36 * 0.2)
        self.assertIn("density", family.INTERPOLATED_PARAMETERS)
        self.assertIn("slope_ceiling", family.DOMINANT_OWNED_PARAMETERS)
        self.assertTrue(family.INTERPOLATED_PARAMETERS.isdisjoint(family.DOMINANT_OWNED_PARAMETERS))


class LocalProducerIsUntouchedTests(unittest.TestCase):
    def test_local_profile_document_and_reserved_guard_are_unchanged(self):
        terrain_map, _profiles, _digest = production.load_profiles(production.PROFILE_PATH)
        self.assertEqual(
            {t for t, key in terrain_map.items() if key == "profile/snow"}, {2, 15},
        )
        self.assertEqual(
            {t for t, key in terrain_map.items() if key == "profile/obsidian"}, {6},
        )
        self.assertNotIn(0, terrain_map)
        self.assertNotIn(25, terrain_map)
        self.assertEqual(production.ADR0031_UNKNOWN_FLUID_OR_RESERVED_TERRAIN, frozenset(range(16, 32)))


if __name__ == "__main__":
    unittest.main()
