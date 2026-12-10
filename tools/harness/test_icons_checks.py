"""Remastered icon checks and corrections (tools/icons/checks.py, post.py, images.py) on synthetic icons."""
import tempfile
import unittest
from pathlib import Path
from unittest import mock

# The icon pipeline is a content tool (numpy + Pillow, in tools/harness/requirements.txt); skip cleanly
# where they are not installed rather than fail to import.
try:
    import numpy as np
    from PIL import Image, ImageDraw
    _HAVE_IMAGE_DEPS = True
except ImportError:
    _HAVE_IMAGE_DEPS = False
if _HAVE_IMAGE_DEPS:  # outside the guard: a broken project import must fail, not skip
    from tools.icons import checks, images, pipeline, post, sheet

_SKIP = unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')

KEYED_WHITE = (255, 255, 255, 0)  # retail's transparent pixels keep a white colour (datpipe white key)


def retail_icon(draw_shape, colour=(70, 90, 160, 255)):
    image = Image.new('RGBA', (32, 32), KEYED_WHITE)
    draw_shape(ImageDraw.Draw(image), colour)
    return image


def art(draw_shape, colour=(70, 90, 160, 255), size=1024):
    image = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    draw_shape(ImageDraw.Draw(image), colour, size / 32.0)
    return image


def ring(draw, colour, scale=1.0):
    draw.ellipse([4 * scale, 4 * scale, 28 * scale - 1, 28 * scale - 1], fill=colour)
    draw.ellipse([11 * scale, 11 * scale, 21 * scale - 1, 21 * scale - 1], fill=(0, 0, 0, 0))


def square(lo, hi):
    def draw_square(draw, colour, scale=1.0):
        draw.rectangle([lo * scale, lo * scale, hi * scale - 1, hi * scale - 1], fill=colour)
    return draw_square


@_SKIP
class HoleTest(unittest.TestCase):
    def test_a_rings_opening_is_found_and_matches_retail(self):
        holes = checks.openings(art(ring))
        self.assertTrue(holes[128, 128])
        self.assertFalse(holes[2, 2])  # outside the object is background, not an opening
        self.assertGreater(checks.hole_match(retail_icon(ring), holes), 0.9)

    def test_a_solid_object_and_a_speck_have_no_openings(self):
        self.assertFalse(checks.openings(art(square(4, 28))).any())
        speck = art(square(4, 28))
        ImageDraw.Draw(speck).rectangle([500, 500, 503, 503], fill=(0, 0, 0, 0))
        self.assertFalse(checks.openings(speck).any())

    def test_a_filled_in_opening_is_flagged(self):
        result = checks.report(retail_icon(ring), art(lambda d, c, s: d.ellipse([4 * s, 4 * s, 28 * s, 28 * s], fill=c)))
        self.assertEqual(result['hole_match'], 0.0)
        self.assertIn('holes', result['flags'])

    def test_pixels_between_the_dots_of_a_dithered_outline_are_not_openings(self):
        dotted = retail_icon(square(6, 26))
        pixels = dotted.load()
        for x in range(6, 26, 2):  # single clear pixels inside the edge, enclosed by the object
            pixels[x, 7] = KEYED_WHITE
        self.assertIsNone(checks.hole_match(dotted, checks.openings(art(square(6, 26)))))

    def test_an_effect_rims_an_openings_edge_and_leaves_its_centre_clear(self):
        # Retail draws an effect on its icons' one-pixel contour, inner edges too, never across an opening: a
        # ring's centre and a bow's D between limb and string show the backdrop (#3309).
        preview = np.asarray(sheet.effect_preview(art(ring), Image.new('RGBA', (32, 32), (255, 0, 0, 255)), 96))
        def effect(y, x):
            return preview[y, x, 3] > 200 and preview[y, x, 0] > 200 and preview[y, x, 2] < 50
        self.assertEqual(preview[48, 48, 3], 0)  # the opening's centre: clear
        self.assertTrue(effect(35, 48))          # just inside its edge
        self.assertTrue(effect(10, 48))          # just outside the ring
        self.assertEqual(preview[2, 2, 3], 0)    # far outside: clear


