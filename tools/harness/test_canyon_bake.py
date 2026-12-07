"""Regression coverage for drainage seams and production scenery exclusions."""
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
import json
from types import SimpleNamespace

try:
    import numpy as np
    from tools.biome.canyon_bake import channel_fields, placements, tile_fields
    from tools.biome.canyon_coast import shoreline_sampler, thin_shore_scenery
    from tools.biome.canyon_drainage import flow_network
    from tools.biome.canyon_preview import grass_exclusion, prepare
except ModuleNotFoundError as error:
    if error.name not in ('numpy', 'PIL'):
        raise
    np = None


@unittest.skipIf(np is None, 'canyon art bake requires NumPy and Pillow')
class CanyonBakeTests(unittest.TestCase):
    def test_shore_in_neighbor_block_fades_dry_bank_and_keeps_wash_stones(self):
        from tools.biome.family_v1 import WATER_TERRAIN_TYPES
        word = 0x118d
        water = min(WATER_TERRAIN_TYPES)
        def decode(key):
            terrain = water if key == word-256 else 1
            return bytes([terrain, terrain])*16384, bytes(32768)
        distances = shoreline_sampler(SimpleNamespace(resolution=128, decode=decode))(word)
        self.assertEqual(distances[64,0], 1.5)
        self.assertGreater(distances[64,40], 55.)
        row = [1.,1.,1.,0.,0]
        scenery = dict(plates=[row], grass=[], chip_patches=[], canyon_plants={'gold':[row]},
                       wash_gravel={'grass':[row], 'stones':[row]})
        thin_shore_scenery(word, scenery, np.zeros((128,128)))
        self.assertEqual(scenery['canyon_plants']['gold'], [])
        self.assertEqual(scenery['plates'], [])
        self.assertEqual(scenery['wash_gravel'], {'grass':[], 'stones':[row]})

    def test_canyon_grass_fades_on_steep_ground_within_its_footprint(self):
        banks = np.full((2,3,4),128,'u1')
        banks[0,:,0] = [128,199,227]  # Flat, 34 degrees, 51 degrees.
        banks[1,:,0] = 227
        weight = np.array([[255,255,255],[0,96,255]],'u1')
        south,north = np.frombuffer(grass_exclusion(banks,weight),'u1').reshape(2,3)
        self.assertEqual(south.tolist(),[0,96,255])
        self.assertEqual((north[0],north[2]),(0,255))
        self.assertTrue(0 < north[1] < 255)

    def test_chunk_samples_neighbor_without_fading_or_placing_it(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            west,east = 0x1077,0x1177
            for word,weight in ((west,191),(east,255)):
                x,y = divmod(word,256)
                chunk = root/f'{x//17*17:02x}{y//17*17:02x}'
                chunk.mkdir()
                color = np.zeros((128,128,4),'u1')
                np.savez(chunk/f'{word:04x}.npz',paint=color,banks=color,
                         weight=np.full((128,128),weight,'u1'),scenery=np.frombuffer(b'{}','u1'))
            grid = SimpleNamespace(grid=np.zeros((1000,160)))
            prepare(root,root/'view',grid,west,east,chunk=east,eligible={west,east})
            view = root/'view/Canyon1177'
            weights = np.frombuffer((view/'weight.bin').read_bytes(),'u1').reshape(128,256)
            self.assertTrue(np.all(weights[:,:128]==191))
            self.assertTrue(np.all(weights[:,128:]==255))
            self.assertEqual(json.loads((view/'scene.json').read_text())['landblocks'],[east])
            self.assertFalse((view/'1077.json').exists())

    def test_valley_routes_across_tiles_and_flat_plateau_stays_dry(self):
        y,x = np.indices((17,33))
        routes = flow_network(100.-.25*x+2.*abs(y-8),24.,(0.,0.),minimum_area=6000.)
        self.assertTrue(routes)
        grid = np.meshgrid(np.arange(240.,528.,1.5),np.arange(220.,172.,-1.5))
        whole = channel_fields(routes,*grid)[0]
        parts = [channel_fields(routes,grid[0][:,i:i+96],grid[1][:,i:i+96])[0] for i in (0,96)]
        np.testing.assert_array_equal(whole,np.hstack(parts))
        self.assertTrue(np.any((parts[0][:,-1]>.8) & (parts[1][:,0]>.8)))
        self.assertFalse(flow_network(np.ones_like(x),24.,(0.,0.),minimum_area=6000.))

    def test_complete_open_block_admits_scenery_and_occupied_block_excludes_it(self):
        word = 0x217d
        class Terrain:
            def sample(self,x,y):
                return np.zeros_like(x+y)
        # Dry soil, zero secondary weight, zero road alpha.
        control = SimpleNamespace(resolution=128,decode=lambda key:(bytes([1,1])*16384,bytes(32768)))
        masks = {}
        footprints = SimpleNamespace(fine_masks={128:masks})
        for occupied,expect_plants in ((0,True),((1<<16384)-1,False),(None,False)):
            masks.clear()
            if occupied is not None:
                masks[word]=occupied
            paint,banks,weight,allowed = tile_fields(Terrain(),[],word,control,footprints)
            self.assertTrue(weight.max()>0)
            scenery = placements(word,paint,banks,allowed)
            self.assertEqual(any(scenery['canyon_plants'].values()),expect_plants)
