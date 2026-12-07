"""Exercise promoted generators: budget, topology and public payload integrity."""
import hashlib
import json
import math
import runpy
from pathlib import Path
import sys
import tempfile
import unittest

TOOLS = Path(__file__).resolve().parents[2] / 'ue/Tools'
sys.path.insert(0,str(TOOLS))
from holtburg_tavern_source import ROOT as TAVERN_ROOT, validate as tavern_source
from holtburg_town_source import ROOT as TOWN_ROOT, validate as town_source
from holtburg_grocer_source import ROOT as GROCER_ROOT, validate as grocer_source
from holtburg_tavern_architecture import batches
from holtburg_tavern_exterior_geometry import roof, balcony, fascia, foundation
from holtburg_town_geometry import build as surrounds
from holtburg_window_sills import cottage_sill, fit, without_stone
from tools.harness.optional_inputs import requires_authored_art


class HoltburgArchitectureTests(unittest.TestCase):
    def check_mesh(self,data,limit):
        self.assertGreater(len(data['triangles']),0)
        self.assertEqual(len(data['triangles'])%3,0)
        self.assertLessEqual(len(data['triangles'])//3,limit)
        vertices=data['vertices']
        self.assertEqual(len(vertices),len(data['uvs']))
        self.assertEqual(len(vertices),len(data['colors']))
        self.assertTrue(all(math.isfinite(v) for p in vertices for v in p))
        self.assertTrue(all(0<=i<len(vertices) for i in data['triangles']))

    @requires_authored_art
    def test_tavern_generators_keep_runtime_budgets(self):
        # Geometry inputs are small tracked text files. Full image/LFS payload
        # validation belongs to validate_holtburg_architecture's editor commandlet.
        source=TAVERN_ROOT
        self.check_mesh(roof(source),15000)
        self.check_mesh(fascia(source),500)
        trim=balcony(source)
        self.assertLessEqual(sum(len(d['triangles'])//3 for d,_,_ in trim),7000)
        for data,_,_ in trim:
            self.check_mesh(data,7000)
        for _,_,_,data,_,_ in batches(source):
            self.check_mesh(data,15000)

    @requires_authored_art
    def test_town_batches_keep_shared_budget(self):
        rows=surrounds(TOWN_ROOT)
        self.assertLessEqual(sum(len(d['triangles'])//3 for _,d in rows),25000)
        for _,data in rows:
            self.check_mesh(data,5000)

    @requires_authored_art
    def test_shingled_eaves_clear_the_roof_plane(self):
        data=runpy.run_path(str(TOWN_ROOT/'eaves.py'))['build'](820,slope=.5,thatch=False)
        self.check_mesh(data,600)
        # Measured smith roof plane, in the eave's placement frame. The old
        # tail tops were coplanar with it; every face now stays below it.
        clearances=[25+.5*y-z for _,y,z in data['vertices']]
        self.assertGreaterEqual(min(clearances),4-1e-6)

    @requires_authored_art
    def test_barn_and_tavern_door_trim_reaches_wall_without_moving_front(self):
        build=runpy.run_path(str(TOWN_ROOT/'surrounds.py'))['build']
        rows={owner['name']:data for owner,data in surrounds(TOWN_ROOT)}
        for name,width,walls in (('hall',300,(600,-600)),('hill',190,(-1100,1000))):
            with self.subTest(building=name):
                original=build(width,250,True)
                fitted=rows[name]
                count=len(original['vertices'])
                self.assertEqual(len(fitted['vertices']),count*2)
                for side,wall in enumerate(walls):
                    sign=-1 if wall>0 else 1
                    for index,(x,y,z) in enumerate(original['vertices']):
                        fx,fy,fz=fitted['vertices'][side*count+index]
                        self.assertAlmostEqual(fx,sign*x)
                        self.assertAlmostEqual(fz,z)
                        depth=(fy-wall)*sign
                        if y<=-6:
                            self.assertAlmostEqual(depth,y-14)
                        if y>=0:
                            self.assertGreaterEqual(depth,-1e-6)

    @requires_authored_art
    def test_foundation_clears_the_exterior_door_posts(self):
        vertices=foundation(TAVERN_ROOT)['vertices']
        for wall in (-1000,1100):
            near_door=[p for p in vertices if abs(p[0]-wall)<30 and abs(p[1])<150]
            self.assertTrue(near_door)
            # Door edges are +/-95 cm; each post extends another 12 cm.
            self.assertTrue(all(abs(p[1])>=108-1e-6 for p in near_door))

    @requires_authored_art
    def test_grocer_door_trim_reaches_wall_without_moving_front_or_window(self):
        build=runpy.run_path(str(TOWN_ROOT/'surrounds.py'))['build']
        original=build(190,250,True)
        fitted=next(d for owner,d in surrounds(TOWN_ROOT) if owner['name']=='repeated_north')
        count=len(original['vertices'])
        for side,(ox,oy,yaw) in enumerate(((0,530,180),(425,120,90))):
            co,si=math.cos(math.radians(yaw)),math.sin(math.radians(yaw))
            for index,(x,y,z) in enumerate(original['vertices']):
                fx,fy,fz=fitted['vertices'][side*count+index]
                self.assertAlmostEqual((fx-ox)*co+(fy-oy)*si,x)
                self.assertAlmostEqual(fz,z)
                depth=-(fx-ox)*si+(fy-oy)*co
                if y<=-6:
                    self.assertAlmostEqual(depth,y-14)
                if y>=0:
                    self.assertGreaterEqual(depth,-1e-6)
        window=without_stone(build(110,150,False))
        actual=fitted['vertices'][2*count:]
        self.assertEqual(len(actual),len(window['vertices']))
        for (fx,fy,fz),(x,y,z) in zip(actual,window['vertices']):
            self.assertAlmostEqual(fx,-425+y-14)
            self.assertAlmostEqual(fy,240-x)
            self.assertAlmostEqual(fz,100+z)

    @requires_authored_art
    def test_shared_sills_replace_stone_and_fit_opening_boundaries(self):
        template=cottage_sill()
        for width,depth in ((60,14),(144,0),(420,2)):
            data=fit(template,width,depth)
            self.check_mesh(data,1000)
            vertices=data['vertices']
            self.assertLessEqual(max(abs(x) for x,_,_ in vertices),width/2+14)
            self.assertGreaterEqual(min(z for _,_,z in vertices),-27)
            self.assertLessEqual(max(z for _,_,z in vertices),1.3)
            self.assertLessEqual(max(y for _,y,_ in vertices),38.01)
            for start in range(0,len(data['triangles']),3):
                a,b,c=[vertices[i] for i in data['triangles'][start:start+3]]
                u=[b[i]-a[i] for i in range(3)];v=[c[i]-a[i] for i in range(3)]
                area2=sum(n*n for n in (u[1]*v[2]-u[2]*v[1],
                                        u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]))
                self.assertGreater(area2,1e-12)
            # Physical top-face coordinates must follow the fitted width, not
            # stretch the texture when the same stone is fitted to a broad arch.
            for i in range(0,6,3):
                a,b=data['triangles'][i:i+2]
                self.assertAlmostEqual(data['uvs'][a][0]-data['uvs'][b][0],
                                       (vertices[a][0]-vertices[b][0])/100)
        for _,data in surrounds(TOWN_ROOT):
            self.assertFalse(any(.25<c[3]<.75 for c in data['colors']))
        rows=surrounds(TOWN_ROOT,sills=True)
        self.assertLessEqual(sum(len(d['triangles'])//3 for _,d in rows),20000)
        for owner,data in rows:
            if owner['name'] in ('repeated_north','repeated_south','upper','hall','hill'):
                self.assertFalse(data['triangles'])
            else:
                self.check_mesh(data,7000)
                self.assertLessEqual(len(data['vertices']),20000)

    @requires_authored_art
    def test_smith_exterior_fits_wall_envelope_and_window_openings(self):
        source=TAVERN_ROOT.parent/'TownRemaster/smith-exterior.py'
        data=runpy.run_path(str(source))['build'](TAVERN_ROOT)
        self.check_mesh(data,3000)
        vertices=data['vertices']
        self.assertTrue(all(-925<=x<=910 and -1020<=y<=1120 and 280<=z<=1000
                            for x,y,z in vertices))
        # Clip each triangle against a window's open rectangle. This catches
        # braces crossing an opening even if all three vertices lie outside it.
        def clipped(poly,axis,bound,sign):
            out=[]
            for a,b in zip(poly,poly[1:]+poly[:1]):
                da,db=sign*(a[axis]-bound),sign*(b[axis]-bound)
                if da>=0:out.append(a)
                if (da>=0)!=(db>=0):
                    t=da/(da-db)
                    out.append(tuple(a[i]+t*(b[i]-a[i]) for i in range(2)))
            return out
        for start in range(0,len(data['triangles']),3):
            tri=[vertices[i] for i in data['triangles'][start:start+3]]
            u=[tri[1][i]-tri[0][i] for i in range(3)]
            v=[tri[2][i]-tri[0][i] for i in range(3)]
            self.assertGreater(sum(n*n for n in (u[1]*v[2]-u[2]*v[1],
                                                 u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0])),1e-12)
            for normal,plane,across,lo,hi in ((1,1100,0,-181,-109),
                                             (1,1100,0,94,166),(0,-900,1,409,481)):
                if not all(abs(p[normal]-plane)<25 for p in tri):continue
                poly=[(p[across],p[2]) for p in tri]
                for axis,bound,sign in ((0,lo+.1,1),(0,hi-.1,-1),(1,432.1,1),(1,599.9,-1)):
                    poly=clipped(poly,axis,bound,sign)
                    if not poly:break
                area=abs(sum(a[0]*b[1]-b[0]*a[1] for a,b in zip(poly,poly[1:]+poly[:1])))
                self.assertLess(area,1e-6)

    @requires_authored_art
    def test_smith_wing_jambs_continue_through_sill_to_header(self):
        source=TAVERN_ROOT.parent/'TownRemaster/smith-exterior.py'
        data=runpy.run_path(str(source))['build'](TAVERN_ROOT)
        # Rays along the opening sides must hit continuous exterior oak. The
        # former short legs stopped below the stone and left thin inset trim
        # carrying the header. Sample off triangle diagonals and bevel edges.
        triangles=[[data['vertices'][i] for i in data['triangles'][j:j+3]]
                   for j in range(0,len(data['triangles']),3)]
        for y in (399.17,491.17):
            for z in (324.31+2.73*i for i in range(101)):
                depths=[]
                for a,b,c in triangles:
                    den=(b[2]-c[2])*(a[1]-c[1])+(c[1]-b[1])*(a[2]-c[2])
                    if abs(den)<1e-8:continue
                    u=((b[2]-c[2])*(y-c[1])+(c[1]-b[1])*(z-c[2]))/den
                    v=((c[2]-a[2])*(y-c[1])+(a[1]-c[1])*(z-c[2]))/den
                    if u>=0 and v>=0 and u+v<=1:
                        depths.append(u*a[0]+v*b[0]+(1-u-v)*c[0])
                self.assertTrue(depths,(y,z))
                self.assertLess(min(depths),-909,(y,z,'Gap or recessed jamb'))

    @requires_authored_art
    def test_smith_lean_to_underside_has_no_coincident_faces(self):
        source=TAVERN_ROOT.parent/'TownRemaster/smith-exterior.py'
        data=runpy.run_path(str(source))['build'](TAVERN_ROOT)
        # Probe the shared foot from below, away from triangulation edges.
        # The plate and rake cap overlap in XY but must be separated in Z.
        for x,y in ((861.3,1103.2),(861.3,-1003.2),(-861.3,-1003.2)):
            heights=[]
            for start in range(0,len(data['triangles']),3):
                tri=[data['vertices'][i] for i in data['triangles'][start:start+3]]
                if max(p[2] for p in tri)-min(p[2] for p in tri)>1e-6:
                    continue
                edges=[(b[0]-a[0])*(y-a[1])-(b[1]-a[1])*(x-a[0])
                       for a,b in zip(tri,tri[1:]+tri[:1])]
                if all(v>1e-6 for v in edges) or all(v<-1e-6 for v in edges):
                    heights.append(tri[0][2])
            heights.sort()
            self.assertGreaterEqual(len(heights),2)
            self.assertLess(heights[1]-heights[0],2.1,
                            'Rake must cover the plate underside without an open wedge')
            for index,z in enumerate(heights):
                for other in heights[index+1:]:
                    self.assertGreater(abs(z-other),.1,'Overlapping underside faces can z-fight')

    @requires_authored_art
    def test_fletcher_gable_posts_reach_floor_at_all_four_feet(self):
        source = TAVERN_ROOT.parent / 'TownRemaster/fletcher-upper.py'
        data = runpy.run_path(str(source))['build'](TAVERN_ROOT)
        self.check_mesh(data, 3000)
        triangles = [[data['vertices'][i] for i in data['triangles'][j:j+3]]
                     for j in range(0, len(data['triangles']), 3)]
        # Probe the room-facing halves of the posts: the sole plates previously
        # hid only half of each ten-centimetre gap. Cast perpendicular to the wall.
        for x in (-565, 565):
            for y in (-179.3, 217.3):
                for z in (300.2, 304.3, 309.4, 319.6, 330.7):
                    hits = []
                    for a, b, c in triangles:
                        if not all(abs(p[0]-x) < 15 for p in (a, b, c)):
                            continue
                        den = (b[2]-c[2])*(a[1]-c[1])+(c[1]-b[1])*(a[2]-c[2])
                        if abs(den) < 1e-8:
                            continue
                        u = ((b[2]-c[2])*(y-c[1])+(c[1]-b[1])*(z-c[2]))/den
                        v = ((c[2]-a[2])*(y-c[1])+(a[1]-c[1])*(z-c[2]))/den
                        if u >= 0 and v >= 0 and u+v <= 1:
                            hits.append(u*a[0]+v*b[0]+(1-u-v)*c[0])
                    self.assertTrue(hits, (x, y, z, 'Open post foot'))

    @requires_authored_art
    def test_tailor_frames_keep_openings_and_stairwell_clear(self):
        parts = runpy.run_path(str(TAVERN_ROOT.parent/'TownRemaster/tailor-frames.py'))['build'](TAVERN_ROOT)
        for name, data in parts.items():
            self.check_mesh(data, 4000)
            self.assertTrue(all(math.isfinite(v) for uv in data['uvs'] for v in uv))
            for i in range(0, len(data['triangles']), 3):
                points = [data['vertices'][j] for j in data['triangles'][i:i+3]]
                a,b,c = points
                u,v = [[p[j]-a[j] for j in range(3)] for p in (b,c)]
                self.assertGreater(sum(t*t for t in (u[1]*v[2]-u[2]*v[1],
                    u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0])),1e-10)
                if name == 'TailorGroundMain':
                    # The ascent needs its original ceiling opening; roof
                    # beams from an adjacent bay must not bridge the stairwell.
                    self.assertFalse(all(p[0]<-301 and p[1]<-1 for p in points))
        # Clip exterior faces against the existing windows, catching a header
        # that hides the top of the glass as well as a brace crossing its middle.
        data = parts['TailorExterior']
        for axis, plane, across, lo, hi in ((1,640,0,-195,-95),
                                           (0,640,1,-400,-300),(0,640,1,-200,-100)):
            for i in range(0,len(data['triangles']),3):
                tri = [data['vertices'][j] for j in data['triangles'][i:i+3]]
                if not all(abs(p[axis]-plane)<20 for p in tri): continue
                poly = [(p[across],p[2]) for p in tri]
                for component, bound, sign in ((0,lo+.1,1),(0,hi-.1,-1),(1,400.1,1),(1,549.9,-1)):
                    output = []
                    for a,b in zip(poly,poly[1:]+poly[:1]):
                        da,db = sign*(a[component]-bound),sign*(b[component]-bound)
                        if da>=0: output.append(a)
                        if (da>=0)!=(db>=0):
                            t = da/(da-db)
                            output.append(tuple(a[j]+t*(b[j]-a[j]) for j in range(2)))
                    poly = output
                    if not poly: break
                area = abs(sum(a[0]*b[1]-b[0]*a[1] for a,b in zip(poly,poly[1:]+poly[:1])))
                self.assertLess(area,1e-6,('Frame crosses window',axis,lo,hi))

    @requires_authored_art
    def test_mage_frames_leave_window_and_stair_openings_clear(self):
        parts = runpy.run_path(str(TAVERN_ROOT.parent/'TownRemaster/mage-frames.py'))['build'](TAVERN_ROOT)
        def clip(poly, axis, bound, sign):
            out = []
            for a,b in zip(poly,poly[1:]+poly[:1]):
                da,db = sign*(a[axis]-bound),sign*(b[axis]-bound)
                if da>=0: out.append(a)
                if (da>=0)!=(db>=0):
                    t = da/(da-db)
                    out.append(tuple(a[j]+t*(b[j]-a[j]) for j in range(3)))
            return out
        for name,data in parts.items():
            self.check_mesh(data,4000)
            for i in range(0,len(data['triangles']),3):
                tri = [data['vertices'][j] for j in data['triangles'][i:i+3]]
                a,b,c = tri
                u,v = [[p[j]-a[j] for j in range(3)] for p in (b,c)]
                self.assertGreater(sum(t*t for t in (u[1]*v[2]-u[2]*v[1],
                    u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0])),1e-10)
                boxes = []
                if name == 'MageExterior': boxes.append(((-119.9,109.9),(545,595),(400.1,549.9)))
                if name == 'MageGround': boxes.append(((-259.9,219.9),(-440,-295.1),(240,279.9)))
                if name == 'MageMiddle': boxes.append(((-550,-410.1),(-184.9,294.9),(540,579.9)))
                for box in boxes:
                    poly = tri
                    for axis,(lo,hi) in enumerate(box):
                        poly = clip(clip(poly,axis,lo,1),axis,hi,-1)
                        if not poly: break
                    self.assertFalse(poly,('Framing intrudes into an opening',name,tri))

    @requires_authored_art
    def test_fletcher_thatch_fits_crown_and_eaves(self):
        source = GROCER_ROOT.parent / 'TownRemaster/fletcher-thatch.py'
        parts = runpy.run_path(str(source))['build'](GROCER_ROOT)
        self.assertLessEqual(sum(len(d['triangles']) // 3 for d in parts.values()), 61000)
        for role, data in parts.items():
            with self.subTest(role=role):
                self.check_mesh(data, 30000)
                self.assertLessEqual(len(data['vertices']), 20000)
                self.assertTrue(all(math.isfinite(v) for uv in data['uvs'] for v in uv))
                if role in ('ridge', 'ridge_ties'):
                    self.assertGreater(min(p[2] for p in data['vertices']), 720,
                                       'Pointed-ridge skirts must not hang through the flat crown')
                for x, y, z in data['vertices']:
                    self.assertLess(abs(x + 10), 725)
                    self.assertLess(abs(y - 30), 650)
                    self.assertGreater(z, 270)
                    self.assertLess(z, 795)
                for i in range(0, len(data['triangles']), 3):
                    a, b, c = [data['vertices'][j] for j in data['triangles'][i:i+3]]
                    u, v = [[p[j]-a[j] for j in range(3)] for p in (b, c)]
                    area = sum(t*t for t in (u[1]*v[2]-u[2]*v[1],
                                             u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0]))
                    self.assertGreater(area, 1e-10)
                    if role in ('east', 'west') and all(
                            abs(p[0]+10) < 550 and 100 < abs(p[1]-30) < 300 for p in (a, b, c)):
                        x, y, z = [sum(p[j] for p in (a, b, c))/3 for j in range(3)]
                        underbody = 720 - max(0, abs(y-30)-215)
                        self.assertGreater(z, underbody, 'A reed face cuts into the roof shoulder')
        # A fit to the steep grocer envelope alone would bury the broad crown.
        crown = [p for side in ('east', 'west') for p in parts[side]['vertices']
                 if abs(p[1]-30) < 185 and abs(p[0]+10) < 550]
        self.assertTrue(crown)
        self.assertGreaterEqual(min(p[2] for p in crown), 720)

    @requires_authored_art
    def test_barn_and_mage_thatch_fit_their_roof_profiles(self):
        recipe = runpy.run_path(str(GROCER_ROOT.parent / 'TownRemaster/barn-mage-thatch.py'))
        for kind in ('barn', 'mage'):
            parts = recipe['build'](GROCER_ROOT, kind)
            self.assertLessEqual(sum(len(d['triangles'])//3 for d in parts.values()), 61000)
            for role, data in parts.items():
                with self.subTest(roof=kind, role=role):
                    self.check_mesh(data, 30000)
                    self.assertLessEqual(len(data['vertices']), 20000)
                    self.assertTrue(all(math.isfinite(v) for uv in data['uvs'] for v in uv))
                    if kind == 'mage' and role in ('ridge','ridge_ties'):
                        self.assertGreater(min(p[2] for p in data['vertices']),1000,
                                           'Ridge skirts must clear the flat attic crown')
                    for x, y, z in data['vertices']:
                        self.assertLess(abs(x), 700)
                        self.assertLess(abs(y), 720)
                        self.assertTrue(250 < z < 1280 if kind == 'barn' else 520 < z < 1080)
                    for i in range(0, len(data['triangles']), 3):
                        points = [data['vertices'][j] for j in data['triangles'][i:i+3]]
                        a, b, c = points
                        u, v = [[p[j]-a[j] for j in range(3)] for p in (b, c)]
                        area = sum(t*t for t in (u[1]*v[2]-u[2]*v[1],
                                                 u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0]))
                        self.assertGreater(area, 1e-10)
                        across = [p[0] if kind == 'barn' else p[1]-30 for p in points]
                        along = [p[1] if kind == 'barn' else p[0] for p in points]
                        if role in ('east', 'west') and all(abs(v)<500 for v in along) and all(abs(v)<500 for v in across):
                            roof = recipe['envelope'](kind, sum(across)/3)
                            self.assertGreater(sum(p[2] for p in points)/3, roof,
                                               'A reed face cuts through the roof profile')

    @requires_authored_art
    def test_grocer_geometry_fits_native_import_limits(self):
        for recipe in ('thatch_masses.py','sign.py'):
            parts=runpy.run_path(str(GROCER_ROOT/recipe))['build']()
            for role,data in parts.items():
                with self.subTest(recipe=recipe,role=role):
                    self.check_mesh(data,30000)
                    self.assertLessEqual(len(data['vertices']),20000)
                    for i in range(0,len(data['triangles']),3):
                        a,b,c=[data['vertices'][j] for j in data['triangles'][i:i+3]]
                        u=[b[j]-a[j] for j in range(3)]
                        v=[c[j]-a[j] for j in range(3)]
                        area2=sum(x*x for x in (u[1]*v[2]-u[2]*v[1],
                                              u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]))
                        self.assertGreater(area2,1e-12)

    def test_payload_rejects_tampering_and_path_escape(self):
        for family,validate in (('tavern',tavern_source),('town',town_source),('grocer',grocer_source)):
            with self.subTest(family=family), tempfile.TemporaryDirectory() as directory:
                root=Path(directory)
                source=root/'part.txt'
                source.write_bytes(b'authored')
                payload=dict(schema=f'mattekar.authored-{family}.v1',files={
                    'part.txt':hashlib.sha256(source.read_bytes()).hexdigest()})
                def publish():
                    raw=json.dumps(payload).encode()
                    (root/f'holtburg-{family}.json').write_bytes(raw)
                    (root/f'holtburg-{family}.provenance.json').write_text(json.dumps(
                        dict(promotion=dict(sha256=hashlib.sha256(raw).hexdigest()))))
                publish()
                self.assertEqual(validate(root),root)
                source.write_bytes(b'changed')
                with self.assertRaisesRegex(ValueError,'hash mismatch'):
                    validate(root)
                payload['files']={'../outside.txt':'unused'}
                publish()
                with self.assertRaisesRegex(ValueError,'escapes'):
                    validate(root)


if __name__ == '__main__':
    unittest.main()
