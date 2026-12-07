"""The reference wide-room fitter (the run-time generator's parity oracle), on fixture data."""
import json
import math
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zlib

from tools.world_art import olthoi_wide_room_cache as cache,olthoi_wide_room_profile as profile
from tools.world_art import olthoi_floor_growth as growth
from tools.world_art import olthoi_offset_gallery as offset
from tools.world_art import olthoi_general_gallery as general
from tools.world_art import olthoi_room_kit as kit
from tools.world_art import olthoi_single_mouth_gallery as gallery


def mesh():
    return dict(vertices=[(0,0,0),(100,0,0),(0,100,0)],triangles=[0,2,1],
                uvs=[(0,0),(1,0),(0,1)],colors=[(.2,.3,.4,1)]*3)


class OlthoiWideRoomCacheTests(unittest.TestCase):
    def test_general_fit_follows_wide_reciprocal_hive_bays(self):
        floor, wall, crown = general.fit.GROUND, general.fit.WALL, general.fit.ROOF
        square = [(-5.,-5.), (5.,-5.), (5.,5.), (-5.,5.)]
        shapes = {1:[(0,(0.,0.,1.),0.,square), (1,(1.,0.,0.),-5.,square)],
                  2:[(0,(0.,0.,-1.),-3.,square)]}
        wide = ((-5,-5,0),(5,5,0))
        narrow = ((-2,-2,0),(2,2,4))
        boxes = {1:{1:wide, 2:narrow}, 2:{1:wide}}
        positions = [(0,0,0),(10,0,0),(0,10,0),(0,0,6),(0,20,0),(20,0,0),(0,30,0)]
        cells = {i:dict(shape=2 if i==4 else 1, position=xyz, rotation=(1,0,0,0))
                 for i,xyz in enumerate(positions,1)}
        bindings = {i:(c["shape"], (crown,) if i==4 else (floor,wall,0x080004C8)) for i,c in cells.items()}
        bindings[5] = (1,(floor,0x080004C8))  # Drawn alternate wall; unused slot elsewhere is harmless.
        links = {1:[(1,2),(1,3),(1,4)], 2:[(1,1),(1,6)], 3:[(1,1),(1,5),(1,7)],
                 4:[(1,1)], 5:[(1,3)], 6:[(2,2)], 7:[]}
        data = {0:cells}, bindings, boxes, shapes, links
        self.assertEqual(list(general.chambers(data)), [[1,2,3,4]])
        owners, records, body = {}, [], bytearray()
        with patch.object(general.fitter,"height_sampler",return_value=lambda role,u,v: .5):
            general.add_rooms(data, owners, records, body, {}, cache.pack_record)
        self.assertEqual(set(owners), {"1","2","3","4"})
        bank = records[owners["2"]["record"]]
        self.assertTrue(bank["gallery_fallback"])
        self.assertFalse(bank["whole_room"])
        self.assertEqual({p["name"] for p in bank["pieces"] if "offset" in p}, {"floor","wall"})
        self.assertTrue(bank["lights"])
        self.assertTrue(body)
        occupied = {"4":{"record":0}}
        general.add_rooms(data, occupied, [], bytearray(), {}, cache.pack_record)
        self.assertEqual(set(occupied), {"4"})
        cells[3]["position"] = (20,0,0)
        self.assertEqual(list(general.chambers(data)), [])

    def test_admission_keeps_corner_and_outlet_variant_together(self):
        def cell(position, faces):
            return dict(room=True, position=position, faces=faces)
        shared = cell([0, 0, 0], ['ground'])
        corner = cell([1, 1, 0], ['wall'])
        closed = dict(corner, faces=['wall', 'bank'])
        short = cell([2, 0, -1], ['tunnel'])
        long = cell([-2, 0, -1], ['tunnel'])
        sections = dict(corner=[corner], closed=[closed], short=[short], long=[long])
        layouts = profile.layouts(dict(shared=[shared], sections=sections,
                                      variants=dict(away=['short','corner'], toward=['long','closed'],
                                                    short_closed=['short','closed'])))
        self.assertIn(profile.ordered([closed, long, shared]), layouts)
        self.assertIn(profile.ordered([short, shared, corner]), layouts)
        self.assertIn(profile.ordered([shared, closed, short]), layouts)
        self.assertNotIn(profile.ordered([long, shared, corner]), layouts)
        self.assertNotIn(profile.ordered([closed, long, dict(shared, faces=['stone'])]), layouts)

    def test_rotated_lip_moves_exposed_tips_and_keeps_roots_attached(self):
        clearance = growth.lip_clearance([(40,-20),(-15,0),(10,20),(45,25)])
        x,y = clearance(16,0)
        self.assertGreater(x,42.)
        self.assertEqual(y,0.)
        self.assertEqual(clearance(-45,0),(-45,0))
        self.assertEqual(clearance(95,20),(95,20))

    def test_gallery_fits_only_exposed_cells_across_rotated_placements(self):
        def room(x, y, yaw):
            rotation = [math.cos(yaw/2), 0, 0, math.sin(yaw/2)]
            rows = []
            for index in (0, 1):
                rows.append(dict(cell=hex(10+index), room=True, rotation=rotation,
                                 position=[x+10*index*math.cos(yaw), y+10*index*math.sin(yaw), 4],
                                 bounds=[[-5,-5,0],[5,5,6]], faces=[[profile.fit.WALL,[1,0,0],-5,30]],
                                 portals=[dict(other=hex(11-index),bounds=[[5,-5,0],[5,5,6]])]))
            return rows
        first = room(0, 0, 0)
        spec = dict(layout=gallery.layout(first, gallery.bank_frame(first[0])),
                    fit=[dict(position=[0,0,0], group=None)])
        rotated = room(73, -81, math.pi/2)
        self.assertEqual(gallery.select(rotated, 10, spec), {'0xa': None})
        # The two gallery layouts share a seed bank. Only the matching set of
        # openings may supply spines, including after translating and rotating.
        other = room(0, 0, 0)
        other[1]['portals'][0]['bounds'][1][2] = 4
        other_spec = dict(layout=gallery.layout(other, gallery.bank_frame(other[0])))
        _, selected = offset.match(rotated, 10, [other_spec, spec])
        self.assertIs(selected, spec)
        rotated[1]['faces'][0][0] = profile.fit.GROUND
        self.assertEqual(gallery.select(rotated, 10, spec), {})
        _, selected = offset.match(rotated, 10, [other_spec, spec])
        self.assertIsNone(selected)
        first[1]['portals'][0]['bounds'][1][2] = 3
        self.assertEqual(gallery.select(first, 10, spec), {})

    def test_offset_spines_bridge_relief_seams_only_over_native_support(self):
        frame = growth.spine.Frame((200, -400, 0), (0, 1), (1, 1))
        patch = dict(cell="bank",role="floor",world_outline=[(200,400,4),(200,380,4),(180,380,4),(180,400,4)])
        floor = growth.spine.Surfaces(offset.shell_support([patch],frame))
        floor.append("relief","floor",dict(vertices=[(0,0,7),(18,0,7),(0,18,7)],triangles=[0,2,1]))
        self.assertEqual(floor.sample("floor",2,2)[2],"relief")
        point,_,owner = floor.sample("floor",19,2)
        self.assertEqual((point[2],owner),(4,"bank"))
        self.assertIsNone(floor.sample("floor",21,2))

    def test_lower_floor_spine_and_vertical_tunnel_finish_on_ramp_cheek(self):
        ground = profile.fit.GROUND
        soffit = 0x08000111
        square = [(-1,-1),(1,-1),(1,1),(-1,1)]
        def row(name, x, z, room, planes):
            return dict(cell=name, shape=1, position=(x,0,z), rotation=(1,0,0,0), room=room,
                        bounds=[[-1,-1,0],[1,1,2]], portals=[], surfaces=[hex(f) for f,n in planes],
                        faces=[(f,n,0,4) for f,n in planes],
                        patches=[(i,n,0,square) for i,(_,n) in enumerate(planes)])
        top = row("top", 0, 0, True, [(ground,(0,0,1))])
        floor = row("floor", 6, -12, True, [(ground,(0,0,1))])
        cheek = row("cheek", 9, -6, False, [(ground,(0,0,1)),(soffit,(1,0,0))])
        outside = dict(cheek, cell="outside", position=(12,0,-6))
        route = dict(name="lower", points=[[.55,0],[.65,0]], radius=8, seed=1,
                     lights=[], bury_start=True, bury_end=True)
        spec = dict(corners=[], ramp_cheeks=[[900,0,-600]], wall_organs=[], growth_bays=[],
                    spines=dict(floor=[route], crown=[]))
        def line(points, t):
            return tuple(a + (b-a)*t for a,b in zip(*points))

        def circle(radius, distance, angle, seed, fade):
            return radius*math.cos(angle), radius*math.sin(angle), (0.,0.,0.,1.)

        with tempfile.TemporaryDirectory() as directory, patch.object(offset.spine, "SOURCE", Path(directory)), \
             patch.object(offset.runpy, "run_path", return_value=dict(curve=line, section=circle)), \
             patch.object(offset.surfaces, "height_sampler", return_value=lambda *_: .5):
            (Path(directory)/"network.json").write_text('{"light_preset": {}}', encoding="ascii")
            owners = offset.generate([top, floor, cheek, outside], gallery.bank_frame(top), spec)
        self.assertEqual(set(owners), {"top","floor","cheek"})
        self.assertEqual(set(owners["cheek"]["groups"]), {"wall","floor"})
        self.assertEqual(len(owners["floor"]["spines"]["floor"]), 4)

    def test_gallery_lilacs_seat_on_relief_and_emit_into_the_room(self):
        wall = dict(vertices=[(-480,0,400),(-480,100,400),(-480,0,500)], triangles=[0,2,1])
        bank = dict(vertices=[(-220,0,150),(-120,0,100),(-220,100,150)], triangles=[0,2,1])
        groups = dict(wall=[wall], floor=[bank])
        spine = dict(point=(30,0,10), normal=(0,0,1), power=50, colour=[.4,.3,.6],
                     reach=380, falloff=1.5, scale=.8)
        owners = dict(bay=dict(groups=groups, spine_lights=[spine]), neighbor=dict(groups=groups))
        mount = dict(position=[1000,0,0], wall=[-500,10,395], bank=[-225,4,145])
        offset.fit_wall_organs(owners, dict(bay=(1000,0,0), neighbor=(0,0,0)), [mount], spine)
        self.assertNotIn("spine_lights", owners["neighbor"])
        old, high, low = kit.lights(owners["bay"], {})
        self.assertEqual(old["position"], [30,0,32])
        for spec, light, anchor, direction in zip(owners["bay"]["spine_lights"][1:], (high,low),
                (wall["vertices"][0],bank["vertices"][0]), ((1,0,0),(.5,0,1)), strict=True):
            self.assertEqual(spec["point"], anchor)
            displacement = growth.spine.subtract(light["position"], anchor)
            self.assertGreater(math.dist(displacement, (0,0,0)), 22)
            for actual, expected in zip(growth.spine.unit(displacement), growth.spine.unit(direction)):
                self.assertAlmostEqual(actual, expected)

    def test_ceiling_gill_follows_a_sloping_branch_in_a_rotated_cell(self):
        spine = growth.spine
        frame = spine.Frame((0,0,0), (0,1), (1,1))
        roof = dict(position=(0,0,0), rotation=(math.sqrt(.5),0,0,math.sqrt(.5)))
        owners = {"roof": roof}
        points = [((12*i,5*i,700.+6*i),(0,0,-1),"roof") for i in range(19)]
        spec = dict(gill=dict(at=.5,scale=.7), radius=18, seed=1)
        spine.seat_gill(owners, frame, spec, points, list(range(19)), lambda *_: (0,12,0))
        hood, membrane = kit.saved_pieces(roof,{})
        light, fill = kit.lights(roof,{})
        x,y,z,w = hood["rotation"]
        def placed(point):
            rotated = profile.fit.rotate(tuple(v*hood["scale"] for v in point),(w,x,y,z))
            return spine.add(hood["translation"],rotated)
        axis = math.radians(-33.6)
        along = profile.fit.rotate((math.cos(axis),math.sin(axis),0),(w,x,y,z))
        self.assertLess(math.dist(along,spine.unit(frame.owner_normal(roof,(12,5,6)))),1e-6)
        self.assertLess(math.dist(placed((-51.763,-108.121,213.732)),light["position"]),1e-5)
        self.assertEqual(fill["position"],light["position"])
        self.assertEqual(membrane["translation"],hood["translation"])
        self.assertTrue(membrane["motion"])
        self.assertTrue(light["spot"])
        self.assertFalse(fill["shadow"])

    def test_growth_follows_slope_and_shares_seam_in_both_owner_frames(self):
        floor = growth.spine.Surfaces()
        owners = {}
        frame = growth.spine.Frame((400, 300, 50), (0, 1), (10, 10))
        for name, start in [('left', 0), ('right', 10)]:
            corners = [(start, 0), (start+10, 0), (start+10, 10), (start, 10)]
            floor.append(name, 'floor', dict(vertices=[(x, y, x*.5) for x, y in corners],
                                             triangles=[0, 2, 1, 0, 3, 2]))
            owners[name] = dict(position=[4, start*.01-3, .5], rotation=[1, 0, 0, 0])
        points = [[x, y, 2, 6+i/10, .6, .2, .3, .4, 1]
                  for i, (x, y) in enumerate([(4, 1), (8, 9), (11, 1), (17, 8)])]
        level = dict(points=points, indices=[0, 1, 2, 1, 3, 2])
        parts = growth.fit_level(level, floor, frame, owners, (1, 1))
        self.assertEqual(set(parts), {'left', 'right'})
        for name, indices in [('left', [0, 1, 2]), ('right', [1, 3, 2])]:
            mesh_part = parts[name]
            self.assertEqual(mesh_part['triangles'], [0, 1, 2])
            for vertex, uv, color, index in zip(mesh_part['vertices'], mesh_part['uvs'],
                                                mesh_part['colors'], indices, strict=True):
                x, y, *_ = points[index]
                position = frame.local(growth.spine.world_point(owners[name], vertex))
                self.assertEqual(position, (x, y, 2 + x*.5))
                self.assertEqual(uv, points[index][3:5])
                self.assertEqual(color, points[index][5:])
        points[3][0] = 21
        with self.assertRaisesRegex(ValueError, 'no floor'):
            growth.fit_level(level, floor, frame, owners, (1, 1))

    def test_wall_span_keeps_back_material_frame_and_skips_side_wall(self):
        triangle = mesh()
        donor = dict(triangle, vertices=[(500, -497, 590)] * 3)
        owners = {
            'left': dict(reuse_group='CornerB', groups={}),
            'right': dict(reuse_group='CornerC', groups={}),
            'back': dict(groups={'wall': [triangle] * 4}),
            'side': dict(groups={'wall': [triangle] * 4}),
        }
        rows = [dict(cell='back', portals=[{'other': 'left'}, {'other': 'right'}]),
                dict(cell='side', portals=[{'other': 'left'}])]
        with tempfile.TemporaryDirectory() as folder, patch.object(cache.kit, 'SOURCE', Path(folder)):
            path = Path(folder) / 'OlthoiWideRoomSpines/wall_back.json'
            path.parent.mkdir()
            path.write_text(json.dumps([donor] * 4), encoding='ascii')
            cache.kit.fit_wall_spans(owners, rows)
        back = cache.pack_record(owners['back'], {}, bytearray())['pieces'][0]
        self.assertEqual(back['translation'], [0, 1000, 0])
        self.assertEqual(back['material'], cache.kit.WIDE + 'M_CornerB_wall')
        self.assertEqual(owners['side']['groups']['wall'], [triangle] * 4)

    def test_binary_mesh_round_trip_and_invalid_channels(self):
        data=mesh()
        raw=cache.encode_levels([data]*4)
        offset=0
        for _ in range(4):
            self.assertEqual(struct.unpack_from('<II',raw,offset),(3,3))
            offset+=8
            values=struct.unpack_from('<27f',raw,offset)
            self.assertEqual(values[9:12],(100,0,0))
            offset+=108
            self.assertEqual(struct.unpack_from('<3I',raw,offset),(0,2,1))
            offset+=12
        self.assertEqual(offset,len(raw))
        with self.assertRaises(ValueError):cache.encode_levels([dict(data,triangles=[0,9,1])]*4)
        with self.assertRaises(ValueError):cache.encode_levels([dict(data,colors=[])]*4)
        with self.assertRaises(ValueError):cache.encode_levels([dict(data,vertices=[(float('nan'),0,0)]*3)]*4)

    def test_sanctuary_light_follows_the_wet_film_and_ceiling_only(self):
        phase = dict(RibbonPhase=4.2, SettlingStart=-100.)
        bridge = dict(name="CornerB_LowerBridge", finish="gel", parameters=phase)
        groups = dict(CornerB=dict(pieces=[bridge], lights=[]))
        owner = dict(groups={}, reuse_group="CornerB", bank_gel_seat=[12,-9,32],
                     sanctuary_canopy=True, spines={role:[mesh()]*4 for role in ("floor","crown","jambs")})
        record = cache.pack_record(owner,groups,bytearray())
        pieces = {p["name"]:p for p in record["pieces"]}
        wet = pieces["CornerB_LowerBridge"]
        film = pieces["CornerB_LowerBridge_film"]
        self.assertEqual((film["asset"],film["parameters"]), (wet["asset"],wet["parameters"]))
        self.assertTrue(film["no_shadow"])
        self.assertEqual(pieces["spine_floor"]["material"],kit.ROOT+"OlthoiTunnel/M_floor")
        self.assertEqual(pieces["spine_crown"]["material"],pieces["spine_jambs"]["material"])
        self.assertEqual(pieces["spine_jambs"]["parameters"]["JambRise"],1.)
        self.assertTrue(any(l["position"]==owner["bank_gel_seat"] for l in record["lights"]))
        del owner["bank_gel_seat"],owner["sanctuary_canopy"]
        plain = cache.pack_record(owner,groups,bytearray())
        self.assertFalse(plain["lights"])
        self.assertFalse(any(p.get("gel_film") for p in plain["pieces"]))

    def test_writer_deduplicates_geometry_but_binds_actual_finishes(self):
        row=dict(cell='0x00010100',room=True,shape=7,position=[0,0,0],rotation=[1,0,0,0],
                 surfaces=['0x080004C6'],patches=[],portals=[])
        second=dict(row,cell='0x00020100')
        data=({}, {0x10100:(7,[0x080004C6]),0x20100:(7,[0x080004C6])},{},{7:[(0,(0,0,1),0,[])]*2},{})
        record=dict(groups={},spines={'ramp_test':[mesh()]*4},
                    spine_lods={'ramp_test':dict(swaps_cm=[2500,6000,15000])})
        calls=[]
        def generate(rows,ramps):
            calls.append(rows)
            return {rows[0]['cell']:record}
        with tempfile.TemporaryDirectory() as folder,patch.object(cache.kit,'manifest',return_value={}),\
             patch.object(offset.spine,'SOURCE',Path(folder)),\
             patch.object(cache.survey,'survey_data',side_effect=lambda _,cell:[row if cell==0x10100 else second]),\
             patch.object(cache.profile,'describe',return_value=['accepted']),\
             patch('tools.world_art.olthoi_ramp_spine_fit.context',return_value=(row,row,row)):
            output=Path(folder)/'cache.bin'
            dressing = Path(folder)/'Sanctuary'
            dressing.mkdir()
            for profile_path in (offset.STEPPED_PROFILE, offset.DESCENDING_PROFILE):
                (dressing/profile_path.name).write_text('{}', encoding='ascii')
            result=cache.build(Path(folder),output,data=data,accepted=[['accepted']],generate=generate)
            self.assertEqual(result,dict(cells=2,records=1))
            self.assertEqual(len(calls),1)
            raw=output.read_bytes()
            magic,version,size=cache.HEADER.unpack_from(raw)
            self.assertEqual((magic,version),(b'ACOF',1))
            index=json.loads(raw[16:16+size])
            self.assertEqual(index['cells'][str(0x10100)]['surfaces'],[0x080004C6])
            piece=index['records'][0]['pieces'][0]
            body=raw[16+size:]
            decoded=zlib.decompress(body[piece['offset']:piece['offset']+piece['size']])
            self.assertEqual(decoded,cache.encode_levels([mesh()]*4))

    def test_seed_needs_actual_perforated_hive_floor(self):
        patches=[(0,(0,0,1),0,[])]*2
        self.assertTrue(profile.candidate(patches,[0x080004C6]))
        self.assertFalse(profile.candidate(patches,[0x08000112]))
        self.assertFalse(profile.candidate(patches[:1],[0x080004C6]))


if __name__=='__main__':unittest.main()
