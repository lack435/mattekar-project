"""Exercise native fit boundaries using synthetic geometry, without DAT inputs."""
import copy
import math
import struct
import unittest

from tools.world_art import envcell_profile, olthoi_patch_fit as fit
from tools.world_art.audition_olthoi_room import CORNER_PLANES, reusable_group


def row(name, border, finish=fit.GROUND, normal=(0,0,1), distance=0., position=(0,0,0), rotation=(1,0,0,0)):
    return dict(cell=name,surfaces=[hex(finish)],patches=[(0,normal,distance,border)],position=position,rotation=rotation)


def projected_area(data):
    total = 0.
    for index in range(0,len(data["triangles"]),3):
        a,b,c = [data["vertices"][i] for i in data["triangles"][index:index+3]]
        total += abs((b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]))*.5
    return total


class OlthoiPatchFitTests(unittest.TestCase):
    def test_floor_and_upright_vault_keep_both_uv_axes_at_large_coordinates(self):
        for finish,normal in ((fit.GROUND,(0,0,1)),(fit.ROOF,(-1,0,0))):
            with self.subTest(normal=normal):
                patch = fit.describe([row("face",[(0,0),(1,0),(1,1),(0,1)],finish,normal,
                                          position=(180,-210,-30))])[0]
                mesh = fit.build(patch,12.5,lambda *_:.5,[False]*4)
                packed = [struct.unpack("<2e",struct.pack("<2e",*uv)) for uv in mesh["uvs"]]
                self.assertLess(max(abs(v) for uv in mesh["uvs"] for v in uv),2.)
                for offset in range(0,len(mesh["triangles"]),3):
                    a,b,c = [packed[i] for i in mesh["triangles"][offset:offset+3]]
                    self.assertGreater(abs((b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0])),1e-8)

    def test_uv_rebasing_keeps_shared_edge_phase_and_relief(self):
        border = [(-5,-5),(5,-5),(5,5),(-5,5)]
        patches = fit.describe([row("left",border,position=(180,-210,0)),row("right",border,position=(190,-210,0))])
        def sample(_role,u,v):
            return .5+.2*math.sin(u*math.tau)*math.cos(v*math.tau)
        meshes = [fit.build(p,50,sample,fit.exposed_edges(p,patches)) for p in patches]
        edges = [{round(p[1],6):(p,uv) for p,uv in zip(m["vertices"],m["uvs"]) if abs(p[0]-x)<1e-6}
                 for m,x in zip(meshes,(500,-500))]
        self.assertEqual(set(edges[0]),set(edges[1]))
        for key in edges[0]:
            (a,uv_a),(b,uv_b) = edges[0][key],edges[1][key]
            self.assertAlmostEqual(a[2],b[2])
            for first,second in zip(uv_a,uv_b):
                self.assertAlmostEqual(first-second,round(first-second))

    def test_front_faces_point_into_floor_wall_and_crown(self):
        for finish,normal,distance in ((fit.GROUND,(0,0,1),0),(fit.WALL,(1,0,0),-5),(fit.ROOF,(0,0,-1),-3)):
            patch = fit.describe([row("face",[(0,0),(1,0),(1,1),(0,1)],finish,normal,distance)])[0]
            mesh = fit.build(patch,25,lambda *_:.5,[False]*4)
            expected = (normal[0],-normal[1],normal[2])
            for offset in range(0,len(mesh["triangles"]),3):
                a,b,c = [mesh["vertices"][i] for i in mesh["triangles"][offset:offset+3]]
                # Unreal computes its front normal from clockwise winding.
                inward = fit.cross(tuple(x-y for x,y in zip(c,a)),tuple(x-y for x,y in zip(b,a)))
                self.assertGreater(fit.dot(inward,expected),0.)

    def test_ring_preserves_hole_at_every_detail_level(self):
        borders = [((-2,-2),(2,-2),(2,-1),(-2,-1)),
                   ((-2,1),(2,1),(2,2),(-2,2)),
                   ((-2,-1),(-1,-1),(-1,1),(-2,1)),
                   ((1,-1),(2,-1),(2,1),(1,1))]
        patches = fit.describe([row(str(i),list(border)) for i,border in enumerate(borders)])
        for step in (12.5,25,50,100):
            generated = fit.combine([fit.build(p,step,lambda *_:.6,fit.exposed_edges(p,patches)) for p in patches])
            self.assertAlmostEqual(projected_area(generated),12*10000,places=5)
            for index in range(0,len(generated["triangles"]),3):
                points = [generated["vertices"][i] for i in generated["triangles"][index:index+3]]
                centre = [sum(p[a] for p in points)/3 for a in range(2)]
                self.assertFalse(abs(centre[0])<100 and abs(centre[1])<100)

    def test_coplanar_join_continues_relief_and_exposed_edge_tapers(self):
        patches = fit.describe([row("left",[(-2,-1),(0,-1),(0,1),(-2,1)]),row("right",[(0,-1),(2,-1),(2,1),(0,1)])])
        self.assertEqual(fit.exposed_edges(patches[0],patches),[True,False,True,True])
        left = fit.build(patches[0],25,lambda *_:1.,fit.exposed_edges(patches[0],patches))
        right = fit.build(patches[1],25,lambda *_:1.,fit.exposed_edges(patches[1],patches))
        self.assertEqual({tuple(p) for p in left["vertices"] if abs(p[0])<1e-8},
                         {tuple(p) for p in right["vertices"] if abs(p[0])<1e-8})
        self.assertAlmostEqual(next(p[2] for p in left["vertices"] if p[:2] == (0.,0.)),5.45)
        self.assertAlmostEqual(next(p[2] for p in left["vertices"] if p[:2] == (-200.,0.)),.7)

    def test_ramp_keeps_plane_and_shallow_walk_relief(self):
        normal = (0,-.6,.8)
        border = [(-2,-3),(2,-3),(2,3),(-2,3)]
        ramp = row("ramp",border,0x08000112,normal,-2.)
        self.assertEqual(fit.describe([ramp]),[])
        patch = fit.describe([ramp],("ramp",))[0]
        generated = fit.build(patch,25,lambda *_:1.,[True]*4)
        for x,y,z in generated["vertices"]:
            depth = fit.dot((x,-y,z),normal)+200.
            self.assertGreaterEqual(depth,.7-1e-6)
            self.assertLessEqual(depth,5.45+1e-6)
        self.assertGreater(len(generated["triangles"]),0)

    def test_selection_uses_actual_patch_slots_and_rotation(self):
        cube = row("any",[(0,0),(1,0),(1,1),(0,1)])
        cube["surfaces"].append(hex(fit.WALL))
        self.assertEqual(fit.describe([cube])[0]["role"],"floor")
        cube["surfaces"][0] = "0x08000112"
        self.assertEqual(fit.describe([cube]),[])
        point = fit.rotate((1,0,0),(math.sqrt(2),0,0,math.sqrt(2)))
        self.assertAlmostEqual(point[0],0.)
        self.assertAlmostEqual(point[1],1.)

    def test_invalid_patch_fails_before_tessellation(self):
        bad = row("bad",[(0,0),(2,0),(1,1),(2,2),(0,2)])
        with self.assertRaisesRegex(ValueError,"convex"):
            fit.describe([bad])
        bad = row("bad",[(0,0),(1,0),(1,1),(0,1)],normal=(0,0,2))
        with self.assertRaisesRegex(ValueError,"plane"):
            fit.describe([bad])

    def test_saved_corner_reuse_rejects_different_geometry_or_finish(self):
        candidate = dict(cell="unrelated",shape=123,bounds=[[-5,-5,0],[5,5,6]],faces=copy.deepcopy(CORNER_PLANES))
        self.assertEqual(reusable_group(candidate),"CornerA")
        candidate["shape"] = 999
        self.assertEqual(reusable_group(candidate),"CornerA")
        faces = [list(f) for f in candidate["faces"]]
        candidate["faces"] = faces
        faces[0][2] += .1
        self.assertIsNone(reusable_group(candidate))
        faces[0][2] -= .1
        faces[0][0] = 0x08000113
        self.assertIsNone(reusable_group(candidate))

    def test_portal_reader_retains_neighbor_and_legacy_polygon_views(self):
        binary = struct.pack("<4sIIIHIQHBHH",b"ACEP",5,0,1,0x1234,1,30,0x100,1,7,0x101)
        self.assertEqual(envcell_profile.read_portals(binary)[2],{0x12340100:[7]})
        self.assertEqual(envcell_profile.read_portals(binary,include_neighbors=True)[2],{0x12340100:[(7,0x12340101)]})


if __name__ == "__main__":
    unittest.main()
