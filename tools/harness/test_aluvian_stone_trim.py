"""Exercise the permanent tailor trim's observed doorway/interior fit failures."""
import hashlib
import json
from pathlib import Path
import runpy
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'ue/Tools'))
from aluvian_stone_trim_source import load,ROOT,SMITH_ROOT,FLETCHER_ROOT,MAGE_ROOT,STORE_ROOT
from holtburg_town_source import ROOT as TOWN
from holtburg_town_geometry import build
from holtburg_window_sills import without_stone
from tools.harness.optional_inputs import requires_authored_art


def subtract(a,b):
    return tuple(x-y for x,y in zip(a,b))


def cross(a,b):
    return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])


def dot(a,b):
    return sum(x*y for x,y in zip(a,b))


def intersects(mesh,start,end):
    """Intersect a finite segment with the actual exported triangles."""
    direction=subtract(end,start)
    for index in range(0,len(mesh['triangles']),3):
        a,b,c=(mesh['vertices'][i] for i in mesh['triangles'][index:index+3])
        u,v=subtract(b,a),subtract(c,a)
        h=cross(direction,v)
        determinant=dot(u,h)
        if abs(determinant)<1e-9:
            continue
        relative=subtract(start,a)
        first=dot(relative,h)/determinant
        q=cross(relative,u)
        second=dot(direction,q)/determinant
        distance=dot(v,q)/determinant
        if 0<=first<=1 and 0<=second and first+second<=1 and 0<=distance<=1:
            return True
    return False


