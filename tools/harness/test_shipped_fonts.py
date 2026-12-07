"""The game's typefaces (ADR 0046 P2): runtime copies match their sources and ship licensed."""

import filecmp
import os
import tempfile
import unittest

from tools import brand_fonts
from tools import make_product_bundle

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def _repo(rel):
    return os.path.join(REPO, rel.replace("/", os.sep))


class ShippedFontTests(unittest.TestCase):
    def test_every_runtime_face_is_listed_with_its_licence(self):
        # A TTF dropped into the runtime directory ships in the game, so it must carry a
        # licence into the bundle; an entry without a file would ship a licence for nothing.
        shipped = sorted(name for name in os.listdir(_repo(brand_fonts.RUNTIME_FONT_DIR))
                         if name.lower().endswith((".ttf", ".otf")))
        self.assertEqual(shipped, sorted(brand_fonts.RUNTIME_FONTS))
        for licence in brand_fonts.shipped_licences():
            self.assertTrue(os.path.isfile(_repo(f"{brand_fonts.FONT_SOURCE_DIR}/{licence}")), licence)

    def test_runtime_copies_are_byte_identical_to_assets_fonts(self):
        for name in brand_fonts.copied_fonts():
            self.assertTrue(filecmp.cmp(_repo(f"{brand_fonts.FONT_SOURCE_DIR}/{name}"),
                                        _repo(f"{brand_fonts.RUNTIME_FONT_DIR}/{name}"), shallow=False),
                            f"{name}: rerun tools/make_brand_assets.py")

    def test_bundle_carries_notice_and_every_face_licence(self):
        with tempfile.TemporaryDirectory() as out:
            make_product_bundle._copy_licences(REPO, out)
            self.assertTrue(filecmp.cmp(_repo("NOTICE.md"), os.path.join(out, "NOTICE.md"), shallow=False))
            bundled = os.path.join(out, make_product_bundle.BUNDLED_FONT_LICENCE_DIR)
            self.assertEqual(sorted(os.listdir(bundled)), brand_fonts.shipped_licences())
            for licence in brand_fonts.shipped_licences():
                self.assertTrue(filecmp.cmp(_repo(f"{brand_fonts.FONT_SOURCE_DIR}/{licence}"),
                                            os.path.join(bundled, licence), shallow=False))


if __name__ == "__main__":
    unittest.main()
