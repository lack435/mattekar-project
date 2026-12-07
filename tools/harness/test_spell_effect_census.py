"""tools/spell_effect_census.py: which spells count, and how families and speeds are tallied."""

import unittest

from tools import spell_effect_census as census_tool


def spell(spell_id, name, category, power, *, effect=44, duration=60.0, bitfield=0x13, scarab=1):
    return {"id": spell_id, "name": name, "category": category, "power": power, "bitfield": bitfield,
            "duration": duration, "target_effect": effect, "formula": [scarab, 14, 34]}


class SpellEffectCensusTest(unittest.TestCase):
    def test_families_and_level_collisions(self):
        spells = [
            spell(1, "Fire Vulnerability Other I", 110, 25, scarab=1),
            spell(2, "Fire Vulnerability Other VI", 110, 275, scarab=6),
            spell(3, "Incantation of Fire Vulnerability Other", 110, 400, scarab=193),
            spell(4, "Imperil Other I", 116, 25, effect=56),
            spell(5, "Bludgeoning Vulnerability Other I", 117, 25, effect=56),
        ]
        result = census_tool.census(spells, harmful_only=True)
        rows = {row["target_effect"]: row for row in result["effects"]}
        self.assertEqual(rows[44]["family_count"], 1)
        # VI and VIII both send speed 1.0: two levels collide.
        self.assertEqual(rows[44]["max_powers_per_speed"], 2)
        self.assertEqual(rows[56]["family_count"], 2)
        self.assertEqual(result["families_alone_on_their_effect"], 1)
        self.assertEqual(result["effects_by_family_count"]["2-3"], 1)

    def test_only_timed_spells_cast_on_others_count(self):
        spells = [
            spell(1, "Strength Self I", 1, 1, effect=6, bitfield=0x400C),
            spell(2, "Nullify Life Magic Other", 250, 300, effect=146, duration=0.0),
            spell(3, "Strength Other I", 2, 1, effect=6, bitfield=0x4),
            spell(4, "No Script", 3, 1, effect=0),
        ]
        self.assertEqual(census_tool.census(spells, harmful_only=False)["effect_count"], 1)
        # Strength Other is beneficial, so the harmful scope drops it too.
        self.assertEqual(census_tool.census(spells, harmful_only=True)["effect_count"], 0)

    def test_speed_follows_the_first_scarab(self):
        self.assertEqual(census_tool.script_speed([71, 3, 6]), 0.4)
        self.assertIsNone(census_tool.script_speed([14, 34]))


if __name__ == "__main__":
    unittest.main()


class ScarabSpeedMirrorTest(unittest.TestCase):
    def test_datpipe_export_uses_the_census_scarab_table(self):
        # Mirror check (#2345 S2): datpipe's spell_effects.json speed and this census restate one table.
        import re
        from pathlib import Path
        source = (Path(__file__).resolve().parents[2] / "datpipe" / "SpellTableExport.cs").read_text()
        block = re.search(r"ScarabSpeed = new\(\)\s*\{(.*?)\};", source, re.S).group(1)
        exported = {int(key): float(value) for key, value in re.findall(r"\[(\d+)\]\s*=\s*([\d.]+)f", block)}
        self.assertEqual(exported, census_tool.SCARAB_SPEED)
