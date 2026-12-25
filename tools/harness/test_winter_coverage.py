import json
import unittest

from tools.biome.town_index_v1 import Instance
from tools.seasons import town_dressing, winter_coverage as winter


class WinterCoverageTests(unittest.TestCase):
    def setUp(self):
        self.model = "0x01001234"
        self.rules = {"1234": winter.Rule("Village", "SM_Village", (-4, 4, -4, 4, 0, 7))}
        self.source = {"model": self.model, "at": [180, 70, 10], "part": "SM_Village"}
        self.rows = [
            dict(town="Village", landblock="0x4040", host=self.source, mount=[x, -4, 3],
                 meshes=["/Game/Trim.SM_Trim"]) for x in (-2, 2)]
        self.next = dict(model=self.model, pos=[9, 71, 11], rot=[0, 0, 0, 1],
                         placement_id=7, ordinal=0, portals=[])
        self.blocks = {
            "0x4040": {"buildings": [dict(self.next, pos=self.source["at"])]},
            "0x4140": {"buildings": [self.next]},
        }

    def generate(self, destinations=()):
        return winter.generate(self.rows, winter.district(self.rows), self.blocks,
                               {0x4140: destinations}, self.rules)

    def test_repeat_across_boundary_and_keep_authored_host(self):
        added = self.generate()
        self.assertEqual([r["landblock"] for r in added], ["0x4140", "0x4140"])
        self.assertEqual(added[0]["host"]["at"], [9, 71, 11])
        self.assertEqual(added[0]["mount"], [-2, -4, 3])
        original = json.dumps({"placements": self.rows}, indent=2)
        result = winter.render(original, self.rows, added)
        self.assertEqual(winter.render(result, self.rows, added), result)
        self.assertEqual(json.loads(result)["placements"][:2], self.rows)

    def test_default_fitting_does_not_extend_winter_district(self):
        district = winter.district(self.rows)
        self.rows.append(dict(self.rows[0], season="default", landblock="0x4140"))
        self.assertEqual(winter.district(self.rows), district)

    def test_dressing_checks_drop_and_span_on_rotated_host(self):
        # The pin clears the lintel. Only the short spray fits above the
        # rotated door, which intersects the outer edge of the corn.
        self.next["portals"] = [dict(center=[11.5, 75, 12.25], outward=[0, 1],
                                     bottom_z_m=11, height_m=2.5, width_m=.8)]
        row = dict(self.rows[0], mount=[-2, -4, 3.25], season="autumn",
                   meshes=["/Game/Trim.SM_HangingCorn"])
        self.assertTrue(winter.clear(self.next, row, ()))
        self.assertFalse(town_dressing.fits_doorways(self.next, row))
        row.update(season="spring", meshes=["/Game/Trim.SM_EaveSprig"])
        self.assertTrue(town_dressing.fits_doorways(self.next, row))

    def test_second_pass_spreads_hosts_and_respects_hand_fit(self):
        rows = []
        for block, data in self.blocks.items():
            building = data["buildings"][0]
            building["model"] = "0x01000830"
            host = dict(model=building["model"], at=building["pos"], part=winter.DETAIL)
            for x in (-2.64, 2.64):
                rows.append(dict(town="Village", landblock=block, host=host, mount=[x, -5.94, 3.32],
                                 meshes=["/Game/Trim.SM_VelvetBow"]))
        rows.append(dict(rows[0], season="spring", dissolve=True, meshes=["/Game/Trim.SM_DoorPosy"]))
        added = town_dressing.generate(rows, self.blocks, {})
        self.assertEqual(len(added), 3)
        self.assertEqual({r["landblock"] for r in added if r["season"] == "autumn"}, set(self.blocks))
        self.assertFalse(any(r["season"] == "spring" and r["landblock"] == "0x4040"
                             and r["mount"] == rows[0]["mount"] for r in added))
        self.assertTrue(all(r["dissolve"] and "light" not in r for r in added))

    def test_rotated_sign_door_and_cap_keep_group_together(self):
        sign = Instance("sign", 1, 1100, 7500, 1400, False, "Inn")
        self.assertEqual(self.generate([sign]), [])
        self.next["portals"] = [dict(center=[7, 75, 12.4], outward=[0, 1], width_m=2,
                                     height_m=2.8, bottom_z_m=11)]
        self.assertEqual(self.generate(), [])
        self.next["portals"].clear()
        self.rows.extend(dict(landblock="0x4140", model="0x02000001", at=[x, 3])
                         for x in range(winter.CAP - 1))
        self.assertEqual(self.generate(), [])

    def test_cottage_variants_stay_with_the_building(self):
        self.rules = {"0BC3": winter.RULES["0BC3"]}
        self.source.update(model="0x01000BC3", part="SM_Gable_timber")
        self.blocks["0x4040"]["buildings"][0]["model"] = self.source["model"]
        self.rows = [dict(self.rows[0], town="Plateau Village", meshes=[f"/Game/Trim.SM_{name}"],
                          mount=[x, -5.34, 3.32])
                     for x, name in [(0, "SmithSwag"), (-2, "VelvetBow"), (2, "VelvetBow")]]
        self.rows.append(dict(landblock="0x4040", meshes=["/Game/Trim.SM_SmithWreath"]))
        buildings = [dict(self.next, model=self.source["model"], pos=[10 + i * 20, 71, 11],
                          ordinal=i, placement_id=i) for i in range(8)]
        self.blocks["0x4140"]["buildings"] = buildings

        def street():
            results = {}
            for row in self.generate():
                results.setdefault(tuple(row["host"]["at"]), []).append(winter.piece(row))
            return {at: tuple(names) for at, names in results.items()}

        first = street()
        self.assertEqual(len(first), len(buildings))
        self.assertEqual(set(first.values()), {("SmithWreath",), ("SmithSwag", "VelvetBow", "VelvetBow")})
        buildings.reverse()
        self.assertEqual(street(), first)

    def test_gatehouse_before_wall_at_cap(self):
        self.rows = [dict(landblock="0x4140", model="0x02000001", at=[x, 3])
                     for x in range(winter.CAP - 1)]
        self.rules = {key: winter.RULES[key] for key in ("1124", "1130")}
        self.blocks = {"0x4040": {"buildings": []}, "0x4140": {"buildings": []}}
        for i, (key, name, mount) in enumerate([("1124", "SmithSwag", [-5.7, 1.76, 3.71]),
                                                ("1130", "SmithWreath", [0, 5.74, 4.06])]):
            model = "0x0100" + key
            host = dict(model=model, at=[12 + 24 * i, 84, 0], part="SM_"+key)
            self.rows.append(dict(town="Beach Fort", landblock="0x4040", host=host, mount=mount,
                                  meshes=[f"/Game/Trim.SM_{name}"]))
            for block in self.blocks.values():
                block["buildings"].append(dict(self.next, model=model, ordinal=i, pos=host["at"]))
        self.assertEqual([r["host"]["model"] for r in self.generate()], ["0x01001130"])

    def test_reject_wrong_part_bounds_or_missing_host(self):
        self.rows[0]["mount"][2] = 8
        with self.assertRaisesRegex(ValueError, "outside part bounds"):
            self.generate()
        self.blocks["0x4040"]["buildings"].clear()
        with self.assertRaisesRegex(ValueError, "missing or ambiguous"):
            self.generate()
