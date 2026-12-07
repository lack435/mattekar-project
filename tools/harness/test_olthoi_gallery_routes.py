"""Geometry and attachment checks for the procedural chamber network."""
import unittest

from tools.world_art import olthoi_spine_fit as spine
from tools.world_art.olthoi_gallery_routes import GroundPlan
from tools.world_art.olthoi_gallery_route_cache import bind


def rectangle(x0, y0, x1, y1, z=0.):
    return dict(vertices=[(x0,y0,z),(x1,y0,z),(x1,y1,z),(x0,y1,z)],triangles=[0,2,1,0,3,2])


class GalleryRouteTests(unittest.TestCase):
    def test_a_route_crosses_the_doorway_on_a_shared_edge(self):
        surface=spine.Surfaces(minimum_z={})
        surface.append("left","floor",rectangle(0,0,1000,2000))
        surface.append("right","floor",rectangle(1000,0,2000,2000))
        aperture=[((1000,1250),(1000,1650))]
        plan=GroundPlan(surface,"floor",{"left":{"right"},"right":{"left"}},
                        {("left","right"):aperture,("right","left"):aperture})
        runs,ends=plan.routes([(300.,300.),(1700.,300.)],14.)
        self.assertEqual(len(runs),1)
        self.assertEqual(len(ends),2)
        crossings=[(a,b) for a,b in zip(runs[0],runs[0][1:]) if a[2]!=b[2]]
        self.assertEqual(len(crossings),1)
        self.assertTrue(all(1245<=p[1]<=1655 for p,_,_ in crossings[0]))

    def test_repeated_route_uses_its_own_room_and_tunnel(self):
        cells,records={},[]
        spec=dict(pieces=[dict(offset=12,size=30)])
        for block in (1,2):
            a,b=[block<<16|i for i in (256,258)]
            cells[str(a)]=dict(record=15)
            data=({block:{b:dict(shape=123)}},{b:(123,[20])},{},{},{b:[(2,a)]})
            bind([(0,spec),(1,spec)],[dict(cell=hex(a)),dict(cell=hex(b))],[a],data,cells,records)
            self.assertEqual(cells[str(a)]["record"],15)
            self.assertEqual(records[cells[str(a)]["routes"][0]]["route_hosts"],[256])
            self.assertEqual(cells[str(b)]["neighbors"],[256])
        self.assertEqual(len(records),4)

    def test_three_mouths_join_the_same_trunk_around_a_hole(self):
        surface=spine.Surfaces(minimum_z={})
        for box in ((0,0,2000,600),(0,600,700,1400),(1300,600,2000,1400),(0,1400,2000,2000)):
            surface.append("bay","floor",rectangle(*box))
        mouths=[(100.,1000.),(1900.,1000.),(1000.,1900.)]
        plan=GroundPlan(surface,"floor",{})
        branches,joined=plan.routes(mouths,14.)
        self.assertEqual(len(branches),2)
        self.assertTrue(set(mouths)<=joined)
        self.assertIn(branches[1][-1][0], [hit[0] for hit in branches[0]])
        for branch in branches:
            for (x,y,_),_,_ in branch:
                self.assertFalse(700<x<1300 and 600<y<1400)

    def test_overlapping_levels_do_not_join_across_a_drop(self):
        surface=spine.Surfaces(minimum_z={})
        surface.append("lower","floor",rectangle(0,0,1000,1000,-800))
        surface.append("upper","floor",rectangle(1000,0,2000,1000))
        plan=GroundPlan(surface,"floor",{"upper":{"lower"},"lower":{"upper"}})
        routes,_=plan.routes([(100.,300.),(1900.,300.)],14.)
        self.assertEqual(len(routes),1)
        self.assertTrue(all(len({c for _,_,c in route})==1 for route in routes))
