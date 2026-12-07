import unittest

# The recipe is a build-time content tool (numpy + Pillow, in tools/harness/requirements.txt);
# skip cleanly where they are not installed rather than fail to import.
try:
    import numpy as np
    from PIL import Image

    from tools.world_art import restore_terrain_v1 as recipe
    _HAVE_RECIPE_DEPS = True
except ImportError:
    _HAVE_RECIPE_DEPS = False


def tile(size, rgb):
    a = np.zeros((size, size, 3), np.uint8)
    a[:, :, 0], a[:, :, 1], a[:, :, 2] = rgb
    return a


@unittest.skipUnless(_HAVE_RECIPE_DEPS, "numpy/Pillow unavailable (recipe is a build-time tool)")
class TerrainRecipeTests(unittest.TestCase):
    def test_benefits_gate(self):
        self.assertTrue(recipe.benefits((128, 128), 512))
        self.assertTrue(recipe.benefits((256, 384), 512))
        self.assertFalse(recipe.benefits((512, 512), 512))
        self.assertFalse(recipe.benefits((1024, 512), 512))

    def test_restore_hits_target_aspect_preserving(self):
        m = recipe.restore(Image.fromarray(tile(128, (90, 110, 70)), "RGB"), 512)
        self.assertEqual(m.size, (512, 512))
        src = np.zeros((64, 128, 3), np.uint8)
        m2 = recipe.restore(Image.fromarray(src, "RGB"), 512)
        self.assertEqual(max(m2.size), 512)
        self.assertEqual(m2.size, (512, 256))

    def test_restore_is_deterministic(self):
        src = Image.fromarray(tile(96, (40, 80, 30)), "RGB")
        a = np.asarray(recipe.restore(src, 384))
        b = np.asarray(recipe.restore(src, 384))
        self.assertTrue(np.array_equal(a, b))

    def test_restore_flat_tile_stays_flat_and_seamless(self):
        # A flat ground tile must upscale without inventing colour and remain seamless
        # (opposite edges equal), since the material tiles it across the landscape.
        m = np.asarray(recipe.restore(
            Image.fromarray(tile(64, (50, 100, 60)), "RGB"), 256))
        self.assertTrue(np.all(m[:, :, 0] == 50))
        self.assertTrue(np.array_equal(m[0, :, :], m[-1, :, :]))
        self.assertTrue(np.array_equal(m[:, 0, :], m[:, -1, :]))

    def test_restore_nonflat_tile_stays_seamless(self):
        # The recipe must be roll-equivariant: because the material tiles the texture,
        # a horizontally-rolled source is the SAME tiling texture, so restoring it and
        # rolling back must reproduce restoring the original -- edges included. This holds
        # only because the unsharp runs in wrapped 3x3 space before the crop; a plain
        # post-crop unsharp clamps at the tile border and breaks equivariance there,
        # which is exactly the faint seam grid this test guards against. The source has a
        # sharp feature ON the edge (to expose clamping) and the shift is arbitrary.
        n, scale, shift = 64, 4, 20
        base = np.full((n, n, 3), 40, np.uint8)
        base[:, 0:3] = 220          # high-contrast feature straddling the wrap edge
        base[10:14, :] = 120
        direct = np.asarray(
            recipe.restore(Image.fromarray(base, "RGB"), n * scale)).astype(int)
        rolled = np.asarray(recipe.restore(
            Image.fromarray(np.roll(base, shift, axis=1), "RGB"), n * scale)).astype(int)
        rolled_back = np.roll(rolled, -shift * scale, axis=1)
        # Pixel-EXACT equivariance: wrapped pre-crop unsharp is perfectly roll-equivariant
        # on a periodic tile, so every pixel matches. (The old post-crop unsharp gave a
        # mean abs diff ~0.234, so a loose threshold would not have caught the regression.)
        self.assertEqual(int(np.abs(direct - rolled_back).max()), 0)


if __name__ == "__main__":
    unittest.main()
