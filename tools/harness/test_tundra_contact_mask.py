"""Contact mask orientation and clipping around a fitted shelf."""
import base64
import io
import random
from types import SimpleNamespace
import unittest
from unittest.mock import patch

try:
    import numpy as np
    from PIL import Image
    from tools.biome import tundra_outcrop_trial as trial
except ModuleNotFoundError as error:
    if error.name not in ("numpy", "PIL"):
        raise
    raise unittest.SkipTest("The developer tundra bake needs NumPy and Pillow") from error


class TundraContactMaskTests(unittest.TestCase):
    def test_plants_use_downwind_edge_and_respect_exclusions(self):
        control = SimpleNamespace(resolution=128)
        start = np.array([1920., 3840.])
        center = start + 96
        wind = np.array([trial.WIND_EAST, trial.WIND_NORTH])
        # With the shelf laid across the wind, its leeward silhouette is
        # perpendicular to the direction in which every pocket should sit.
        tangent = np.array([-wind[1], wind[0]])
        shelf = dict(mesh=trial.MESH[9], absolute_cm=[center[0]*100, -center[1]*100, 0],
                     forward=[tangent[0], -tangent[1], 0], scale=1)
        heights = SimpleNamespace(sample=lambda x, y: 0.)
        ice = np.ones((128, 128))
        def grow(excluded):
            return trial.plant_pockets([shelf], start, heights, control, 0x0A14,
                                      ice, excluded, random.Random(27))
        with patch.object(trial.production, "_coverage_road_masked", return_value=False), \
                patch.object(trial.production, "_coverage_water_bank_masked", return_value=False):
            plants = grow(0)
            self.assertTrue(plants)
            for plant in plants:
                xy = np.array(plant["absolute_cm"][:2])*[.01, -.01]
                self.assertGreater(np.dot(xy-center, wind), 1)
            self.assertEqual(plants, grow(0))
            self.assertEqual(grow((1 << (128*128))-1), [])

    def test_rotated_shelf_stops_at_an_excluded_cell(self):
        control = SimpleNamespace(resolution=128)
        start = np.array([1920., 3840.])
        center = start + 96
        shelf = dict(mesh=trial.MESH[9], absolute_cm=[center[0]*100, -center[1]*100, 0],
                     forward=[0, -1, 0], scale=1)
        ice = np.ones((128, 128))

        def raster(footprint):
            data = trial.contact_mask([shelf], center, start, control, 0x0A14, ice, footprint)
            return np.asarray(Image.open(io.BytesIO(base64.b64decode(data["png"]))))[:, :, 0]

        with patch.object(trial.production, "_coverage_road_masked", return_value=False), \
                patch.object(trial.production, "_coverage_water_bank_masked", return_value=False):
            source = raster(0)
            # The positive-north control cell begins at the crop centre, and
            # spans six mask pixels (1.5 m). Its western neighbour remains ice-eligible.
            clipped = raster(1 << (64*128 + 64))
        self.assertGreater(source[78, 64], 0)
        self.assertEqual(source[64, 78], 0)
        self.assertTrue(np.all(source[64:70, 64:70] > 0))
        self.assertFalse(np.any(clipped[64:70, 64:70]))
        self.assertGreater(clipped[67, 60], 0)
