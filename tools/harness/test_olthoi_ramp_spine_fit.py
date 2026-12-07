"""Exercise ramp admission, rounded ledges and descending spine ownership."""
import collections
import copy
import json
import math
import runpy
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.world_art import olthoi_ramp_spine_fit as ramp
from tools.world_art import olthoi_spine_fit as spine,olthoi_patch_fit as fit
from tools.world_art import survey_olthoi_room as survey


def plane(height, downward=False):
    return dict(vertices=[(-1000,-1000,height),(1000,-1000,height),(1000,1000,height),(-1000,1000,height)],
                triangles=[0,1,2,0,2,3] if downward else [0,2,1,0,3,2])


def path_points(path):
    return [item["p"] for item in path]


def rows():
    source = dict(cell="ramp",room=False,position=(0,0,0),faces=[(0x08000112,(0,-.6,.8),0,20.)],
                  portals=[dict(other=n) for n in ("room","cap","tunnel")])
    room = dict(cell="room",room=True,position=(0,0,0),faces=[(fit.GROUND,(0,0,1),0,40.)],portals=[])
    cap = dict(cell="cap",room=False,position=(0,0,0),faces=[(0x08000113,(.6,0,-.8),0,20.)],portals=[dict(other="ramp")])
    tunnel = dict(cell="tunnel",room=False,position=(10,0,-6),faces=[(0x08000112,(0,0,1),0,10.),(0x08000113,(0,0,-1),-3.75,10.)],portals=[dict(other="ramp")])
    return [source,room,cap,tunnel]


