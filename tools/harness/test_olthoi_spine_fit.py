"""Fit original spine sections across synthetic surfaces, seams and openings."""
import collections
import math
import runpy
import unittest

from tools.world_art import olthoi_patch_fit as fit
from tools.world_art import olthoi_spine_fit as spines


def surface(x0, x1, z=0.):
    vertices = [(x0,-200,z),(x1,-200,z),(x1,200,z),(x0,200,z)]
    return dict(vertices=vertices,triangles=[0,2,1,0,3,2] if z == 0 else [0,1,2,0,2,3])


@unittest.skipUnless((spines.SOURCE/"section.py").is_file(), "Authored spine source is absent in the source-only export")
class OlthoiSpineFitTests(unittest.TestCase):
    def setUp(self):
        self.form = runpy.run_path(str(spines.SOURCE/"section.py"))
        self.frame = spines.Frame((0,0,0),(1,0),(200,200))
        self.record = dict(position=(0,0,0),rotation=(1,0,0,0))

    def test_hole_rejects_unsupported_path_and_peripheral_ring(self):
        surfaces = spines.Surfaces()
        surfaces.append("left","floor",surface(-200,-20))
        surfaces.append("right","floor",surface(20,200))
        spec = dict(name="cross",kind="floor",points=[[-.8,0],[.8,0]],radius=20,seed=0)
        with self.assertRaisesRegex(ValueError,"support"):
            spines.path_samples(spec,self.frame,surfaces,self.form["curve"])
        spec["points"] = [[-.18,-.6],[-.18,.6]]
        points,distances,chunks = spines.path_samples(spec,self.frame,surfaces,self.form["curve"])
        cell,start,end = chunks[0]
        with self.assertRaisesRegex(ValueError,"opening"):
            spines.append_chunk(spines.empty(),spec,points,distances,start,end,0,surfaces,self.frame,self.record,self.form["section"])

    def test_cell_chunks_share_rings_and_close_outward_at_all_lods(self):
        for kind,z in (("floor",0.),("crown",600.)):
            surfaces = spines.Surfaces()
            surfaces.append("left",kind,surface(-200,0,z))
            surfaces.append("right",kind,surface(0,200,z))
            spec = dict(name="feed",kind=kind,points=[[-.8,0],[.8,0]],radius=19.,seed=.4)
            points,distances,chunks = spines.path_samples(spec,self.frame,surfaces,self.form["curve"])
            self.assertEqual([cell for cell,_,_ in chunks],["left","right"])
            for level,sides in enumerate((18,14,10,8)):
                meshes = []
                for cell,start,end in chunks:
                    mesh = spines.empty()
                    spines.append_chunk(mesh,spec,points,distances,start,end,level,surfaces,self.frame,self.record,self.form["section"])
                    meshes.append(mesh)
                    edges = collections.Counter()
                    volume = 0.
                    for offset in range(0,len(mesh["triangles"]),3):
                        indices = mesh["triangles"][offset:offset+3]
                        a,b,c = (mesh["vertices"][i] for i in indices)
                        volume += fit.dot(a,fit.cross(c,b))/6.
                        for first,second in zip(indices,indices[1:]+indices[:1]):
                            edges[first,second] += 1
                    self.assertGreater(volume,0.)
                    self.assertTrue(all(count==edges[b,a]==1 for (a,b),count in edges.items()))
                    self.assertTrue(all(math.isfinite(v) for p in mesh["vertices"] for v in p))
                end_ring = meshes[0]["vertices"][-sides-2:-2]
                start_ring = meshes[1]["vertices"][:sides]
                self.assertEqual(end_ring,start_ring)
                for a,b in zip(meshes[0]["uvs"][-sides-2:-2],meshes[1]["uvs"][:sides]):
                    self.assertAlmostEqual(a[0]-b[0],round(a[0]-b[0]))
                    self.assertAlmostEqual(a[1],b[1])

    def test_owner_frame_round_trip_handles_rotated_cells(self):
        record = dict(position=(180,-210,-6),rotation=(math.sqrt(.5),0,0,math.sqrt(.5)))
        frame = spines.Frame((19000,21000,-600),(0,1),(1500,1500))
        point = (325.,-85.,612.)
        actual = frame.local(spines.world_point(record,frame.owner_point(record,point)))
        for a,b in zip(point,actual):
            self.assertAlmostEqual(a,b)


if __name__ == "__main__":
    unittest.main()
