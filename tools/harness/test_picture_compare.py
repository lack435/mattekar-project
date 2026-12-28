"""stack/picture_compare.py on small pictures the test makes: the numbers, the noise reference,
masks, 16 bit, set pairing and the refusals."""
import json
import pathlib
import sys
import tempfile
import unittest
import unittest.mock

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "stack"))
import picture_compare as pc  # noqa: E402


class PictureCompareTests(unittest.TestCase):
    def setUp(self):
        self.folder = pathlib.Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.base = np.full((20, 40, 3), 100, dtype=np.uint8)

    def save(self, name, values, **options):
        path = self.folder / name
        Image.fromarray(values).save(path, **options)
        return path

    def test_identical_pictures_report_no_difference(self):
        a, b = self.save("a.png", self.base), self.save("b.png", self.base)
        pair = pc.compare(str(a), str(b))["pairs"][0]
        self.assertEqual(pair["diff"]["any"], {"max": 0, "above_0_pct": 0.0, "above_2_pct": 0.0, "mean": 0.0})
        self.assertIsNone(pair["largest_at"])
        self.assertIsNone(pair["box_above_2"])

    def test_one_changed_pixel_gives_its_value_and_place(self):
        changed = self.base.copy()
        changed[5, 30, 1] = 107
        out = self.folder / "out"
        pair = pc.compare(str(self.save("a.png", self.base)), str(self.save("b.png", changed)),
                          out_dir=out)["pairs"][0]
        self.assertEqual(pair["diff"]["G"]["max"], 7)
        self.assertEqual(pair["diff"]["R"]["max"], 0)
        self.assertEqual(pair["diff"]["G"]["above_0_pct"], round(100 / 800, 4))
        self.assertEqual(pair["largest_at"], [30, 5])
        self.assertEqual(pair["box_above_2"], [30, 5, 31, 6])
        with Image.open(pair["files"]["diff"]) as diff, Image.open(pair["files"]["side_by_side"]) as side:
            self.assertEqual(diff.getpixel((30, 5)), (0, 56, 0))
            self.assertEqual(side.size, (120, 20))

    def test_masked_region_and_crop_leave_their_changes_out(self):
        changed = self.base.copy()
        changed[0:4, 0:6] = 255   # a clock in the corner
        changed[10, 20] = 103
        a, b = str(self.save("a.png", self.base)), str(self.save("b.png", changed))
        masked = pc.compare(a, b, masks=["0,0,6,4"])["pairs"][0]
        self.assertEqual(masked["diff"]["any"]["max"], 3)
        self.assertEqual(masked["compared"]["pixels"], 800 - 24)
        self.assertEqual(masked["box_above_2"], [20, 10, 21, 11])
        cropped = pc.compare(a, b, crop=[10, 5, 20, 10])["pairs"][0]
        self.assertEqual(cropped["largest_at"], [20, 10])
        self.assertEqual(cropped["compared"]["pixels"], 200)

    def test_again_reports_the_noise_beside_the_result(self):
        noisy, changed = self.base.copy(), self.base.copy()
        noisy[1, 1] = 101
        changed[2:4, 2:4] = 120
        pair = pc.compare(str(self.save("old.png", self.base)), str(self.save("new.png", changed)),
                          str(self.save("again.png", noisy)))["pairs"][0]
        self.assertEqual(pair["noise"]["any"]["max"], 1)
        self.assertEqual(pair["diff"]["any"]["max"], 20)
        self.assertIn("noise: R max 1", pair["summary"])

    def test_sixteen_bit_differences_are_in_eight_bit_units(self):
        before = np.full((8, 8), 30000, dtype=np.uint16)
        after = before.copy()
        after[3, 4] += 257 * 3   # 3 of 255
        after[0, 0] += 100       # under one 8-bit step, still above 0
        pair = pc.compare(str(self.save("a.png", before)), str(self.save("b.png", after)))["pairs"][0]
        self.assertEqual(list(pair["diff"]), ["L"])
        self.assertAlmostEqual(pair["diff"]["L"]["max"], 3.0, places=3)
        self.assertEqual(pair["diff"]["L"]["above_0_pct"], round(200 / 64, 4))
        self.assertEqual(pair["diff"]["L"]["above_2_pct"], round(100 / 64, 4))

    def test_alpha_and_jpeg_are_named_in_the_notes(self):
        rgba = np.dstack([self.base, np.full((20, 40), 255, np.uint8)])
        pair = pc.compare(str(self.save("a.png", rgba)), str(self.save("b.png", rgba)))["pairs"][0]
        self.assertIn("alpha ignored", pair["notes"])
        jpeg = pc.compare(str(self.save("a.jpg", self.base)), str(self.save("b.jpg", self.base)))["pairs"][0]
        self.assertTrue(any("JPEG" in note for note in jpeg["notes"]))

    def test_sets_pair_by_folder_name_and_by_pattern(self):
        for side in ("old", "new"):
            (self.folder / side).mkdir()
            for name in ("lit", "BaseColor"):
                self.save(f"{side}/{name}.png", self.base)
                self.save(f"spot_{side}_{name}.png", self.base)
        by_folder = pc.compare(str(self.folder / "old"), str(self.folder / "new"))
        self.assertEqual([pair["name"] for pair in by_folder["pairs"]], ["BaseColor.png", "lit.png"])
        by_pattern = pc.compare(str(self.folder / "spot_old_*.png"), str(self.folder / "spot_new_*.png"))
        self.assertEqual([pair["name"] for pair in by_pattern["pairs"]], ["BaseColor", "lit"])

    def test_one_changed_pixel_of_many_is_not_reported_as_zero(self):
        large = np.zeros((1200, 1800), dtype=np.uint8)
        changed = large.copy()
        changed[600, 900] = 5
        pair = pc.compare(str(self.save("a.png", large)), str(self.save("b.png", changed)))["pairs"][0]
        self.assertGreater(pair["diff"]["L"]["above_2_pct"], 0)
        self.assertGreater(pair["diff"]["L"]["mean"], 0)
        self.assertIn(">0 <0.0001% >2 <0.0001% mean <0.0001", pair["summary"])

    def test_a_pattern_in_a_folder_with_brackets_pairs_literally(self):
        (self.folder / "[shots]").mkdir()
        for side in ("old", "new"):
            self.save(f"[shots]/{side}_lit.png", self.base)
        folder = self.folder / "[shots]"
        pairs = pc.compare(str(folder / "old_*.png"), str(folder / "new_*.png"))["pairs"]
        self.assertEqual([pair["name"] for pair in pairs], ["lit"])

    def test_names_that_would_share_an_output_file_are_refused(self):
        for side in ("old", "new"):
            for name in ("shot A", "shot+a"):
                self.save(f"{side}_{name}.png", self.base)
        old, new = str(self.folder / "old_*.png"), str(self.folder / "new_*.png")
        self.assertEqual(len(pc.compare(old, new)["pairs"]), 2)
        with self.assertRaisesRegex(pc.PictureCompareError, "same name"):
            pc.compare(old, new, out_dir=self.folder / "out")
        self.assertFalse((self.folder / "out").exists())

    def test_refusals_say_why(self):
        a = str(self.save("a.png", self.base))
        small = str(self.save("small.png", self.base[:10]))
        with self.assertRaisesRegex(pc.PictureCompareError, "different sizes"):
            pc.compare(a, small)
        with self.assertRaisesRegex(pc.PictureCompareError, "no such file"):
            pc.compare(a, str(self.folder / "missing.png"))
        (self.folder / "junk.png").write_bytes(b"not a picture")
        with self.assertRaisesRegex(pc.PictureCompareError, "unreadable"):
            pc.compare(a, str(self.folder / "junk.png"))
        for side in ("old", "new"):
            (self.folder / side).mkdir()
            self.save(f"{side}/lit.png", self.base)
        self.save("old/WorldNormal.png", self.base)
        with self.assertRaisesRegex(pc.PictureCompareError, "unpaired names: .*lacks WorldNormal.png"):
            pc.compare(str(self.folder / "old"), str(self.folder / "new"))

    def test_command_line_prints_a_line_a_pair_and_fails_on_a_refusal(self):
        changed = self.base.copy()
        changed[0, 0] = 0
        a, b = str(self.save("a.png", self.base)), str(self.save("b.png", changed))
        with unittest.mock.patch("sys.stdout") as stdout:
            self.assertEqual(pc.main([a, b, "--json"]), 0)
        printed = "".join(call.args[0] for call in stdout.write.call_args_list)
        self.assertEqual(json.loads(printed)["pairs"][0]["diff"]["any"]["max"], 100)
        with unittest.mock.patch("sys.stderr"):
            self.assertEqual(pc.main([a, str(self.save("small.png", self.base[:5]))]), 1)


if __name__ == "__main__":
    unittest.main()
