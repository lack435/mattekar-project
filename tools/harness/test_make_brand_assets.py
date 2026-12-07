import json
import os
import re
import tempfile
import unittest

# The brand build is a content tool (Pillow + fonttools + resvg-py, in tools/harness/requirements.txt);
# skip cleanly where they are not installed rather than fail to import.
try:
    from PIL import Image

    from tools import make_brand_assets as brand
    _HAVE_DEPS = True
except ImportError:
    _HAVE_DEPS = False


@unittest.skipUnless(_HAVE_DEPS, "Pillow/fonttools/resvg-py unavailable (brand build is a content tool)")
class BrandAssetTests(unittest.TestCase):
    def test_build_writes_every_player_facing_asset(self):
        with tempfile.TemporaryDirectory() as root:
            brand.write_all(root)
            for rel in ("ue/Build/Windows/Application.ico", "wizard/Assets/mattekar.ico"):
                with Image.open(os.path.join(root, rel)) as ico:
                    self.assertEqual(sorted(ico.ico.sizes()),
                                     [(s, s) for s in brand.ICO_SIZES])
            for rel in ("ue/Content/Splash/Splash.bmp", "ue/Content/Splash/EdSplash.bmp",
                        brand.SPLASH_RTX_BMP):
                with Image.open(os.path.join(root, rel)) as bmp:
                    self.assertEqual((bmp.format, bmp.size),
                                     ("BMP", (brand.SPLASH_W, brand.SPLASH_H)))
            for name in brand.brand_fonts.copied_fonts():
                with open(os.path.join(root, brand.brand_fonts.RUNTIME_FONT_DIR, name), "rb") as copy, \
                        open(os.path.join(brand.FONTS, name), "rb") as source:
                    self.assertEqual(copy.read(), source.read(), name)
            # The game's emblem: a clear square canvas with the creature on it, edges clear.
            with Image.open(os.path.join(root, brand.GAME_EMBLEM_PNG)) as emblem:
                self.assertEqual((emblem.format, emblem.mode, emblem.size),
                                 ("PNG", "RGBA", (brand.GAME_EMBLEM_PX, brand.GAME_EMBLEM_PX)))
                alpha = emblem.getchannel("A")
                self.assertGreater(alpha.getextrema()[1], 0)
                self.assertEqual(alpha.getpixel((0, 0)), 0)
                # The calibration's silhouette: the same shape, every visible pixel plain white,
                # so a tint paints one grey (#1961 part 2).
                with Image.open(os.path.join(root, brand.GAME_EMBLEM_MONO_PNG)) as mono:
                    self.assertEqual((mono.format, mono.mode, mono.size),
                                     ("PNG", "RGBA", emblem.size))
                    self.assertEqual(mono.getchannel("A").tobytes(), alpha.tobytes())
                    visible = [px[:3] for px in mono.getdata() if px[3] > 0]
                    self.assertTrue(visible)
                    self.assertEqual(set(visible), {(255, 255, 255)})

    def test_only_the_bundles_splash_claims_nvidia_rtx(self):
        # A clone may build without NVIDIA's optional plugins (#1809): the committed splashes
        # carry no NVIDIA mark, and the attributed one adds exactly the attribution.
        plain, attributed = brand.splash_svg(), brand.splash_svg(rtx=True)
        self.assertTrue(attributed.startswith(plain[:-len("</svg>\n")]))
        self.assertEqual(attributed.count("<path"), plain.count("<path") + 1)
        with tempfile.TemporaryDirectory() as root:
            brand.write_all(root)
            with open(os.path.join(root, "assets/brand/mattekar_splash.svg"), encoding="ascii") as f:
                self.assertEqual(f.read(), plain)
            with Image.open(os.path.join(root, "ue/Content/Splash/Splash.bmp")) as game, \
                    Image.open(os.path.join(root, brand.SPLASH_RTX_BMP)) as bundle:
                self.assertNotEqual(game.tobytes(), bundle.tobytes())

    # Mirror of the palette table and tints in assets/brand/README.md.
    README_PALETTE = {"snowfield": "#efe5cf", "fur": "#f6eedb", "hoof": "#2a2017",
                      "hide": "#5a4630", "horn": "#c9a86a", "eye": "#8e2a1e"}
    README_TINTS = {"fur_shade": "#d6c8a8", "hoof_sheen": "#6b6056", "eye_glint": "#e0662c"}

    def test_build_writes_the_palette_for_the_site_and_the_game(self):
        with tempfile.TemporaryDirectory() as root:
            brand.write_all(root)
            blobs = []
            for rel in brand.PALETTE_FILES:
                with open(os.path.join(root, rel), "rb") as f:
                    blobs.append(f.read())
        self.assertEqual(len(blobs), 2)
        self.assertEqual(blobs[0], blobs[1])
        blobs[0].decode("ascii")
        doc = json.loads(blobs[0])
        self.assertEqual((doc["schema"], doc["version"]), ("mattekar.brand.palette", 1))
        self.assertEqual({c["name"]: c["hex"] for c in doc["colors"]}, self.README_PALETTE)
        self.assertEqual({c["name"]: c["hex"] for c in doc["tints"]}, self.README_TINTS)
        self.assertTrue(all(c["role"] for c in doc["colors"] + doc["tints"]))

    def test_legacy_names_alias_the_palette(self):
        # The site's scripts/sync_brand.py imports these three by name.
        self.assertEqual(brand.VELLUM, brand.PALETTE["snowfield"][0])
        self.assertEqual(brand.INK, brand.PALETTE["hoof"][0])
        self.assertEqual(brand.HORN, brand.PALETTE["horn"][0])

    def test_small_icons_switch_to_the_monogram(self):
        # The traced emblem turns to mush at favicon sizes; the Mask M on its ink tile takes
        # over. From 48px up the emblem stays.
        emblem_marker = brand._emblem("three_quarter")[1][:40]
        small = brand.icon_svg(brand.SMALL_ICON)
        self.assertNotIn(emblem_marker, small)
        self.assertEqual(small, brand.monogram_svg(px=brand.SMALL_ICON))
        self.assertIn(f'fill="{brand.INK}"', small)
        self.assertIn(emblem_marker, brand.icon_svg(brand.SMALL_ICON + 16))

    def test_icon_eyes_land_on_whole_pixels(self):
        # Drawn almonds smudge at icon sizes, so each icon's eyes are its own whole pixels,
        # one apiece below 24px and 2x1 from there, mirrored about the centre.
        for px in (16, 24, 32):
            u = 256 / px
            svg = brand.icon_svg(px)
            boxes = [tuple(float(v) / u for v in m) for m in re.findall(
                r'<rect x="([\d.]+)" y="([\d.]+)" width="([\d.]+)" height="([\d.]+)" '
                rf'fill="{brand.GLINT}"/>', svg)]
            self.assertEqual(len(boxes), 2, px)
            for box in boxes:
                for v in box:
                    self.assertAlmostEqual(v, round(v), places=3, msg=(px, box))
            (lx, ly, lw, lh), (rx, ry, rw, rh) = boxes
            self.assertAlmostEqual(lw, 1 if px < 24 else 2, places=3)
            self.assertAlmostEqual(lh, 1, places=3)
            self.assertAlmostEqual(lx + lw, px - rx, places=3)
            self.assertAlmostEqual(ly, ry, places=3)

    def test_the_monogram_holds_at_16px(self):
        # The point of the Mask M: a bold light mark that still fills the tile at favicon size.
        hist = brand.render(brand.icon_svg(16), 16, 16).convert("L").histogram()
        light = sum(hist[129:]) / (16 * 16)
        self.assertGreater(light, 0.15)
        self.assertLess(light, 0.45)

    def test_the_monogram_is_mirror_symmetric(self):
        # Only the left half is drawn; the right is mirrored about the centre line.
        for data in brand.monogram_paths():
            nums = [float(n) for n in data.replace("M", " ").replace("C", " ").replace("L", " ")
                    .replace("Z", " ").split()]
            pts = list(zip(nums[::2], nums[1::2]))
            for x, y in pts:
                self.assertTrue(any(abs(256 - x - u) < 0.02 and abs(y - v) < 0.02 for u, v in pts),
                                (x, y))

    def test_monogram_eyes_are_painted_or_cut(self):
        # Ember eyes on the brand's own tile; one-colour marks cut them out instead.
        self.assertIn(f'fill="{brand.GLINT}"', brand.monogram_svg())
        ink = brand.monogram_svg(ground=None, fg=brand.INK, eye=None)
        self.assertIn('fill-rule="evenodd"', ink)
        self.assertEqual(ink.count('fill="'), 1)


if __name__ == "__main__":
    unittest.main()