class OlthoiRampSpineFitTests(unittest.TestCase):
    def test_requires_hive_room_and_reciprocal_lower_outlet(self):
        data = rows()
        self.assertEqual([r["cell"] for r in ramp.context(data)],["ramp","cap","tunnel"])
        for changed in ("finish","portal","height"):
            candidate = copy.deepcopy(data)
            if changed=="finish":
                candidate[1]["faces"] = [(0x08000001,(0,0,1),0,40.)]
            elif changed=="portal":
                candidate[3]["portals"] = []
            else:
                candidate[3]["position"] = (10,0,0)
            self.assertIsNone(ramp.context(candidate))

    def test_underside_seats_below_room_without_using_walk_surface(self):
        top = ramp.Field()
        bottom = ramp.Field(True)
        for field in (top,bottom):
            field.add("floor",plane(0.),lambda p:p)
            field.add("roof",plane(-100.,True),lambda p:p)
        self.assertEqual(top.sample(0,0)[2],"floor")
        point,normal,owner = bottom.sample(0,0)
        self.assertEqual(owner,"roof")
        self.assertAlmostEqual(point[2],-100.)
        self.assertAlmostEqual(normal[2],-1.)
        with self.assertRaisesRegex(ValueError,"support"):
            bottom.sample(2000,0)

    def test_lip_rounds_the_point_on_the_floor_side(self):
        floor = ramp.Field()
        floor.add("room",plane(0.),lambda p:p)
        a,tip,b = (-300.,200.,0.),(100.,0.,0.),(-250.,-200.,0.)
        path = ramp.rim_path(a,tip,b,floor,30.)
        self.assertTrue(all(item["field"] is None for item in path))
        near = [item["p"] for item in path if math.dist(item["p"],tip)<95.]
        self.assertGreater(len(near),8)
        self.assertTrue(all(p[0]>tip[0] for p in near))
        self.assertGreater(sum(abs(math.dist(p,tip)-90.)<1e-5 for p in near),8)
        points = path_points(path)
        for a,b,c in zip(points,points[1:],points[2:]):
            twice_area = math.sqrt(fit.dot(fit.cross(spine.subtract(b,a),spine.subtract(c,a)),fit.cross(spine.subtract(b,a),spine.subtract(c,a))))
            if twice_area>1e-6:
                bend = math.dist(a,b)*math.dist(b,c)*math.dist(a,c)/(2.*twice_area)
                self.assertGreater(bend,60.)
        self.assertEqual(path[-1]["fade"],0.)

    @unittest.skipUnless((spine.SOURCE/"ramp_saddle.py").is_file(), "Authored ramp source is absent in the source-only export")
    def test_original_saddle_keeps_closed_outward_perforations_at_every_lod(self):
        builder = runpy.run_path(str(spine.SOURCE/"ramp_saddle.py"))["mesh"]
        for level in range(4):
            mesh = builder(level)
            self.assertTrue(all(.02<=v<=.98 for _,v in mesh["uvs"]))
            edges = collections.Counter()
            volume = 0.
            for offset in range(0,len(mesh["triangles"]),3):
                ids = mesh["triangles"][offset:offset+3]
                a,b,c = [mesh["vertices"][i] for i in ids]
                cross = fit.cross(spine.subtract(c,a),spine.subtract(b,a))
                self.assertGreater(fit.dot(cross,cross),1e-12)
                if max(ids)<len(mesh["vertices"])//2:
                    self.assertGreater(cross[2],0.)
                volume += fit.dot(a,fit.cross(c,b))/6.
                for x,y in zip(ids,ids[1:]+ids[:1]):
                    edges[x,y] += 1
            self.assertGreater(volume,0.)
            self.assertTrue(all(count==edges[y,x]==1 for (x,y),count in edges.items()))
            neighbours = collections.defaultdict(set)
            for a,b in edges:
                neighbours[a].add(b)
            unseen = set(neighbours)
            components = 0
            while unseen:
                components += 1
                pending = [unseen.pop()]
                while pending:
                    for vertex in neighbours[pending.pop()] & unseen:
                        unseen.remove(vertex)
                        pending.append(vertex)
            self.assertLess(len(mesh["vertices"])-len(edges)//2+len(mesh["triangles"])//3,2*components)

    @unittest.skipUnless((spine.SOURCE/"ramp_saddle.py").is_file(), "Authored ramp source is absent in the source-only export")
    def test_broad_saddle_frame_stays_outward_around_the_ledge(self):
        floor = ramp.Field()
        floor.add("room",plane(80.),lambda p:p)
        a,tip,b = (-400.,300.,0.),(180.,0.,0.),(-100.,-280.,0.)
        path = ramp.rim_path(a,tip,b,floor,28.)
        owners = dict(room=dict(position=(0,0,0),rotation=(1,0,0,0)))
        source = runpy.run_path(str(spine.SOURCE/"ramp_saddle.py"))
        builder = source["mesh"]
        ramp.append_saddle(owners,spine.Frame((0,0,0),(1,0),(500,500)),path,(a,tip,b),floor,105.,builder,(1,0,0),ramp.arc_distances(path)[-1],source["TAIL_START"])
        for mesh in owners["room"]["spines"]["ramp_saddle"]:
            for offset in range(0,len(mesh["triangles"]),3):
                ids = mesh["triangles"][offset:offset+3]
                if max(ids)>=len(mesh["vertices"])//2:
                    continue
                first,second,third = [mesh["vertices"][i] for i in ids]
                self.assertGreater(fit.cross(spine.subtract(third,first),spine.subtract(second,first))[2],0.)
        original = builder(0)["vertices"]
        fitted = owners["room"]["spines"]["ramp_saddle"][0]["vertices"]
        self.assertTrue(all(q[2]>80. for p,q in zip(original[:len(original)//2],fitted) if .15<p[0]<.85 and 0.<p[1]<.08))
        direction = spine.unit(spine.subtract(tip,a))
        outward = (-direction[1],direction[0],0.)
        inner = [fit.dot(spine.subtract(q,a),outward) for p,q in zip(original,fitted) if p[0]<.1 and p[1]<0.]
        self.assertGreater(min(inner),-2.)
        self.assertLess(min(inner),0.)

    @unittest.skipUnless((spine.SOURCE/"ramp_saddle.py").is_file(), "Authored ramp source is absent in the source-only export")
    def test_localized_mucus_is_closed_and_has_no_embedded_tissue(self):
        source = runpy.run_path(str(spine.SOURCE/"ramp_saddle.py"))
        for level in range(4):
            mesh = source["mucus"](level)
            self.assertTrue(all(p[0]>.1 for p in mesh["vertices"]))
            self.assertTrue(all(c[0]==.3 and c[3]==0. for c in mesh["colors"]))
            points = [(u*1000.,v*105.,z) for u,v,z in mesh["vertices"]]
            edges = collections.Counter()
            volume = 0.
            for offset in range(0,len(mesh["triangles"]),3):
                ids = mesh["triangles"][offset:offset+3]
                a,b,c = (points[i] for i in ids)
                normal = fit.cross(spine.subtract(c,a),spine.subtract(b,a))
                self.assertGreater(fit.dot(normal,normal),1e-10)
                volume += fit.dot(a,fit.cross(c,b))/6.
                for x,y in zip(ids,ids[1:]+ids[:1]):
                    edges[x,y] += 1
            self.assertGreater(volume,0.)
            self.assertTrue(all(count==edges[y,x]==1 for (x,y),count in edges.items()))

    def test_measured_lod_policy_uses_centimetres_and_replaces_stale_metadata(self):
        levels = [dict(vertices=[(0.,0.,i*10.),(100.,0.,i*10.),(0.,100.,i*10.)],triangles=[0,2,1]) for i in range(4)]
        owners = dict(room=dict(spines=dict(ramp_saddle=levels,floor=levels),spine_lods=dict(retired={})))
        ramp.apply_lod_policy(owners)
        plans = owners["room"]["spine_lods"]
        self.assertEqual(set(plans),{"ramp_saddle"})
        self.assertTrue(all(abs(move-10.)<1e-7 for move in plans["ramp_saddle"]["moves_cm"]))
        self.assertGreater(plans["ramp_saddle"]["swaps_cm"][0],2500.)
        self.assertTrue(all(a<b for a,b in zip(plans["ramp_saddle"]["swaps_cm"],plans["ramp_saddle"]["swaps_cm"][1:])))

    @unittest.skipUnless((spine.SOURCE/"ramp_saddle.py").is_file(), "Authored ramp source is absent in the source-only export")
    def test_tail_follows_shallow_roof_to_the_mouth_with_a_rounded_turn(self):
        a,tip,b,end = (-380.,290.,0.),(185.,-5.,0.),(-100.,-280.,0.),(-450.,-300.,0.)
        row = dict(surfaces=["0x08000113"],patches=[(0,(-.997,.057,-.054),0,[])])
        with mock.patch.object(ramp,"patch_points",return_value=[b,end,(500.,-267.,-390.)]):
            self.assertEqual(ramp.tail_end(row,b,tip,None),end)
        floor = ramp.Field()
        floor.add("room",plane(0.),lambda p:p)
        original = ramp.rim_path(a,tip,b,floor,28.)
        path,body = ramp.extend_tail(original,b,end,floor,28.)
        self.assertEqual(body,ramp.arc_distances(original)[-1])
        self.assertEqual(path[0]["p"],original[0]["p"])
        outgoing = spine.unit(spine.subtract(end,b))
        outward = (-outgoing[1],outgoing[0],0.)
        expected = spine.add(spine.add(end,tuple(v*35. for v in outgoing)),tuple(v*14. for v in outward))
        self.assertLess(math.dist(path[-1]["p"],expected),1e-6)
        self.assertEqual({p["cell"] for p in path},{"room"})
        directions = [spine.unit(spine.subtract(y["p"],x["p"])) for x,y in zip(path,path[1:])]
        self.assertGreater(min(fit.dot(x,y) for x,y in zip(directions,directions[1:])),.98)
        source = runpy.run_path(str(spine.SOURCE/"ramp_saddle.py"))
        owners = dict(room=dict(position=(0,0,0),rotation=(1,0,0,0)))
        ramp.append_saddle(owners,spine.Frame((0,0,0),(1,0),(500,500)),path,(a,tip,b,end),floor,105.,source["mesh"],(1,0,0),body,source["TAIL_START"])
        for mesh in owners["room"]["spines"]["ramp_saddle"]:
            for offset in range(0,len(mesh["triangles"]),3):
                ids = mesh["triangles"][offset:offset+3]
                if max(ids)<len(mesh["vertices"])//2:
                    x,y,z = (mesh["vertices"][i] for i in ids)
                    self.assertGreater(fit.cross(spine.subtract(z,x),spine.subtract(y,x))[2],0.)

    @unittest.skipUnless((spine.SOURCE/"section.py").is_file(), "Authored spine source is absent in the source-only export")
    def test_floor_relief_does_not_kink_the_sweep_sideways(self):
        class Relief:
            underside = False

            def sample(self,x,y):
                return (x,y,math.sin(x*.2)),spine.unit((math.sin(x*.3)*.3,.2,1.)),"room"

        field = Relief()
        form = runpy.run_path(str(spine.SOURCE/"section.py"))
        controls = [(0,0,0),(100,150,0),(300,180,0),(500,100,0)]
        path = ramp.curve_path(controls,field,(10.,10.),form["ramp_curve"])
        owners = dict(room=dict(position=(0,0,0),rotation=(1,0,0,0)))
        ramp.append_tube(owners,spine.Frame((0,0,0),(1,0),(500,500)),path,"sweep",0.,form["section"])
        mesh = owners["room"]["spines"]["sweep"][0]
        for index,sample in enumerate(path):
            ring = mesh["vertices"][index*18:(index+1)*18]
            for axis in (0,1):
                self.assertAlmostEqual(sum(p[axis] for p in ring)/18,sample["p"][axis],places=5)

    @unittest.skipUnless((spine.SOURCE/"ramp_saddle.py").is_file(), "Authored ramp source is absent in the source-only export")
    def test_shell_entry_flares_from_the_spine_without_changing_the_main_body(self):
        floor = ramp.Field()
        floor.add("room",plane(0.),lambda p:p)
        a,tip,b = (-400.,300.,0.),(180.,0.,0.),(-100.,-280.,0.)
        path = ramp.rim_path(a,tip,b,floor,28.)
        frame = spine.Frame((0,0,0),(1,0),(500,500))
        plain = dict(room=dict(position=(0,0,0),rotation=(1,0,0,0)))
        joined = copy.deepcopy(plain)
        source = runpy.run_path(str(spine.SOURCE/"ramp_saddle.py"))
        section = runpy.run_path(str(spine.SOURCE/"section.py"))["section"]
        arguments = (frame,path,(a,tip,b),floor,105.,source["mesh"],(1,0,0),ramp.arc_distances(path)[-1],source["TAIL_START"])
        ramp.append_saddle(plain,*arguments)
        ramp.append_saddle(joined,*arguments,entry=dict(radius=28.,distance=141.,seed=0.,section=section))
        tangent = spine.unit(spine.subtract(path[1]["p"],path[0]["p"]))
        side = (-tangent[1],tangent[0],0.)
        for level in range(4):
            mesh = joined["room"]["spines"]["ramp_saddle"][level]
            baseline = plain["room"]["spines"]["ramp_saddle"][level]
            original = source["mesh"](level)["vertices"]
            self.assertTrue(all(p==q for v,p,q in zip(original,mesh["vertices"],baseline["vertices"]) if v[0]>=.075))
            entry = [p for v,p in zip(original,mesh["vertices"]) if v[0]==0.]
            self.assertGreater(max(p[2] for p in entry)-min(p[2] for p in entry),25.)
            lateral = [fit.dot(spine.subtract(p,path[0]["p"]),side) for p in entry]
            self.assertGreater(max(lateral)-min(lateral),50.)
            self.assertTrue(all(fit.dot(spine.subtract(p,path[0]["p"]),tangent)>19. for p in entry))
            edges = collections.Counter()
            for offset in range(0,len(mesh["triangles"]),3):
                ids = mesh["triangles"][offset:offset+3]
                if max(ids)<len(mesh["vertices"])//2:
                    x,y,z = (mesh["vertices"][i] for i in ids)
                    self.assertGreater(fit.cross(spine.subtract(z,x),spine.subtract(y,x))[2],0.)
                for a,b in zip(ids,ids[1:]+ids[:1]):
                    edges[a,b] += 1
            self.assertTrue(all(count==edges[b,a]==1 for (a,b),count in edges.items()))

        approach = [dict(path[0],p=spine.add(path[0]["p"],tuple(v*x for v in tangent))) for x in (-141.,-70.,0.)]
        ramp.append_tube(joined,frame,approach,"ramp_approach",0.,section)
        for level,sides in enumerate((18,14,10,8)):
            tube = joined["room"]["spines"]["ramp_approach"][level]
            shell = joined["room"]["spines"]["ramp_saddle"][level]
            self.assertAlmostEqual(shell["uvs"][0][0]-tube["uvs"][-sides-2][0],ramp.ENTRY_LENGTH/24.)
        ramp.join_entry(joined["room"],source["mesh"])
        self.assertNotIn("ramp_approach",joined["room"]["spines"])
        for mesh in joined["room"]["spines"]["ramp_saddle"]:
            edges = collections.Counter()
            volume = 0.
            for offset in range(0,len(mesh["triangles"]),3):
                ids = mesh["triangles"][offset:offset+3]
                x,y,z = (mesh["vertices"][i] for i in ids)
                normal = fit.cross(spine.subtract(z,x),spine.subtract(y,x))
                self.assertGreater(fit.dot(normal,normal),1e-12)
                volume += fit.dot(x,fit.cross(z,y))/6.
                for a,b in zip(ids,ids[1:]+ids[:1]):
                    edges[a,b] += 1
            self.assertGreater(volume,0.)
            self.assertTrue(all(count==edges[b,a]==1 for (a,b),count in edges.items()))

    @unittest.skipUnless((spine.SOURCE/"section.py").is_file(), "Authored spine source is absent in the source-only export")
    def test_four_lods_remain_closed_and_share_streamed_cut_rings(self):
        form = runpy.run_path(str(spine.SOURCE/"section.py"))
        positions = [(120,0,0),(80,0,-5),(70,0,-20),(80,0,-35),(120,0,-40),(200,0,-80)]
        normals = [(0,0,1),(-.7,0,.7),(-1,0,0),(-.7,0,-.7),(0,0,-1),(0,0,-1)]
        samples = [dict(p=p,n=spine.unit(n),cell="a" if i<3 else "b",radius=5.,field=None,fade=1.)
                   for i,(p,n) in enumerate(zip(positions,normals))]
        owners = dict(a=dict(position=(0,0,0),rotation=(1,0,0,0)),b=dict(position=(0,0,-.5),rotation=(1,0,0,0)))
        frame = spine.Frame((0,0,0),(1,0),(500,500))
        ramp.append_tube(owners,frame,samples,"descent",1.,form["section"])
        for level,sides in enumerate((18,14,10,8)):
            output = []
            for cell in ("a","b"):
                mesh = owners[cell]["spines"]["descent"][level]
                points = [spine.world_point(owners[cell],p) for p in mesh["vertices"]]
                edges = collections.Counter()
                volume = 0.
                for offset in range(0,len(mesh["triangles"]),3):
                    ids = mesh["triangles"][offset:offset+3]
                    a,b,c = [points[i] for i in ids]
                    volume += fit.dot(a,fit.cross(c,b))/6.
                    for x,y in zip(ids,ids[1:]+ids[:1]):
                        edges[x,y] += 1
                self.assertGreater(volume,0.)
                self.assertTrue(all(count==edges[y,x]==1 for (x,y),count in edges.items()))
                output.append((points,mesh["uvs"]))
            def rounded(points):
                return [tuple(round(v,6) for v in p) for p in points]
            self.assertEqual(rounded(output[0][0][-sides-2:-2]),rounded(output[1][0][:sides]))
            difference = output[0][1][-sides-2][0]-output[1][1][0][0]
            self.assertAlmostEqual(difference,round(difference))

    def test_roll_turns_under_ledge_and_tapers_into_original_canopy(self):
        floor,roof = ramp.Field(),ramp.Field(True)
        floor.add("room",plane(0.),lambda p:p)
        cap = dict(vertices=[(150,-200,0),(500,-200,-225),(500,200,-225),(150,200,0)],triangles=[0,1,2,0,2,3])
        canopy = dict(vertices=[(500,-200,-225),(700,-200,-225),(700,200,-225),(500,200,-225)],triangles=[0,1,2,0,2,3])
        roof.add("cap",cap,lambda p:p)
        roof.add("tunnel",canopy,lambda p:p)
        spec = dict(roll_radius=40.,radii=[5.,10.,8.],tunnel_fraction=.72,roof_guide=[(0,0),(1,0)])
        path = ramp.descent_path((150,0,0),(1,0,0),dict(cell="cap"),roof,floor,(650,0,-225),spec)
        self.assertEqual(path[0]["p"],(190.,0.,0.))
        self.assertTrue(130.<min(item["p"][0] for item in path)<150.)
        self.assertEqual(path[-1]["p"],(650.,0.,-225.))
        self.assertEqual(path[-1]["fade"],0.)
        self.assertEqual(path[-1]["cell"],"tunnel")
        self.assertTrue(all(item["field"] is None or item["field"] is roof for item in path))

    def test_single_and_repeated_y_outlets_use_their_own_panel_frames(self):
        outlet = dict(bounds=[[-2.6667,-5,0],[2.6667,5,3.75]])
        level = dict(vertices=[[0,302,360],[4,401,359],[0,500,360]],
                     colors=[[1,0,0,1]]*3, triangles=[0,1,2])
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(ramp, "TUNNEL", Path(folder)):
            meshes = Path(folder)/"Meshes"
            meshes.mkdir()
            for finish in ("bed","veins"):
                (meshes/f"arm_y_{finish}.json").write_text(json.dumps(dict(levels=[level])),encoding="ascii")
            surfaces, target = ramp.original_tunnel(outlet,.5)
            self.assertEqual(target,(4,-400,359))
            self.assertEqual([p[1] for p in surfaces[0]["vertices"]],[-500,-400,-300])
            self.assertEqual(surfaces[0]["triangles"],[0,2,1])
            single = dict(bounds=[[-2.6667,3.0199,0],[2.6667,5,3.75]])
            surfaces, target = ramp.original_tunnel(single,.95)
            self.assertEqual(target,[0,302,360])
            self.assertEqual(surfaces[0]["vertices"],level["vertices"])
            with self.assertRaisesRegex(ValueError,"outlet donor"):
                ramp.original_tunnel(dict(bounds=[[-3,-5,0],[3,5,4]]),.5)

    def test_survey_retains_ramp_cap_and_outlet_without_following_tunnel(self):
        word = 0x1234
        cells = [(word,i,i,(0,0,0),(1,0,0,0),[],[]) for i in range(1,6)]
        bindings = {(word<<16)|i:(i,(finish,)) for i,finish in enumerate((fit.GROUND,0x08000112,0x08000113,0x08000112,0x08000112),1)}
        border = [(-1,-1),(1,-1),(1,1),(-1,1)]
        patches = {i:[(0,(0,-.6,.8) if i==2 else (0,0,-1) if i==3 else (0,0,1),0,border)] for i in range(1,6)}
        adjacency = {(word<<16)|i:[(1,(word<<16)|j) for j in neighbors] for i,neighbors in {1:[2],2:[1,3,4],3:[2,5],4:[2,5],5:[3,4]}.items()}
        boxes = {i:{} for i in range(1,6)}
        with tempfile.TemporaryDirectory() as temporary:
            assets = Path(temporary)
            for name in ("landblock_envcells.bin","landblock_envcell_portals.bin"):
                (assets/name).write_bytes(b"fixture")
            with mock.patch.object(survey,"read_envcells",return_value=cells),mock.patch.object(survey.profile,"read_cells",return_value=bindings),mock.patch.object(survey.profile,"read_portals",return_value=(boxes,patches,adjacency)):
                result = survey.survey(assets,(word<<16)|1)
                self.assertEqual({r["cell"] for r in result},{f"0x{word:04X}{i:04X}" for i in range(1,5)})
                patches[2][0] = (0,(0,0,1),0,border)
                result = survey.survey(assets,(word<<16)|1)
                self.assertEqual({r["cell"] for r in result},{f"0x{word:04X}{i:04X}" for i in (1,2)})


if __name__ == "__main__":
    unittest.main()
