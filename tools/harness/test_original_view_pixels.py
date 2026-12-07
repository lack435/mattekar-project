"""Exercise the stock-repeat mask used by the Original View sweep."""

from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from PIL import Image

from tools.harness.original_view_pixels import compare_stable


class OriginalViewPixelsTests(unittest.TestCase):
    def test_score_excludes_changing_stock_pixels_and_marks_empty_crops(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            reference = Image.new("RGB", (2, 2), (10, 10, 10))
            repeat = reference.copy()
            repeat.putpixel((0, 0), (70, 10, 10))
            native = reference.copy()
            native.putpixel((0, 0), (255, 255, 255))
            native.putpixel((1, 0), (70, 10, 10))
            for name, image in (("stock", reference), ("repeat", repeat), ("native", native)):
                image.save(root / f"{name}.png")

            scores = compare_stable(
                root / "stock.png", root / "repeat.png",
                {"native": root / "native.png", "retail_backed": root / "stock.png"},
                {"moving": (0, 0, 1, 1), "stable_detail": (1, 0, 2, 1)},
            )
            self.assertEqual(scores["frame"]["stable_pixels"], 3)
            self.assertEqual(scores["frame"]["stock_repeat_mae"], 5.0)
            self.assertAlmostEqual(scores["frame"]["candidate_mae"]["native"], 60 / 9)
            self.assertEqual(scores["frame"]["candidate_mae"]["retail_backed"], 0.0)
            self.assertIsNone(scores["moving"]["candidate_mae"]["native"])
            self.assertEqual(scores["stable_detail"]["candidate_mae"]["native"], 20.0)
