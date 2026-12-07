import json
import tempfile
import unittest
from pathlib import Path

try:
    import numpy as np
    from PIL import Image
    from tools.effects import restore_particle_sources_v1 as recipe
    _HAVE_DEPS = True
except ImportError:
    _HAVE_DEPS = False


@unittest.skipUnless(_HAVE_DEPS, "numpy/Pillow unavailable (recipe is a build-time tool)")
class RestoreParticleSourcesTests(unittest.TestCase):
    def test_source_texture_path_accepts_export_filename_variants(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            did = 0x06003AB4
            for name in ("06003AB4.jpg", "06003AB4_clip.png", "06003AB4.png"):
                path = root / name
                path.write_bytes(b"source")
                self.assertEqual(recipe.source_texture_path(root, did), path)
                path.unlink()

    def test_restore_is_deterministic_and_preserves_linear_energy(self):
        source = np.zeros((32, 32, 4), dtype=np.uint8)
        source[:, :, 3] = 255
        source[12:20, :, 0] = 190
        source[:, 14:18, 2] = 230
        image = Image.fromarray(source, "RGBA")
        a = recipe.restore(image, 128)
        b = recipe.restore(image, 128)
        self.assertTrue(np.array_equal(np.asarray(a), np.asarray(b)))
        self.assertEqual(a.size, (128, 128))
        before = recipe.linear_means(image)
        after = recipe.linear_means(a)
        for expected, actual in zip(before, after):
            self.assertAlmostEqual(expected, actual, delta=5e-4)

    def test_generate_pins_gfx_texture_identity_and_additive_blend(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            textures = root / "textures"
            textures.mkdir()
            meshes = {}
            for gfx, texture in recipe.PARTICLES:
                key = f"0x{gfx:08X}"
                meshes[key] = {
                    "tex": f"/Game/AcAssets/Particles/{texture:08X}.{texture:08X}",
                    "additive": True,
                }
                pixels = np.zeros((16, 16, 4), dtype=np.uint8)
                pixels[5:11, 5:11, :3] = (80, 140, 220)
                pixels[:, :, 3] = 255
                Image.fromarray(pixels, "RGBA").save(textures / f"{texture:08X}.png")
            particle_manifest = root / "particle_assets.json"
            particle_manifest.write_text(json.dumps({"meshes": meshes}), encoding="ascii")
            summary = recipe.generate(particle_manifest, textures, root / "out", 64)
            result = json.loads(summary.manifest_path.read_text(encoding="ascii"))
            self.assertEqual(result["particle_count"], 3)
            self.assertTrue(all(row["additive"] for row in result["particles"]))
            self.assertTrue(all(row["source_file"].endswith(".png")
                                for row in result["particles"]))
            self.assertTrue(all(row["linear_mean_max_abs_error"] < 5e-4
                                for row in result["particles"]))

    def test_generate_rejects_changed_medium(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            meshes = {}
            for gfx, texture in recipe.PARTICLES:
                meshes[f"0x{gfx:08X}"] = {
                    "tex": f"/Game/AcAssets/Particles/{texture:08X}.{texture:08X}",
                    "additive": gfx != recipe.PARTICLES[0][0],
                }
            manifest = root / "particle_assets.json"
            manifest.write_text(json.dumps({"meshes": meshes}), encoding="ascii")
            with self.assertRaisesRegex(recipe.RestoreParticleError, "identity/blend"):
                recipe.generate(manifest, root, root / "out", 64)


if __name__ == "__main__":
    unittest.main()
