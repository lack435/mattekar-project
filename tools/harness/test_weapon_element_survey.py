"""weapon_element_survey: the offline mirror of AcWeaponElementTable (AcBridge.WeaponElement.Table)."""
from __future__ import annotations

import json
import unittest

from tools import weapon_element_survey as survey


def table(*emitters, excluded=(), claimed=()) -> survey.Table:
    return survey.load_table(json.dumps({"schema": survey.SCHEMA, "emitters": list(emitters),
                                         "excluded_setups": [{"setup": setup} for setup in excluded],
                                         "claimed_setups": list(claimed)}))


class WeaponElementSurveyTest(unittest.TestCase):
    def test_roles_claim_as_the_runtime_does(self):
        # The same small table the C++ test classifies: fire's core 0x10, companion 0x11, glow 0x12.
        rows = table({"emitter": "0x10", "element": "fire", "role": "core"},
                     {"emitter": "0x11", "element": "fire", "role": "companion"},
                     {"emitter": "0x12", "element": "fire", "role": "glow", "strength": 0.3},
                     {"emitter": "0x20", "element": "frost", "role": "core"},
                     excluded=("0x2000009",))
        full, weak = survey.Claim("fire", 1.0), survey.Claim("fire", 0.3)
        self.assertEqual(survey.classify_setup(rows, 1, {0x10, 0x99}), full)
        self.assertEqual(survey.classify(rows, 0x11, {0x10, 0x11}), full)
        self.assertIsNone(survey.classify(rows, 0x11, {0x11, 0x99}))
        self.assertIsNone(survey.classify(rows, 0x11, {0x11, 0x20}))
        self.assertEqual(survey.classify_setup(rows, 1, {0x10, 0x12, 0x99}), full)
        self.assertEqual(survey.classify_setup(rows, 1, {0x12, 0x11}), weak)
        self.assertIsNone(survey.classify_setup(rows, 1, {0x12, 0x99}))
        self.assertEqual(survey.classify(rows, 0x11, {0x11, 0x12}), weak)
        self.assertIsNone(survey.classify(rows, 0x11, {0x12}))
        self.assertIsNone(survey.classify(rows, 0x12, set()))
        self.assertIsNone(survey.classify_setup(rows, 0x2000009, {0x10}))

    def test_a_claimed_setup_takes_every_emitter_it_runs(self):
        # Another element's glow (0x12, fire) on a Setup claimed for blood bleeds, at full strength.
        rows = table({"emitter": "0x12", "element": "fire", "role": "glow", "strength": 0.3},
                     claimed=({"setup": "0x2000007", "element": "blood"},))
        self.assertEqual(survey.classify_setup(rows, 0x2000007, {0x12, 0x99}), survey.Claim("blood", 1.0))
        self.assertIsNone(survey.classify_setup(rows, 0x2000007, set()))
        self.assertEqual(survey.classify_setup(rows, 1, {0x12}), survey.Claim("fire", 0.3))
        tinted = table(claimed=({"setup": "0x2000007", "element": "lostlight", "tint": "#3CFF6E"},))
        self.assertEqual(survey.classify_setup(tinted, 0x2000007, {0x99}), survey.Claim("lostlight", 1.0))
        for bad in ({"setup": "0x2000007", "element": "void"}, {"setup": "7", "element": "blood"},
                    {"setup": "0x2000007", "element": "lostlight", "tint": "green"},
                    {"setup": "0x2000007", "element": "lostlight", "tint": None}):
            with self.subTest(bad), self.assertRaises(ValueError):
                table(claimed=(bad,))
        with self.assertRaises(ValueError):
            table(claimed=({"setup": "0x2000007", "element": "blood"}, {"setup": "0x2000007", "element": "fire"}))
        with self.assertRaises(ValueError):
            table(excluded=("0x2000007",), claimed=({"setup": "0x2000007", "element": "blood"},))
        with self.assertRaises(ValueError):
            survey.load_table(json.dumps({"schema": survey.SCHEMA, "emitters": [], "excluded_setups": [],
                                          "claimed_setups": {}}))

    def test_the_loader_rejects_what_the_runtime_rejects(self):
        for bad in ({"emitter": "0x10", "element": "void", "role": "core"},
                    {"emitter": "0x10", "element": "fire", "role": "aura"},
                    {"emitter": "10", "element": "fire", "role": "core"},
                    {"emitter": "0x12", "element": "fire", "role": "glow", "strength": 0},
                    {"emitter": "0x12", "element": "fire", "role": "glow", "strength": "low"},
                    {"emitter": "0x12", "element": "fire", "role": "glow"},
                    {"emitter": "0x10", "element": "quiddity", "role": "core", "tint": "blue"},
                    {"emitter": "0x10", "element": "quiddity", "role": "core", "tint": "#12345"},
                    {"emitter": "0x10", "element": "quiddity", "role": "core", "tint": None}):
            with self.subTest(bad), self.assertRaises(ValueError):
                table(bad)
        with self.assertRaises(ValueError):
            table({"emitter": "0x10", "element": "fire", "role": "core"},
                  {"emitter": "0x10", "element": "frost", "role": "core"})
        with self.assertRaises(ValueError):
            survey.load_table(json.dumps({"schema": survey.SCHEMA, "emitters": []}))
        tinted = table({"emitter": "0x10", "element": "quiddity", "role": "core", "tint": "#3a6BFF"})
        self.assertEqual(survey.classify_setup(tinted, 1, {0x10}), survey.Claim("quiddity", 1.0))

    def test_a_setups_emitters_are_described(self):
        def record(info, hook, **fields):
            base = {"emitter_info": info, "gfx": "0x01000001", "part_index": 0, "part_offset": [0, 0, hook, 1, 0, 0, 0],
                    "emitter_type": 1, "particle_type": 6, "birthrate": 0.1, "max_particles": 10, "lifespan": 1,
                    "offset_dir": [0, 1, 0], "min_offset": 0.1, "max_offset": 0.2, "a": [0, 0, 0], "min_a": 0,
                    "max_a": 0, "b": [0, 0, 0.1], "min_b": 1.3, "max_b": 3.5, "start_scale": 0.1, "final_scale": 0.1,
                    "scale_rand": 0.1, "start_trans": 0.2, "final_trans": 0.8, "trans_rand": 0.6}
            base.update(fields)
            return base
        meshes = {"0x01000001": {"tex": "0x06003BFB"}}
        # Two hooks of one emitter merge into one line; a per-metre emitter says how far it travels per particle.
        lines = survey.describe_setup([record("0x320009BF", 0.25), record("0x320009BF", 0.65),
                                       record("0x3200002A", 0.37, emitter_type=2, birthrate=0.025, particle_type=2),
                                       record("0x32000001", 0.1, emitter_type=3, birthrate=0.0),
                                       record("0x32000002", 0.1, emitter_type=0, initial_particles=4,
                                              part_index=0xFFFFFFFF)],
                                      meshes)
        self.assertEqual(len(lines), 4)
        self.assertIn("0x320009BF x2 at [part 0 (0, 0, 0.25), part 0 (0, 0, 0.65)] m: 10/s", lines[0])
        self.assertIn("explode", lines[0])
        self.assertIn("texture 0x06003BFB", lines[0])
        self.assertIn("1 per 2.5 cm moved", lines[1])
        self.assertIn("local velocity", lines[1])
        # Both bits: the per-second one wins, and a zero interval admits one a tick (ShouldEmit).
        self.assertIn("1 a tick", lines[2])
        self.assertIn("4 at start only", lines[3])
        self.assertIn("[root (0, 0, 0.1)]", lines[3])  # the exporter's no-part sentinel

    def test_textures_need_a_setup(self):
        with self.assertRaises(SystemExit):
            survey.main(["--textures", "sheet.png"])

    def test_the_shipped_table_loads(self):
        rows = survey.load_table(survey.TABLE.read_text(encoding="utf-8"))
        self.assertTrue(rows.emitters and rows.excluded)

    def test_the_shipped_registry_names_existing_assets(self):
        # Every element the registry lists has its system (and overlay and world system) saved in the project, so a new
        # entry with a typo in a path fails here rather than drawing retail in game.
        content = survey.REPO / "ue" / "Content"
        entries = json.loads(survey.REGISTRY.read_text(encoding="utf-8"))["elements"]
        self.assertIn("fire", survey.ELEMENTS)
        for entry in entries:
            for key in ("system", "overlay", "world_system"):
                if key in entry:
                    package = entry[key].split(".")[0]
                    self.assertTrue(package.startswith("/Game/"), entry[key])
                    asset = content / (package[len("/Game/"):] + ".uasset")
                    self.assertTrue(asset.is_file(), f"{entry['name']} {key}: {asset}")


if __name__ == "__main__":
    unittest.main()
