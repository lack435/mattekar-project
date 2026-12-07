"""Exercise displayed wall seating and continuous bank-to-roof joins."""
import math
import runpy
import unittest

from tools.world_art import olthoi_patch_fit as fit
from tools.world_art import olthoi_spine_fit as spine
from tools.world_art import olthoi_wall_spine_fit as wall


def panel(y, bottom=0., top=300.):
    return dict(vertices=[(-100,y,bottom),(100,y,bottom),(100,y,top),(-100,y,top)],triangles=[0,2,1,0,3,2])


def route(height, radius, phase, form, reverse=False):
    result = dict(spec=dict(radius=radius),points=[((0.,100.,height),(0.,-1.,0.),"upper" if reverse else "lower")],rings={})
    for level,sides in enumerate((18,14,10,8)):
        ring = spine.empty()
        for side in range(sides):
            angle = math.tau*side/sides
            across,outward,colour = form["section"](radius,0.,angle,0.)
            ring["vertices"].append((across if reverse else -across,100.-outward,height))
            ring["uvs"].append((phase,.5+.48*math.sin(angle)))
            ring["colors"].append(colour)
        result["rings"][level] = ring
    return result


class OlthoiWallSpineFitTests(unittest.TestCase):
    def test_guide_uses_authored_height_and_returns_to_shared_ends(self):
        guide = [(0.,0.),(.1,.02),(.8,-.01),(1.,0.)]
        for height,shift in guide:
            self.assertAlmostEqual(wall.guide_offset(guide,height),shift)
        self.assertGreater(wall.guide_offset(guide,.05),0.)
        self.assertLess(wall.guide_offset(guide,.9),0.)

    def test_uses_visible_panel_and_excludes_distant_folds(self):
        field = wall.WallField((0,2),50.)
        field.add("distant",panel(0.),lambda p:p)
        field.add("shell",panel(100.),lambda p:p)
        field.add("displayed",panel(80.),lambda p:p)
        point,normal,owner = field.sample(0.,160.)
        self.assertEqual(owner,"displayed")
        self.assertAlmostEqual(point[1],80.)
        self.assertAlmostEqual(normal[1],-1.)

    def test_missing_wall_support_fails_instead_of_spanning_a_hole(self):
        field = wall.WallField((0,1),50.)
        field.add("lower",panel(100.,0.,100.),lambda p:p)
        field.add("upper",panel(100.,120.,300.),lambda p:p)
        with self.assertRaisesRegex(ValueError,"displayed support"):
            field.sample(0.,110.)

    @unittest.skipUnless((spine.SOURCE/"section.py").is_file(), "Authored spine source is absent in the source-only export")
    def test_shares_endpoint_and_cell_cut_rings_at_every_lod(self):
        form = runpy.run_path(str(spine.SOURCE/"section.py"))
        floor,crown = route(20.,10.,5.5,form),route(280.,15.,3.25,form,True)
        field = wall.WallField((0,1),50.)
        field.add("lower",panel(100.,0.,150.),lambda p:p)
        field.add("upper",panel(100.,150.,300.),lambda p:p)
        samples,distances,chunks = wall.route_samples(field,floor,crown,[(0,0),(1,0)],(200,200))
        self.assertEqual([owner for owner,_,_ in chunks],["lower","upper"])
        frame = spine.Frame((0,0,0),(1,0),(200,200))
        records = dict(lower=dict(position=(0,0,0),rotation=(1,0,0,0)),upper=dict(position=(0,0,1.5),rotation=(1,0,0,0)))
        for level,sides in enumerate((18,14,10,8)):
            meshes = []
            for cell,start,end in chunks:
                mesh = spine.empty()
                wall.append_chunk(mesh,records[cell],frame,field,dict(seed=0.),samples,distances,start,end,level,floor,crown,form["section"])
                mesh["vertices"] = [spine.world_point(records[cell],p) for p in mesh["vertices"]]
                volume = 0.
                for offset in range(0,len(mesh["triangles"]),3):
                    a,b,c = [mesh["vertices"][i] for i in mesh["triangles"][offset:offset+3]]
                    volume += fit.dot(a,fit.cross(c,b))/6.
                self.assertGreater(volume,0.)
                ring_u = [mesh["uvs"][i][0] for i in range(0,len(mesh["vertices"])-2,sides)]
                self.assertTrue(all(0.<b-a<5. for a,b in zip(ring_u,ring_u[1:])))
                meshes.append(mesh)
            def positions(points):
                return [tuple(round(v,6) for v in p) for p in points]
            self.assertEqual(positions(meshes[0]["vertices"][:sides]),positions(floor["rings"][level]["vertices"]))
            self.assertEqual(positions(meshes[0]["vertices"][-sides-2:-2]),positions(meshes[1]["vertices"][:sides]))
            ending = [crown["rings"][level]["vertices"][(-i)%sides] for i in range(sides)]
            self.assertEqual(positions(meshes[1]["vertices"][-sides-2:-2]),positions(ending))
            difference = meshes[1]["uvs"][-sides-2][0]-crown["rings"][level]["uvs"][0][0]
            self.assertAlmostEqual(difference,round(difference))


if __name__ == "__main__":
    unittest.main()
