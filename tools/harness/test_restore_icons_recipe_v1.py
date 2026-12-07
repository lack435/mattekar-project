import unittest

# The recipe is a build-time content tool (numpy + Pillow, in tools/harness/requirements.txt);
# skip cleanly where they are not installed rather than fail to import.
try:
    import numpy as np
    from PIL import Image

    from tools.interface_art import restore_icons_v1 as recipe
    _HAVE_RECIPE_DEPS = True
except ImportError:
    _HAVE_RECIPE_DEPS = False


def solid(did_size, rgb, alpha):
    a = np.zeros((did_size, did_size, 4), np.uint8)
    a[:, :, 0], a[:, :, 1], a[:, :, 2] = rgb
    a[:, :, 3] = alpha
    return a


@unittest.skipUnless(_HAVE_RECIPE_DEPS, "numpy/Pillow unavailable (recipe is a build-time tool)")
class EpxRecipeTests(unittest.TestCase):
    def test_scale2x_doubles_and_keeps_flat_region(self):
        a = solid(4, (10, 20, 30), 255)
        out = recipe._scale2x(a)
        self.assertEqual(out.shape, (8, 8, 4))
        # a flat region must double without inventing new colours
        self.assertTrue(np.all(out[:, :, 0] == 10))

    def test_benefits_gate(self):
        self.assertTrue(recipe.benefits((32, 32), 128))
        self.assertTrue(recipe.benefits((64, 96), 128))
        self.assertFalse(recipe.benefits((128, 128), 128))
        self.assertFalse(recipe.benefits((256, 128), 128))

    def test_restore_hits_target_aspect_preserving(self):
        # square exact power-of-two: no resample path
        m = recipe.restore(Image.fromarray(solid(32, (200, 50, 50), 255), "RGBA"), 128)
        self.assertEqual(m.size, (128, 128))
        # non-square: max dim reaches target, aspect preserved
        src = np.zeros((16, 32, 4), np.uint8); src[:, :, 3] = 255
        m2 = recipe.restore(Image.fromarray(src, "RGBA"), 128)
        self.assertEqual(max(m2.size), 128)
        self.assertEqual(m2.size, (128, 64))

    def test_no_white_halo_on_transparent_white_contour(self):
        # Retail keys the icon contour to transparent WHITE: fully transparent pixels
        # carry RGB=255. A straight-alpha Lanczos downscale would bleed that white into
        # the semi-transparent silhouette edge (a bright halo). The premultiplied fit must
        # not. Use a black opaque disc on transparent-white, at a non-power-of-two size so
        # the Lanczos fit actually runs.
        n = 30
        yy, xx = np.mgrid[0:n, 0:n]
        r = np.sqrt((xx - (n - 1) / 2) ** 2 + (yy - (n - 1) / 2) ** 2)
        opaque = r <= 10
        a = np.zeros((n, n, 4), np.uint8)
        a[:, :, 0:3] = 255            # everything white in RGB (incl. transparent bg)
        a[opaque, 0:3] = 0            # black disc
        a[:, :, 3] = np.where(opaque, 255, 0).astype(np.uint8)
        master = np.asarray(recipe.restore(Image.fromarray(a, "RGBA"), 128))
        alpha = master[:, :, 3]
        edge = (alpha > 20) & (alpha < 235)   # semi-transparent silhouette edge
        self.assertTrue(edge.any(), "expected a resampled semi-transparent edge")
        edge_rgb_max = master[:, :, 0:3][edge].max()
        # With a white halo these edge pixels would trend toward 255; premultiplied
        # compositing keeps them near the black disc colour.
        self.assertLess(int(edge_rgb_max), 128,
                        f"transparent-white contour bled a halo (edge RGB max {edge_rgb_max})")

    def test_authoring_hash_is_stable_and_recipe_bound(self):
        src = b"\x01" * 32
        h1 = recipe.authoring_hash(src, 128)
        h2 = recipe.authoring_hash(src, 128)
        self.assertEqual(h1, h2)
        self.assertNotEqual(h1, recipe.authoring_hash(src, 256))


if __name__ == "__main__":
    unittest.main()
