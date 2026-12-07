"""Tundra refresh consumes changed inputs and preserves the last complete tier."""
import base64
import io
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import numpy as np
from PIL import Image

from tools.biome import tundra_tier as tier


class TundraTierTests(unittest.TestCase):
    def test_painted_pages_share_edge_texels_and_place_cover_in_local_space(self):
        atlas = np.zeros((128, 256), np.uint8)
        atlas[:, :128] = 255
        atlas[:, 128:] = 32
        bounds = (0xA61A, 0xA71A)
        plants = {"A71A": {8: [[167*192+3.25, 26*192+48.5, 250., -.25, .125, 0., 1.5]]}}
        with patch.object(tier, "COVER_BOUNDS", bounds), patch(
                "tools.biome.tundra_cover_bake.bake_cover", return_value=(plants, atlas)):
            pages = tier.cover_pages(Path("."))
        first, second = (np.asarray(Image.open(io.BytesIO(pages[word][0]))) for word in bounds)
        np.testing.assert_array_equal(first[:, -2:], second[:, :2])
        self.assertEqual(tier.COVER.unpack(pages[bounds[1]][1]), (8, 650, 9700, 25000., -1024, 512, 0, 6144))
        self.assertEqual(tier.PAGE.unpack_from(tier.encode([], pages))[-1], 0)

    def test_refresh_reuses_valid_output_and_replaces_stale_or_damaged_pages(self):
        png = io.BytesIO()
        Image.new("RGB", (128, 128)).save(png, format="PNG")
        page = dict(landblock=0xA728, ground=dict(origin_scale_cm=[10, 20],
                    png=base64.b64encode(png.getvalue()).decode("ascii")),
                    pieces=[dict(mesh=tier.MESHES[0], absolute_cm=[167*19200+30, -40*19200-45, 750],
                                 forward=[1, 0, 0], up=[0, 0, 1], scale=1)])
        with TemporaryDirectory() as name, patch.object(tier, "cover_pages", return_value={}), patch(
                "tools.map.p0_spike.TerrainWorld", return_value=None), patch(
                "tools.biome.tundra_slate_bake.world_fields", return_value=([0xA728], [], None, None)), patch(
                "tools.biome.tundra_outcrop_region.fitted_features_for_words",
                return_value=[page]) as fit:
            root = Path(name)
            for source in tier.WORLD_INPUTS:
                (root / source).write_bytes(b"first")
            target = root / "tier/outcrops.actu"
            tier.refresh(root, target)
            original = target.read_bytes()
            self.assertEqual(tier.PIECE.unpack_from(original, len(original)-tier.PIECE.size),
                             (0, 30, -45, 750, 1, 0, 0, 0, 0, 1, 1))
            tier.refresh(root, target)
            fit.assert_called_once()
            target.write_bytes(original[:-1])
            tier.refresh(root, target)
            self.assertEqual(target.read_bytes(), original)
            (root / tier.WORLD_INPUTS[0]).write_bytes(b"changed terrain")
            fit.side_effect = ValueError("missing footprint")
            with self.assertRaisesRegex(ValueError, "missing footprint"):
                tier.refresh(root, target)
            self.assertEqual(target.read_bytes(), original)
            self.assertFalse(tier.current(target, tier.source_identity(root)))
            fit.side_effect = None
            fit.return_value = []
            tier.refresh(root, target)
            self.assertTrue(tier.current(target, tier.source_identity(root)))
            self.assertEqual(target.stat().st_size, tier.HEADER.size)

    def test_world_edge_padding_repeats_nearest_boundary_texel(self):
        from tools.biome import tundra_cover_bake as cover

        tile = np.zeros((4, 4), np.uint8)
        tile[0, 0] = 255  # southwest corner
        tile[0, 3] = 64   # southeast corner
        tile[3, 0] = 128  # northwest corner
        with patch.object(cover, "_tile_for_block", return_value=None):
            padded = np.asarray(Image.open(io.BytesIO(
                cover._padded_tile_png(0, 0, tile, None, None, None)
            )))[:, :, 0]
        # Out-of-world west (col 0) and south (row 0) repeat the nearest tile edge, not the opposite edge.
        self.assertEqual(int(padded[1, 0]), int(padded[1, 1]))
        self.assertEqual(int(padded[0, 1]), int(padded[1, 1]))
        self.assertEqual(int(padded[0, 0]), int(padded[1, 1]))
        # In-world east (col 5) and north (row 5) with no painted neighbor stay 0.
        self.assertEqual(int(padded[1, 5]), 0)
        self.assertEqual(int(padded[5, 1]), 0)