class AluvianStoneTrimTests(unittest.TestCase):
    @requires_authored_art
    def test_store_corners_follow_walls_and_clear_existing_openings(self):
        if (STORE_ROOT/'trim.mesh.json').read_bytes()[:64].startswith(b'version https://git-lfs.github.com/spec/v1'):
            self.skipTest('Authored store geometry is an unhydrated LFS pointer')
        parts=load(STORE_ROOT,source_model='0x01000A2B')
        for data in parts.values():
            self.assertGreaterEqual(min(p[2] for p in data['vertices']),72)
            self.assertLessEqual(max(p[2] for p in data['vertices']),280)
        corners=((-1200,-800,1,0),(-580,-800,0,1),(600,-500,0,1),
                 (600,560,-1,0),(-580,800,-1,0),(-1200,800,0,-1))
        for x,y,dx,dy in corners:
            point=(x+35*dx,y+35*dy)
            start=(point[0]+30*dy,point[1]-30*dx,155)
            end=(point[0]-15*dy,point[1]+15*dx,155)
            self.assertTrue(any(intersects(data,start,end) for data in parts.values()),(x,y))
        for z in (90,155,245):
            rays=[*(((-620,y,z),(-550,y,z)) for y in (-729,-635,-541)),
                  *(((x,530,z),(x,590,z)) for x in (-299,-205,-111)),
                  *(((x,770,z),(x,830,z)) for x in (-1090,-890,-690)),
                  ((-1150,0,z),(550,0,z)),((-900,-750,z),(-900,750,z))]
            for start,end in rays:
                for data in parts.values():
                    self.assertFalse(intersects(data,start,end),(start,end))

    def mage(self):
        if (MAGE_ROOT/'trim.mesh.json').read_bytes()[:64].startswith(b'version https://git-lfs.github.com/spec/v1'):
            self.skipTest('Authored mage geometry is an unhydrated LFS pointer')
        return load(MAGE_ROOT,source_model='0x0100082E')

    @requires_authored_art
    def test_mage_foundation_clears_both_doors_and_interior(self):
        parts=self.mage()
        mesh=parts['MagePlinth']
        self.assertLess(max(p[2] for p in mesh['vertices']),73.7257)
        self.assertLessEqual(max(p[2] for p in parts['MageQuoins']['vertices']),280)
        for y,sign,center in ((465,1,-315),(-485,-1,315)):
            for z in (5,65,71):
                for offset in (-104,-96,0,96,104):
                    x=center+offset
                    self.assertFalse(intersects(mesh,(x,y+sign*50,z),(x,y-sign*20,z)),(x,y,z))
            for x in (center-105,center+105):
                self.assertTrue(intersects(mesh,(x-3,y+sign*10,30),(x+3,y+sign*10,30)))
        for a,b in (((0,-450,30),(0,430,30)),((-550,0,30),(550,0,30))):
            self.assertFalse(intersects(mesh,a,b))
        self.assertTrue(intersects(mesh,(750,0,30),(800,0,30)))

    @requires_authored_art
    def test_mage_saved_frames_match_generator_and_seat_both_door_backs(self):
        frames=self.mage()['MageFrames']
        rebuilt=next(data for owner,data in build(TOWN) if owner['name']=='east')
        for channel in ('triangles','vertices','uvs','colors'):
            self.assertEqual(json.loads(json.dumps(rebuilt[channel])),frames[channel])
        for center,y,sign in ((-315,465,1),(315,-485,-1)):
            for x in (center-101,center+101):
                self.assertTrue(intersects(frames,(x-10,y+sign*7,150),(x+10,y+sign*7,150)))
            self.assertTrue(intersects(frames,(center,y+sign*7,245),(center,y+sign*7,270)))

    def test_mage_rejects_changed_brace_shader(self):
        triangle={'vertices':[[0,0,0],[1,0,0],[0,1,0]],'triangles':[0,1,2],
                  'uvs':[[0,0],[1,0],[0,1]],'colors':[[1,1,1,1]]*3}
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            raw=json.dumps({'Mage'+role:triangle for role in ('Quoins','Plinth','Mortar','Frames')}).encode()
            (root/'trim.mesh.json').write_bytes(raw)
            (root/'head.hlsl').write_bytes(b'head')
            (root/'brace.hlsl').write_bytes(b'changed')
            (root/'payload.json').write_text(json.dumps({'schema':'mattekar.aluvian-stone-trim.v1',
                'spdx_license':'MIT','source_model':'0x0100082E','sha256':hashlib.sha256(raw).hexdigest(),
                'head_sha256':hashlib.sha256(b'head').hexdigest(),'brace_sha256':hashlib.sha256(b'brace').hexdigest()}))
            with self.assertRaisesRegex(ValueError,'brace shader hash mismatch'):
                load(root,source_model='0x0100082E')

    def fletcher(self):
        if (FLETCHER_ROOT/'trim.mesh.json').read_bytes()[:64].startswith(b'version https://git-lfs.github.com/spec/v1'):
            self.skipTest('Authored Fletcher geometry is an unhydrated LFS pointer')
        return load(FLETCHER_ROOT,source_model='0x01000830')

    @requires_authored_art
    def test_fletcher_foundation_clears_actual_leaves_and_interior(self):
        parts=self.fletcher()
        with self.assertRaisesRegex(ValueError,'Unsupported'):
            load(FLETCHER_ROOT)
        mesh=parts['FletcherPlinth']
        self.assertLess(max(p[2] for p in mesh['vertices']),73.7257)
        for start,end in (((35,545,30),(35,600,30)),((0,-450,30),(0,500,30)),
                          ((-550,0,30),(550,0,30))):
            self.assertFalse(intersects(mesh,start,end),(start,end))
        for z in (5,30,65,71):
            for y in (-302,-300,-290,-280,-210,-140,-130,-110):
                self.assertFalse(intersects(mesh,(-650,y,z),(-590,y,z)),(y,z))
        for x in (-59,129):
            self.assertFalse(intersects(mesh,(x,540,30),(x,600,30)),x)
        for start,end in (((-65,575,30),(-55,575,30)),((125,575,30),(135,575,30)),
                          ((730,0,30),(770,0,30))):
            self.assertTrue(intersects(mesh,start,end),(start,end))

    @requires_authored_art
    def test_fletcher_keeps_windows_and_eave_without_a_front_surround(self):
        frames=self.fletcher()['FletcherFrames']
        for x,z in ((-46,150),(116,150),(35,255)):
            self.assertFalse(intersects(frames,(x,580,z),(x,510,z)),(x,z))
        for x in (-345,405):
            self.assertTrue(intersects(frames,(x,580,170),(x,550,170)),x)
        rebuilt=next(data for owner,data in build(TOWN) if owner['name']=='cottage')
        self.assertEqual(frames['triangles'],rebuilt['triangles'])
        for channel in ('vertices','uvs','colors'):
            self.assertEqual(len(frames[channel]),len(rebuilt[channel]))
            for accepted,current in zip(frames[channel],rebuilt[channel]):
                for a,b in zip(accepted,current):self.assertAlmostEqual(a,b,places=5)

    @requires_authored_art
    def test_smith_stone_clears_openings_working_bays_and_low_corbel(self):
        with (SMITH_ROOT/'trim.mesh.json').open('rb') as stream:
            if stream.read(64).startswith(b'version https://git-lfs.github.com/spec/v1'):
                self.skipTest('Authored smith geometry is an unhydrated LFS pointer')
        with self.assertRaisesRegex(ValueError,'Unsupported'):
            load(SMITH_ROOT)
        mesh=load(SMITH_ROOT,source_model='0x01000C1E')['SmithPlinth']
        self.assertLess(max(p[2] for p in mesh['vertices']),55.7)
        for start,end in (((0,1080,30),(0,1140,30)),((0,-25,30),(0,25,30)),
                          ((-700,-600,30),(-700,-400,30)),((700,-600,30),(700,-400,30)),
                          ((0,-1020,30),(0,-980,30))):
            self.assertFalse(intersects(mesh,start,end),(start,end))
        for start,end in (((-100,1110,30),(-90,1110,30)),((90,1110,30),(100,1110,30))):
            self.assertTrue(intersects(mesh,start,end),(start,end))
        # Exposed doorway returns need a real depth axis in their UVs; the old
        # broad-face projection collapsed them to a single texture column.
        caps=0
        for start in range(0,len(mesh['triangles']),3):
            ids=mesh['triangles'][start:start+3]
            points=[mesh['vertices'][i] for i in ids]
            if not all(abs(abs(p[0])-95)<2.5 and p[1]>1098 and p[2]<46 for p in points):
                continue
            normal=cross(subtract(points[1],points[0]),subtract(points[2],points[0]))
            if abs(normal[0])<=max(abs(normal[1]),abs(normal[2])):
                continue
            a,b,c=(mesh['uvs'][i] for i in ids)
            self.assertGreater(abs((b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0])),1e-12)
            caps+=1
        self.assertGreater(caps,0)

    @requires_authored_art
    def test_ground_floor_and_doorways_stay_open_while_stone_meets_jambs(self):
        with (ROOT/'trim.mesh.json').open('rb') as stream:
            if stream.read(64).startswith(b'version https://git-lfs.github.com/spec/v1'):
                self.skipTest('Authored stone geometry is an unhydrated LFS pointer')
        mesh=load()['TailorPlinth']
        for start,end in (((180,200,40),(260,200,40)),((350,-30,40),(350,60,40)),
                          ((20,620,40),(20,680,40)),((450,145,40),(500,145,40))):
            self.assertFalse(intersects(mesh,start,end),(start,end))
        for start,end in (((-90,650,40),(-80,650,40)),((120,650,40),(130,650,40)),
                          ((480,35,40),(480,45,40)),((480,245,40),(480,255,40))):
            self.assertTrue(intersects(mesh,start,end),(start,end))

    @requires_authored_art
    def test_tailor_fronts_stay_fixed_and_frame_backs_reach_the_wall(self):
        original=runpy.run_path(str(TOWN/'surrounds.py'))['build']
        door=without_stone(original(190,250,True))
        window=without_stone(original(100,150))
        fitted=next(data for owner,data in build(TOWN) if owner['name']=='turret')
        for data,offset,x,z in ((door,0,20,0),(window,2*len(door['vertices']),-250,100)):
            for index,(vx,vy,vz) in enumerate(data['vertices']):
                fx,fy,fz=fitted['vertices'][offset+index]
                self.assertAlmostEqual(fx,x-vx)
                self.assertAlmostEqual(fz,z+vz)
                depth=640-fy
                if vy<=-6:self.assertAlmostEqual(depth,vy-14)
                if vy>=0:self.assertGreaterEqual(depth,-1e-6)

    def test_corrupt_geometry_is_rejected_before_import(self):
        triangle={'vertices':[[0,0,0],[1,0,0],[0,1,0]],'triangles':[0,1,3],
                  'uvs':[[0,0],[1,0],[0,1]],'colors':[[1,1,1,1]]*3}
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            raw=json.dumps({name:triangle for name in ('TailorQuoins','TailorPlinth','TailorMortar')}).encode()
            (root/'trim.mesh.json').write_bytes(raw)
            (root/'payload.json').write_text(json.dumps({'schema':'mattekar.aluvian-stone-trim.v1',
                'spdx_license':'MIT','source_model':'0x01000827','sha256':hashlib.sha256(raw).hexdigest()}))
            with self.assertRaisesRegex(ValueError,'Invalid indices'):
                load(root)


if __name__=='__main__':unittest.main()
