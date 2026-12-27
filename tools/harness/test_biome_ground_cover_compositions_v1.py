"""ADR 0049 P4a: the corners' hero compositions as region-only family kits, and the world stream
kits' density. Neutral fields reproduce the world recipe; a region plants a composition and
clears a stream."""
import unittest
from unittest import mock

from tools.biome import corner_accents_v1 as corner_accents
from tools.biome import family_dressing_v1 as dressing
from tools.harness.test_biome_family_dressing_v1 import (
    MELT_SEAM, OBSIDIAN, SNOW, STEEP, TEMPERATE, build_block, records, touching_pairs,
)
from tools.harness.test_biome_ground_cover_bake_v1 import fields

# Retained scenery in a few 150 cm cells: the forest accents' shelter.
SHELTER = sum(1 << (y * 128 + x) for x in range(20, 120, 25) for y in range(20, 120, 25))


def kit_rows(uniform, steering=None, **kwargs):
    with mock.patch.object(dressing, "_WORKER_FIELDS", steering):
        rows, _ = records(build_block(uniform, **kwargs))
    by_kit: dict[str, list] = {}
    for row in rows:
        by_kit.setdefault(dressing.KITS[row[0]].key, []).append(row)
    return by_kit


class CompositionKitTests(unittest.TestCase):
    COMPOSITION_KITS = ("kit/temperate-forest-accent", "kit/tundra-foreground", "kit/tundra-ribbon",
                        "kit/volcanic-outcrop-field")

    def test_the_recipe_places_no_composition_and_neutral_densities_change_nothing(self):
        for uniform, kwargs in ((TEMPERATE, {"scenery_mask": SHELTER}), (MELT_SEAM, {}),
                                (OBSIDIAN, {"block": STEEP, "neighbours": {0xA0A0: STEEP}})):
            baseline = kit_rows(uniform, **kwargs)
            self.assertFalse(set(baseline) & set(self.COMPOSITION_KITS))
            # A region storing only the world kits' neutral density reproduces the recipe.
            neutral = fields(*((f"{kit}.density", 1.0) for kit in (
                "kit/tundra-shelves", "kit/tundra-herbs", "kit/tundra-grass", "kit/tundra-stones",
                "kit/volcanic-wall", "kit/volcanic-relief")))
            self.assertEqual(kit_rows(uniform, neutral, **kwargs), baseline)

    def test_forest_accents_grow_where_a_region_asks_and_open_the_meadow(self):
        baseline = kit_rows(TEMPERATE, scenery_mask=SHELTER)
        steered = kit_rows(TEMPERATE, fields(("kit/temperate-forest-accent.density", 1.0)), scenery_mask=SHELTER)
        accents = steered["kit/temperate-forest-accent"]
        names = {dressing.SPECIES[row[1]].key for row in accents}
        self.assertTrue(names <= set(corner_accents.SPECIES))
        self.assertGreaterEqual(len(names), 4)
        # Mushrooms come in colonies, never as a lone cap.
        mushrooms = [row for row in accents if dressing.SPECIES[row[1]].key == "species/forest-mushrooms"]
        self.assertTrue(not mushrooms or len(mushrooms) >= dressing.FOREST_ACCENT_MIN_MUSHROOMS)
        low, high = dressing.KIT_TEMPERATE_FOREST_ACCENT.min_scale, dressing.KIT_TEMPERATE_FOREST_ACCENT.max_scale
        self.assertTrue(all(low * 4096 - 1 <= row[6] <= high * 4096 + 1 for row in accents))
        # The meadow only loses tufts and accents (inside the colonies' openings); it gains none.
        for kit in ("kit/temperate-meadow", "kit/temperate-meadow-accent"):
            self.assertTrue(set(steered.get(kit, [])) <= set(baseline.get(kit, [])), kit)
        self.assertLess(len(steered["kit/temperate-meadow"]), len(baseline["kit/temperate-meadow"]))
        # Half the density plants about half the colonies, a subset of the full planting's.
        half = kit_rows(TEMPERATE, fields(("kit/temperate-forest-accent.density", 0.5)), scenery_mask=SHELTER)
        self.assertLess(len(half["kit/temperate-forest-accent"]), len(accents))
        self.assertEqual(kit_rows(TEMPERATE, fields(("kit/temperate-forest-accent.density", 1.0)),
                                  scenery_mask=SHELTER), steered)  # deterministic
        # A region over part of the block keeps a subset of the full planting: its feather drops
        # pieces but never moves or re-rolls the ones it keeps.
        west = kit_rows(TEMPERATE, fields(("kit/temperate-forest-accent.density", 1.0),
                                          shape={"kind": "rectangle", "min": [-1000, -1000], "max": [8000, 20200]}),
                        scenery_mask=SHELTER)["kit/temperate-forest-accent"]
        self.assertTrue(west and set(west) < set(accents))

    def test_the_tundra_composition_claims_ground_before_the_streams(self):
        steering = fields(("kit/tundra-foreground.density", 1.0), ("kit/tundra-ribbon.density", 1.0))
        baseline = kit_rows(MELT_SEAM)
        steered = kit_rows(MELT_SEAM, steering)
        foreground, ribbon = steered["kit/tundra-foreground"], steered["kit/tundra-ribbon"]
        self.assertTrue(foreground and ribbon)
        self.assertEqual({dressing.SPECIES[row[1]].key for row in ribbon} - {
            "species/tundra-juniper-mat", "species/tundra-ribbon-grass", "species/tundra-willow-thicket"}, set())
        self.assertIn("species/tundra-willow-thicket", {dressing.SPECIES[row[1]].key for row in foreground})
        # The world streams give way: fewer stream pieces, and no two pieces' spacing discs touch.
        streams = ("kit/tundra-shelves", "kit/tundra-herbs", "kit/tundra-grass", "kit/tundra-stones")
        self.assertLess(sum(len(steered.get(kit, [])) for kit in streams),
                        sum(len(baseline.get(kit, [])) for kit in streams))
        ribbon_cores = [(row[2], row[3], 20) for row in ribbon]
        stream_cores = [(row[2], row[3], 20) for kit in streams for row in steered.get(kit, [])]
        self.assertEqual(touching_pairs(ribbon_cores, stream_cores), [])
        # Open snow carries no shelves or chips, but the composition's cushions and ribbon grow there.
        open_snow = kit_rows(SNOW, steering)
        self.assertTrue(open_snow.get("kit/tundra-ribbon"))

    def test_a_region_clears_a_world_stream_kit(self):
        baseline = kit_rows(SNOW)
        self.assertTrue(baseline["kit/tundra-grass"])
        cleared = kit_rows(SNOW, fields(("kit/tundra-grass.density", 0.0)))
        self.assertNotIn("kit/tundra-grass", cleared)
        thinned = kit_rows(SNOW, fields(("kit/tundra-grass.density", 0.5)))
        self.assertLess(len(thinned["kit/tundra-grass"]), len(baseline["kit/tundra-grass"]))

    def test_the_volcanic_kits_clear_and_the_outcrop_field_grows_on_steep_obsidian(self):
        steep = {"block": STEEP, "neighbours": {0xA0A0: STEEP}}
        baseline = kit_rows(OBSIDIAN, **steep)
        self.assertTrue(baseline["kit/volcanic-wall"] and baseline["kit/volcanic-relief"])
        cleared = kit_rows(OBSIDIAN, fields(("kit/volcanic-wall.density", 0.0),
                                            ("kit/volcanic-relief.density", 0.0)), **steep)
        self.assertFalse(cleared.get("kit/volcanic-wall") or cleared.get("kit/volcanic-relief"))
        field = kit_rows(OBSIDIAN, fields(("kit/volcanic-outcrop-field.density", 1.0),
                                          ("kit/volcanic-wall.density", 0.0)), **steep)
        outcrops = field["kit/volcanic-outcrop-field"]
        self.assertGreater(len(outcrops), len(baseline["kit/volcanic-wall"]))
        plates = {dressing.SPECIES_INDEX[key] for key in dressing.VOLCANIC_WALL_SPECIES}
        self.assertTrue({row[1] for row in outcrops} <= plates)
        low, high = dressing.KIT_VOLCANIC_OUTCROP_FIELD.min_scale, dressing.KIT_VOLCANIC_OUTCROP_FIELD.max_scale
        self.assertTrue(all(low * 4096 - 1 <= row[6] <= high * 4096 + 1 for row in outcrops))
        # Gentle ground holds no outcrops: the plates need the wall's slope.
        self.assertNotIn("kit/volcanic-outcrop-field",
                         kit_rows(OBSIDIAN, fields(("kit/volcanic-outcrop-field.density", 1.0))))

    def test_the_tables_grow_by_append_and_the_recipe_binds_the_composition_rules(self):
        self.assertEqual([kit.key for kit in dressing.KITS[16:20]], list(self.COMPOSITION_KITS))
        forest = [key for key in corner_accents.SPECIES if key != "species/herb-yarrow"]
        self.assertEqual([row.key for row in dressing.SPECIES[57 : 57 + len(forest)]], forest)
        for index, key in enumerate(corner_accents.SPECIES):
            alignment = dressing.ALIGN_UPRIGHT if corner_accents.upright(index) else dressing.ALIGN_SURFACE
            self.assertEqual(dressing.SPECIES[dressing.SPECIES_INDEX[key]].alignment, alignment, key)
        before = dressing.recipe_hash()
        with mock.patch.object(corner_accents, "MACRO_POCKET_ATTEMPTS", (1,) * 10):
            self.assertNotEqual(dressing.recipe_hash(), before)
        rules = dressing.snow_corner.COMPOSITION_RULES
        with mock.patch.object(dressing.snow_corner, "COMPOSITION_RULES",
                               {**rules, "ribbon": {**rules["ribbon"], "seed_salt": 1}}):
            self.assertNotEqual(dressing.recipe_hash(), before)
        with mock.patch.object(dressing.volcanic_wall, "OUTCROP_FIELD_RULES",
                               {**dressing.volcanic_wall.OUTCROP_FIELD_RULES, "throws": 1}):
            self.assertNotEqual(dressing.recipe_hash(), before)


if __name__ == "__main__":
    unittest.main()
