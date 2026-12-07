import math
import unittest
from unittest.mock import patch

from tools.biome import volcanic_wall_v1 as wall, production_v1 as production
from tools.biome import contracts_v1 as contracts
from tools.biome import volcanic_wall_clusters as clusters


class VolcanicWallFitTests(unittest.TestCase):
    def fit(self, scale=.9, gap=0, asset='shelf', burial=4, visible_relief=False):
        word = 0xB9F1
        gx, gy = 0xB9*19200+9600, 0xF1*19200+9600
        with patch.object(production, '_terrain_gradient', return_value=(2400,0)), \
             patch.object(production, '_position_height', return_value=10000), \
             patch.object(production, '_wrapped_position_height',
                          side_effect=lambda blocks,w,x,y: 10000+x-9600+gap):
            return wall.fitted_sample({word:object()},gx,gy,(scale,scale,scale),.4,
                                      wall.mesh_vertices(asset),burial,visible_relief=visible_relief)

    def test_exact_plane_fit_is_repeatable_and_shallow(self):
        row = self.fit()
        self.assertIsNotNone(row)
        self.assertEqual(row,self.fit())
        self.assertGreater(row['max_projection_cm'],20)
        self.assertLessEqual(row['max_projection_cm'],wall.MAX_PROJECTION_CM)

    def test_oversized_and_floating_shelves_are_rejected(self):
        self.assertIsNone(self.fit(scale=2))
        self.assertIsNone(self.fit(gap=-80))

    def test_burial_reduces_relief_and_rejects_hidden_geometry(self):
        for asset in ('shelf','split','ribbon','crown'):
            with self.subTest(asset=asset):
                shallow = self.fit(asset=asset,burial=10)
                deep = self.fit(asset=asset,burial=16)
                self.assertIsNotNone(shallow)
                self.assertIsNotNone(deep)
                # The terrain probe rounds horizontal coordinates to whole centimeters.
                self.assertAlmostEqual(shallow['max_projection_cm']-deep['max_projection_cm'],6,delta=1)
                self.assertIsNone(self.fit(asset=asset,burial=40))

    def test_local_yaw_preserves_surface_normal(self):
        pitch,roll=math.atan2(2400,2400),math.atan2(1200,math.hypot(2400,2400))
        normal=wall.rotate((0,0,1),pitch,roll,.9)
        self.assertAlmostEqual(sum(value*value for value in normal),1)
        self.assertAlmostEqual(normal[0]+normal[2],0)
        self.assertAlmostEqual(-normal[1]+normal[2]*.5,0)

    def test_production_burial_preserves_visible_thickness(self):
        for asset in wall.ASSETS:
            with self.subTest(asset=asset):
                old = self.fit(scale=.65,asset=asset,burial=16)
                row = self.fit(scale=.65,asset=asset,burial=16,visible_relief=True)
                self.assertIsNotNone(row)
                self.assertGreater(row['max_projection_cm'],(old['max_projection_cm'] if old else 2)+8)
                self.assertGreaterEqual(row['max_projection_cm'],wall.MIN_PROJECTION_CM)
                self.assertLessEqual(row['max_projection_cm'],wall.MAX_PROJECTION_CM)
        self.assertIsNone(self.fit(scale=.2,visible_relief=True))
        # Thick pieces can be buried further without enlarging the permitted silhouette.
        row = self.fit(scale=2,visible_relief=True)
        self.assertIsNotNone(row)
        self.assertAlmostEqual(row['max_projection_cm'],wall.TARGET_PROJECTION_CM,delta=1)

    def test_streamed_rows_preserve_fit_and_honor_clearance(self):
        sample = self.fit(burial=12)
        sample.update(asset='shelf', uniform_scale=.9)
        word = sample['landblock']
        x = round(sample['position'][0])-(word>>8)*19200
        y = round(-sample['position'][1])-(word&255)*19200
        cell = production.CellState(x//2400,y//2400,'profile/obsidian',0,0)
        cells = {(word,x//2400,y//2400):cell}
        keys = {'profile/obsidian':0,'species/volcanic-wall-shelf':1}
        bake = lambda mask=0: wall.build_rows(None,cells,mask,keys,word,[sample])
        rows = bake()
        self.assertEqual(rows,bake())
        self.assertEqual(len(rows),1)
        row = rows[0]
        self.assertEqual(row[11:14],[x,y,round(sample['position'][2])])
        self.assertAlmostEqual(row[14]/65536,.9,places=4)
        # Runtime reverses AC yaw; pitch and roll retain the fitted UE signs.
        self.assertAlmostEqual(-row[15]*360/32768,sample['yaw'],delta=.012)
        self.assertAlmostEqual(row[16]*360/32768,sample['pitch'],delta=.012)
        self.assertEqual(row[-1],production.PLACEMENT_FLAG_FINE_STATIC_CLEARANCE |
                         production.PLACEMENT_FLAG_REMASTERED_ONLY)
        self.assertEqual(bake(1<<((y//150)*128+x//150)),[])
        cell.exclusion_bits = 1<<contracts.MaskClass.ROAD
        self.assertEqual(bake(),[])

    def test_cluster_filter_removes_nested_repeats_without_moving_survivors(self):
        row=self.fit(visible_relief=True)
        row.update(asset='shelf',uniform_scale=.9)
        nearby=dict(row,position=[row['position'][0]+20,*row['position'][1:]])
        distant=dict(row,position=[row['position'][0]+4000,*row['position'][1:]])
        samples=[row,nearby,distant]
        result=clusters.refine(samples)
        self.assertEqual(result,clusters.refine(samples))
        self.assertEqual(len(result),2)
        self.assertIn(distant,result)
        self.assertTrue(all(any(r is original for original in samples) for r in result))

    def test_footprint_overlap_handles_partial_and_disjoint_joins(self):
        square=clusters.hull([(0,0),(10,0),(10,10),(0,10),(5,5)])
        overlap=[(5,0),(15,0),(15,10),(5,10)]
        self.assertEqual(clusters.area(clusters.intersection(square,overlap)),50)
        self.assertEqual(clusters.area(clusters.intersection(square,[(x+20,y) for x,y in overlap])),0)

    def test_cluster_filter_allows_mixed_shapes_more_overlap_than_repeats(self):
        row=dict(position=[3560000,-4630000,10000],pitch=0,roll=0,yaw=0,
                 scale=(1,1,1),asset='shelf')
        neighbor=dict(row,position=[3560005,-4630000,10000])
        with patch.object(wall,'mesh_vertices',return_value=[(0,0,0),(10,0,0),(10,10,0),(0,10,0)]):
            self.assertEqual(len(clusters.refine([row,neighbor])),1)
            self.assertEqual(len(clusters.refine([row,dict(neighbor,asset='crown')])),2)


if __name__=='__main__':
    unittest.main()