@_SKIP
class SpeckTest(unittest.TestCase):
    def test_detached_dark_specks_are_cleared_and_the_object_and_its_outline_kept(self):
        icon = retail_icon(square(10, 22))
        pixels = icon.load()
        black = (2, 1, 1, 255)
        pixels[3, 3] = black            # far from the object
        pixels[9, 9] = black            # meets the object's corner only, as an outline's dash does
        for x in range(12, 16):         # a dark outline sharing an edge with the object
            pixels[x, 9] = black
        cleared = checks.without_specks(icon)
        self.assertEqual(cleared.getpixel((3, 3))[3], 0)
        self.assertEqual(cleared.getpixel((9, 9))[3], 0)
        self.assertEqual([cleared.getpixel((x, 9)) for x in range(12, 16)], [black] * 4)
        self.assertEqual(cleared.getpixel((16, 16)), icon.getpixel((16, 16)))

    def test_a_dark_object_is_not_a_speck(self):
        dark = retail_icon(square(10, 22), (8, 8, 8, 255))  # all of it near-black, and larger than a speck
        self.assertEqual(checks.without_specks(dark).tobytes(), dark.tobytes())
        dot = retail_icon(square(15, 17), (8, 8, 8, 255))   # nothing but a speck: it is the icon
        self.assertEqual(checks.without_specks(dot).tobytes(), dot.tobytes())

    def test_references_are_rewritten_without_specks_even_over_an_earlier_one(self):
        speckled = retail_icon(square(10, 22))
        speckled.putpixel((1, 1), (2, 1, 1, 255))
        did = '0x06001415'
        with tempfile.TemporaryDirectory() as folder:
            refs = Path(folder)
            Image.new('RGBA', (8, 8), (0, 0, 0, 255)).save(refs / f'{did}.png')  # an earlier, stale reference
            with mock.patch.object(pipeline, 'REFS', refs), \
                    mock.patch.object(pipeline, 'STYLE_BOARD', refs / 'board.png'), \
                    mock.patch.object(pipeline, 'retail', lambda _: speckled.copy()):
                pipeline.write_references({'icons': [{'did': did}]})
            reference = Image.open(refs / f'{did}.png')
            board = Image.open(refs / 'board.png')
            scale = images.REFERENCE_SIZE // 32
            self.assertEqual(reference.size, (images.REFERENCE_SIZE,) * 2)
            self.assertEqual(reference.getpixel((scale + scale // 2,) * 2)[3], 0)   # where the speck was
            self.assertGreater(reference.getpixel((16 * scale,) * 2)[3], 200)         # the object
            cell = (images.BOARD_CELL - 32) / 32  # each board cell is the icon enlarged, inset 16 px
            self.assertEqual(board.getpixel((int(16 + 1.5 * cell),) * 2)[3], 0)

    def test_a_speck_near_the_edge_does_not_stretch_the_framing(self):
        retail = retail_icon(square(10, 22))
        retail.putpixel((1, 1), (2, 1, 1, 255))
        final, result = post.finalize(retail, art(square(2, 30)))
        self.assertTrue(any(step.startswith('reframed') for step in result['applied']))
        ys, xs = np.nonzero(np.asarray(final)[..., 3] >= 128)
        scale = post.OUTPUT_SIZE / 32
        self.assertGreaterEqual(xs.min(), 9 * scale)  # fitted to the square, not reaching for the speck
        self.assertNotIn('shape', result['flags'])


@_SKIP
class CorrectionTest(unittest.TestCase):
    def test_art_filling_more_of_the_tile_than_retail_is_reframed(self):
        retail = retail_icon(square(10, 22))
        final, result = post.finalize(retail, art(square(2, 30)))
        self.assertTrue(any(step.startswith('reframed') for step in result['applied']))
        self.assertGreater(result['silhouette'], 0.85)
        self.assertNotIn('framing', result['flags'])
        self.assertEqual(final.size, (post.OUTPUT_SIZE, post.OUTPUT_SIZE))

    def test_art_already_in_place_is_not_reframed(self):
        _, result = post.finalize(retail_icon(square(4, 28)), art(square(4, 28)))
        self.assertFalse(any(step.startswith('reframed') for step in result['applied']))

    def test_drifted_colour_is_pulled_back_and_close_colour_is_left_alone(self):
        retail = retail_icon(square(4, 28), (180, 140, 120, 255))
        _, drifted = post.finalize(retail, art(square(4, 28), (200, 70, 20, 255)))
        self.assertTrue(any(step.startswith('colour') for step in drifted['applied']))
        self.assertLess(drifted['colour_delta_e'], checks.COLOUR_LIMIT)
        _, close = post.finalize(retail, art(square(4, 28), (182, 141, 121, 255)))
        self.assertEqual(close['applied'], [])

    def test_vivid_art_brighter_than_retail_keeps_its_brightness_and_takes_retails_hue(self):
        # A bright fire over retail's dim, muddy one (#3161): moving lightness and chroma onto retail's dims it.
        retail = retail_icon(square(4, 28), (120, 50, 20, 255))
        concept = art(square(4, 28), (250, 150, 60, 255))
        final, result = post.finalize(retail, concept)
        self.assertTrue(any(step.startswith('colour hue') for step in result['applied']))
        before, after, target = (checks.mean_lab(image).mean(0) for image in (concept, final, retail))
        self.assertAlmostEqual(after[0], before[0], delta=2.0)  # lightness kept
        # chroma kept, less only what sRGB cannot show at that lightness and hue
        self.assertGreater(np.hypot(*after[1:]), 0.8 * np.hypot(*before[1:]))
        hue = np.degrees(np.arctan2(after[2], after[1]) - np.arctan2(target[2], target[1]))
        self.assertLess(abs(hue), 3.0)  # retail's hue

    def test_a_large_hue_turn_on_bright_art_keeps_its_lightness_and_lands_on_retails_hue(self):
        # Turned to retail's hue, this yellow-green is outside sRGB; clipping would dim it and miss the hue.
        retail = retail_icon(square(4, 28), (120, 50, 20, 255))
        concept = art(square(4, 28), (220, 255, 40, 255))
        final, _ = post.finalize(retail, concept)
        before, after, target = (checks.mean_lab(image).mean(0) for image in (concept, final, retail))
        self.assertAlmostEqual(after[0], before[0], delta=2.0)
        hue = np.degrees(np.arctan2(after[2], after[1]) - np.arctan2(target[2], target[1]))
        self.assertLess(abs(hue), 3.0)

    def test_muted_art_brighter_than_retail_is_still_darkened_onto_retail(self):
        retail = retail_icon(square(4, 28), (90, 70, 55, 255))
        _, result = post.finalize(retail, art(square(4, 28), (200, 185, 170, 255)))
        self.assertTrue(any(step.startswith('colour') and 'hue' not in step for step in result['applied']))
        self.assertLess(result['colour_delta_e'], checks.COLOUR_LIMIT)


    def test_colour_can_be_kept_for_an_icon_the_match_would_tint(self):
        retail = retail_icon(square(4, 28), (180, 140, 120, 255))
        final, kept = post.finalize(retail, art(square(4, 28), (200, 70, 20, 255)), match_colour=False)
        self.assertEqual(kept['applied'], ['colour kept'])
        self.assertIn('colour', kept['flags'])  # still reported, so a reviewer sees the difference
        self.assertEqual(final.getpixel((512, 512))[:3], (200, 70, 20))

    def test_non_square_art_keeps_its_proportions(self):
        wide = Image.new('RGBA', (1024, 512), (0, 0, 0, 0))
        ImageDraw.Draw(wide).rectangle([384, 128, 639, 383], fill=(70, 90, 160, 255))  # a square object
        final, _ = post.finalize(retail_icon(square(8, 24)), wide)
        ys, xs = np.nonzero(np.asarray(final)[..., 3] >= 128)
        self.assertAlmostEqual((np.ptp(xs) + 1) / (np.ptp(ys) + 1), 1.0, delta=0.05)

    def test_empty_art_is_refused(self):
        with self.assertRaises(ValueError):
            post.finalize(retail_icon(square(8, 24)), Image.new('RGBA', (1024, 1024), (0, 0, 0, 0)))

    def test_art_that_lost_its_transparent_background_is_refused(self):
        # A refine that did not ask to keep the background came back fully opaque.
        with self.assertRaisesRegex(ValueError, 'transparent background'):
            post.finalize(retail_icon(square(8, 24)), Image.new('RGBA', (1024, 1024), (200, 180, 120, 255)))
        speck = Image.new('RGBA', (1024, 1024), (200, 180, 120, 255))
        speck.putpixel((512, 512), (0, 0, 0, 0))  # one clear pixel does not make a transparent background
        with self.assertRaisesRegex(ValueError, 'transparent background'):
            post.finalize(retail_icon(square(8, 24)), speck)
        post.finalize(retail_icon(square(10, 22)), art(square(1, 31)))  # drawn far larger than retail: reframed
        opaque_retail = Image.new('RGBA', (32, 32), (90, 60, 30, 255))  # retail icons with no alpha load opaque
        post.finalize(opaque_retail, Image.new('RGBA', (1024, 1024), (90, 60, 30, 255)))


def skill_icon(size=20):
    """A retail skill icon (#7662): an orange sphere with a dark emblem in its middle, opaque on black."""
    image = Image.new('RGBA', (size, size), (0, 0, 0, 255))
    draw = ImageDraw.Draw(image)
    draw.ellipse([1, 1, size - 2, size - 2], fill=(220, 110, 20, 255))
    draw.rectangle([size // 2 - 2, size // 2 - 2, size // 2 + 1, size // 2 + 1], fill=(5, 5, 5, 255))
    return image


@_SKIP
class CharacterIconTest(unittest.TestCase):
    def test_the_black_ground_is_keyed_and_a_dark_emblem_inside_kept(self):
        keyed = np.asarray(images.clear_dark_surround(skill_icon()))
        self.assertEqual(keyed[0, 0, 3], 0)
        self.assertEqual(keyed[10, 10, 3], 255)  # the emblem: as dark, but the sphere closes it off from the edge
        self.assertEqual(keyed[10, 3, 3], 255)
        # An icon that is already keyed is left alone, its dark pixels at the edge included.
        keyed_item = retail_icon(square(0, 8), colour=(0, 0, 0, 255))
        self.assertEqual(images.clear_dark_surround(keyed_item).getpixel((0, 0))[3], 255)

    def test_a_skill_icon_is_judged_at_its_own_size(self):
        retail = images.clear_dark_surround(skill_icon())
        remaster = Image.new('RGBA', (1024, 1024), (0, 0, 0, 0))
        draw = ImageDraw.Draw(remaster)
        draw.ellipse([52, 52, 971, 971], fill=(225, 112, 25, 255))
        draw.rectangle([410, 410, 613, 613], fill=(10, 10, 10, 255))
        _, report = post.finalize(retail, remaster)
        self.assertEqual(report['flags'], [])
        self.assertGreater(report['silhouette'], 0.95)


def diagonal(offset=0, mirrored=False):
    """A thin staff from the lower left to the upper right (or the other diagonal), 1.5 retail pixels wide."""
    def draw_diagonal(draw, colour, scale=1.0):
        ends = [(4, 28), (28, 4)] if not mirrored else [(4, 4), (28, 28)]
        draw.line([((x + offset) * scale, y * scale) for x, y in ends], fill=colour, width=max(1, round(1.5 * scale)))
    return draw_diagonal


@_SKIP
class SilhouetteTest(unittest.TestCase):
    def test_a_thin_shape_one_pixel_off_still_matches(self):
        result = checks.report(retail_icon(diagonal()), art(diagonal(offset=1)))
        self.assertLess(checks.silhouette_iou(retail_icon(diagonal()), art(diagonal(offset=1))), 0.75)
        self.assertNotIn('shape', result['flags'])

    def test_a_diagonal_offset_matches_as_well_as_a_straight_one(self):
        # A one-pixel staircase moved one pixel across its own diagonal shares no edge with where it was, only
        # corners: "within a pixel" has to count diagonal neighbours, or this scores 0.
        def staircase(dx, dy):
            image = Image.new('RGBA', (32, 32), KEYED_WHITE)
            for i in range(4, 26):
                image.putpixel((i + dx, i + dy), (70, 90, 160, 255))
            return image
        straight = checks.silhouette(staircase(0, 0), staircase(1, 0))
        self.assertEqual(checks.silhouette(staircase(0, 0), staircase(1, -1)), straight)
        self.assertGreater(straight, checks.SILHOUETTE_FLOOR)

    def test_a_mirrored_shape_is_flagged(self):
        result = checks.report(retail_icon(diagonal()), art(diagonal(mirrored=True)))
        self.assertIn('shape', result['flags'])


@_SKIP
class StructureTest(unittest.TestCase):
    def test_an_icon_far_below_the_batch_median_is_singled_out(self):
        reports = {'a': {'structure': 0.8}, 'b': {'structure': 0.75}, 'c': {'structure': 0.7}, 'd': {'structure': 0.3}}
        self.assertEqual(checks.structure_outliers(reports), {'d'})
        self.assertEqual(checks.structure_outliers({'d': {'structure': 0.3}}), set())


@_SKIP
class ReferenceTest(unittest.TestCase):
    def test_soft_reference_does_not_bleed_the_keyed_white_into_edges(self):
        reference = np.asarray(images.soft_reference(retail_icon(square(8, 24), (120, 20, 20, 255))))
        visible = reference[..., 3] > 16
        self.assertEqual(reference.shape[:2], (images.REFERENCE_SIZE, images.REFERENCE_SIZE))
        self.assertLess(reference[..., 1][visible].max(), 60)  # no pale fringe from the hidden white


if __name__ == '__main__':
    unittest.main()
