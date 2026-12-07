"""Reuse original jamb components without copying unrelated floor routes."""
import copy
import math
import unittest

from tools.world_art import olthoi_entrance_fit as entrance
from tools.world_art import olthoi_patch_fit as fit
from tools.world_art import olthoi_spine_fit as spines


def mesh(points):
    return dict(vertices=points,triangles=list(range(len(points))),uvs=[(0.,0.)]*len(points),colors=[(1.,.12,1.,1.)]*len(points))


def fixture(rotated=False):
    q = math.sqrt(.5)
    room = dict(cell="room",room=True,shape=11,position=(180.,-210.,-6.),rotation=(q,0,0,q) if rotated else (1,0,0,0),
                bounds=((-5,-5,0),(5,5,6)),groups={},faces=[(fit.WALL,(1,0,0),-5,27.),(fit.GROUND,(.5144957,0,.8574929),0,29.)],
                portals=[dict(other="tunnel",bounds=((-5,-2.33928,3.),(-5,2.33928,3.75)))])
    tunnel = dict(cell="tunnel",room=False,shape=22,position=(180.,-220.,-6.) if rotated else (170.,-210.,-6.),
                  rotation=(-q,0,0,q) if rotated else (0,0,0,1),bounds=((-5,-2.667,0),(-3,2.667,3.75)),
                  faces=[(0x08000110,(0,1,0),-2.3,4.),(0x08000112,(0,0,1),0,9.),(0x08000113,(0,0,-1),-3.75,6.)],
                  portals=[dict(other="room")])
    jambs = mesh([(-300,0,0),(-495,230,0),(-495,145,375),
                  (-300,0,0),(-495,-230,0),(-495,-145,375),
                  (0,0,0),(100,0,0),(100,100,0)])
    throat = mesh([(0,500,375),(10,335,375),(-10,335,375)])
    original = dict(floor_spines_MouthB=[copy.deepcopy(jambs) for _ in range(4)],floor_spines_CeilingB=[copy.deepcopy(throat) for _ in range(4)])
    return room,tunnel,original


class OlthoiEntranceFitTests(unittest.TestCase):
    def test_selects_complete_risers_and_preserves_packed_fields(self):
        room,tunnel,source = fixture()
        data = source["floor_spines_MouthB"][0]
        data["uvs"] = [(i/24.,.5) for i in range(len(data["vertices"]))]
        selected = entrance.risers(data)
        self.assertEqual(selected["vertices"],data["vertices"][:6])
        self.assertEqual(selected["uvs"],data["uvs"][:6])
        self.assertEqual(selected["colors"],data["colors"][:6])
        self.assertEqual(selected["triangles"],list(range(6)))
        data["triangles"] = [0,1,2]
        with self.assertRaisesRegex(ValueError,"two complete"):
            entrance.risers(data)

    def test_rotated_entrance_seats_continuation_with_its_tunnel_owner(self):
        for rotated in (False,True):
            room,tunnel,source = fixture(rotated)
            owners = {"room":dict(room)}
            entrance.attach(owners,[room,tunnel],source)
            self.assertEqual(owners["room"]["spines"]["jambs"][0]["triangles"],[0,2,1,3,5,4])
            levels = owners["tunnel"]["spines"]["throat"]
            self.assertEqual(len(levels),4)
            actual = spines.world_point(tunnel,levels[0]["vertices"][0])
            expected = spines.world_point(room,(-500.,0.,375.))
            for a,b in zip(actual,expected):
                self.assertAlmostEqual(a,b)

    def test_sloping_throat_follows_floor_from_the_room_lip(self):
        room,tunnel,source = fixture(rotated=True)
        # The portal is at local X=-5 m. From there the floor drops 60 cm/m.
        scale = math.hypot(.6,1.)
        tunnel["faces"][1] = (0x08000112,(.6/scale,0,1/scale),-3/scale,9.)
        self.assertFalse(entrance.entrances([room,tunnel]))
        owners = {"room":dict(room)}
        entrance.attach(owners,[room,tunnel],source,slopes={tunnel["cell"]})
        lip,inside,_ = owners["tunnel"]["spines"]["throat"][0]["vertices"]
        self.assertAlmostEqual(lip[2],375.)
        self.assertAlmostEqual(inside[2]-lip[2],-.6*(inside[0]-lip[0]))
        self.assertLess(inside[2],lip[2])

    def test_changed_finish_or_aperture_keeps_native_entrance(self):
        room,tunnel,source = fixture()
        for changed in ("finish","portal"):
            candidate = copy.deepcopy(room)
            if changed == "finish":
                candidate["faces"][1] = (0x08000112,(.5144957,0,.8574929),0,29.)
            else:
                candidate["portals"][0]["bounds"] = ((-5,-3,3),(-5,3,3.75))
            owners = {"room":dict(candidate)}
            entrance.attach(owners,[candidate,tunnel],source)
            self.assertNotIn("spines",owners["room"])
        tunnel["bounds"] = ((-5,-2.667,0),(-4.5,2.667,3.75))
        with self.assertRaisesRegex(ValueError,"leaves its adjoining"):
            entrance.attach({"room":dict(room)},[room,tunnel],source)

    def test_missing_return_portal_or_wrong_ceiling_keeps_native(self):
        room,tunnel,source = fixture()
        for changed in ("portal","height"):
            candidate = copy.deepcopy(tunnel)
            if changed == "portal":
                candidate["portals"] = []
            else:
                candidate["faces"][-1] = (0x08000113,(0,0,-1),-2.5,6.)
            owners = {"room":dict(room)}
            entrance.attach(owners,[room,candidate],source)
            self.assertNotIn("spines",owners["room"])


if __name__ == "__main__":
    unittest.main()
