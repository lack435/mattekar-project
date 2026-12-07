"""interior_light_moods: the offline mirror of AcInteriorLightMoods (Mattekar.Lighting.PrefabLightSlots.Moods)."""
from __future__ import annotations

import json
import unittest

from tools.lighting import interior_light_moods as moods


def table(*entries) -> str:
    return json.dumps({"schema": moods.SCHEMA, "entries": list(entries)})


class InteriorLightMoodsTest(unittest.TestCase):
    def test_the_most_specific_entry_wins(self):
        # The same entries the C++ test resolves.
        entries = moods.load_table(table(
            {"landblock": "0xAFC6", "mood": "gloomy", "source": "hand"},
            {"cell": "0xAFC60120", "mood": "lived", "source": "hand"},
            {"cell": "0xAFC60130", "mood": "lived", "source": "generated"},
            {"cell": "0xAFC60140", "mood": "lived", "source": "hand"},
            {"cell": "0xAFC60140", "mood": "gloomy", "source": "generated"},
            {"cell": "0xAFC60151", "mood": "lived", "source": "hand"},
            {"cell": "0xAFC60150", "mood": "gloomy", "source": "hand"},
            {"cell": "0xA9B40155", "mood": "gloomy", "source": "generated"}))
        self.assertEqual(moods.mood_of(entries, 0xAFC6, {0xAFC60100, 0xAFC60101}), "gloomy")
        self.assertEqual(moods.mood_of(entries, 0xAFC6, {0xAFC60120, 0xAFC60121}), "lived")
        self.assertEqual(moods.mood_of(entries, 0xAFC6, {0xAFC60130}), "gloomy")
        self.assertEqual(moods.mood_of(entries, 0xAFC6, {0xAFC60140}), "lived")
        self.assertEqual(moods.mood_of(entries, 0xAFC6, {0xAFC60150, 0xAFC60151}), "gloomy")
        self.assertEqual(moods.mood_of(entries, 0xA9B4, {0xA9B40155}), "gloomy")
        self.assertEqual(moods.mood_of(entries, 0xA9B4, {0xA9B40160}), "lived")

    def test_the_loader_rejects_what_the_runtime_rejects(self):
        for bad in ({"landblock": "0xAFC6", "mood": "dim"},
                    {"cell": "0xAFC60020", "mood": "gloomy"},
                    {"landblock": "0xAFC6", "cell": "0xAFC60120", "mood": "gloomy"},
                    {"landblock": "AFC6", "mood": "gloomy"}):
            with self.subTest(bad), self.assertRaises(ValueError):
                moods.load_table(table(bad))
        with self.assertRaises(ValueError):
            moods.load_table(table({"landblock": "0xAFC6", "mood": "gloomy"}, {"landblock": "0xAFC6", "mood": "lived"}))

    def test_the_shipped_moods_load(self):
        self.assertTrue(moods.load_shipped())


if __name__ == "__main__":
    unittest.main()
