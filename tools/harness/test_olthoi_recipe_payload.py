"""The wide-room recipe payload carries the fitters' authored inputs losslessly (#4432)."""
import hashlib
import json
from pathlib import Path
import random
import tempfile
import unittest
from unittest import mock

# The payload tool is an authoring tool (Pillow, in tools/harness/requirements.txt); skip cleanly
# where it is not installed rather than fail.
try:
    from PIL import Image  # noqa: F401
    _HAVE_PILLOW = True
except ImportError:
    _HAVE_PILLOW = False
# Outside the guard: a broken project import must fail, not skip.
from tools.world_art import audition_olthoi_room, olthoi_entrance_fit as entrance, olthoi_recipe_payload as payload


def mesh(z, offset=0.):
    """Two triangles; the second vertex is not a float32 value."""
    return dict(vertices=[[offset, 0., z], [offset+100.1, 0., z], [offset, 100., z], [offset+100., 100., z]],
                uvs=[[0., 0.], [1., 0.], [0., 1.], [1., 1.]], colors=[[1., 0., 0., 1.]]*4, triangles=[0, 1, 2, 1, 3, 2])


def mouth(level):
    """Two climbing risers and one floor run, as the gallery donor has them."""
    parts = [mesh(400.+level, 0.), mesh(450.+level, 500.), mesh(0., 1000.)]
    result = dict(vertices=[], uvs=[], colors=[], triangles=[])
    for part in parts:
        start = len(result["vertices"])
        result["triangles"].extend(i+start for i in part["triangles"])
        for key in ("vertices", "uvs", "colors"):
            result[key].extend(part[key])
    return result


def write(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value), encoding="ascii")


def fixture(root):
    from PIL import Image

    dungeons, profiles = root / "Dungeons", root / "profiles"
    noise = random.Random(4432)
    for _, folder, _, _ in payload.RELIEF_MAPS:
        image = Image.new("RGB", (24, 16))
        image.putdata([tuple(noise.randrange(256) for _ in range(3)) for _ in range(24*16)])
        target = dungeons / "OlthoiHive/Recipe/exports" / folder / "surface.png"
        target.parent.mkdir(parents=True)
        image.save(target)
    write(dungeons / "OlthoiHive/modules.json", dict(groups=dict(CornerA=dict(pieces=[
        dict(name="CornerA_Wall", finish="wall"), dict(name="CornerA_Ground", finish="ground")]))))
    write(dungeons / "OlthoiHive/Meshes/CornerA_Wall.json", dict(levels=[mesh(10.)]))
    for arm in ("arm_x", "arm_y"):
        for finish in ("bed", "veins"):
            write(dungeons / "OlthoiTunnel/Meshes" / f"{arm}_{finish}.json", dict(levels=[mesh(320.)]))
    spines = dungeons / "OlthoiWideRoomSpines"
    write(spines / "network.json", dict(light_preset=dict(power=1.5)))
    for name in payload.SANCTUARY_NAMES:
        write(spines / "Sanctuary" / (name + ".json"), dict(name=name))
    for name in payload.PROFILE_NAMES:
        write(profiles / (name + ".json"), dict(variants=[name], scale=.62))
    for name in ("back", "entrance"):
        write(spines / f"wall_{name}.json", [mesh(z) for z in (0., 1., 3., 7.)])
    write(spines / "floor_growth.json", dict(half_cm=1500., groups=dict(chitin=[
        dict(points=[[1.5, 2., 3., 0., 0., 1., .3, .8, 1.]]*3, indices=[0, 1, 2])]*4)))
    write(dungeons / "IncunabulaBridge/platform_fans.json", dict(rim=[1, 2]))
    donor = json.dumps(dict(floor_spines_MouthB=[mouth(level) for level in range(4)],
                            floor_spines_CeilingB=[mesh(360.+level) for level in range(4)])).encode("ascii")
    (dungeons / "OlthoiGallery").mkdir(parents=True)
    (dungeons / "OlthoiGallery/geometry.mesh.json").write_bytes(donor)
    write(dungeons / "OlthoiGallery/payload.json", dict(files={"geometry.mesh.json": hashlib.sha256(donor).hexdigest()}))
    return dungeons, profiles


def flat(values):
    return [v for item in values for v in item] if isinstance(values[0], list) else list(values)


@unittest.skipUnless(_HAVE_PILLOW, 'Pillow unavailable (the recipe payload is an authoring tool)')
class OlthoiRecipePayloadTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.dungeons, self.profiles = fixture(self.root)

    def build(self):
        output = self.root / "out/recipe_payload.bin"
        payload.build(output, self.dungeons, self.profiles)
        return output.read_bytes()

    def test_relief_reproduces_the_fitters_height_sampler(self):
        sections = payload.unpack(self.build())
        with mock.patch.object(audition_olthoi_room, "MAPS", self.dungeons / "OlthoiHive/Recipe/exports"):
            sample = audition_olthoi_room.height_sampler()
        for role, *_ in payload.RELIEF_MAPS:
            kind, raw = sections["relief/" + role]
            self.assertEqual(kind, payload.RELIEF)
            width, height = int.from_bytes(raw[:4], "little"), int.from_bytes(raw[4:8], "little")
            pixels = raw[8:]
            self.assertEqual((width, height, len(pixels)), (24, 16, 24*16))
            for u, v in ((.0, .0), (.37, .81), (1.6, -.25), (.999, .5)):
                # The sampler's bilinear, wrapped read over the baked green channel.
                x, y = (u % 1)*(width-1), (v % 1)*(height-1)
                ix, iy = int(x // 1), int(y // 1)
                fx, fy = x-ix, y-iy
                values = [pixels[min(iy+dy, height-1)*width+min(ix+dx, width-1)]/255 for dy in range(2) for dx in range(2)]
                expected = (values[0]*(1-fx)+values[1]*fx)*(1-fy)+(values[2]*(1-fx)+values[3]*fx)*fy
                self.assertEqual(sample(role, u, v), expected)

    def test_meshes_round_trip_exactly_and_narrow_only_when_lossless(self):
        sections = payload.unpack(self.build())
        levels = payload.decode_levels(sections["mesh/wall_back"][1])
        source = json.loads((self.dungeons / "OlthoiWideRoomSpines/wall_back.json").read_text())
        self.assertEqual(len(levels), 4)
        for level, original in zip(levels, source):
            for name in payload.MESH_CHANNELS:
                self.assertEqual(level[name][1], flat(original[name]))
        raw = sections["mesh/hive/CornerA_Wall"][1]
        self.assertEqual(set(payload.decode_levels(raw)[0]), {"vertices", "triangles"})
        self.assertIn(b"vertices\x02\x03", raw)  # 100.1 needs float64
        self.assertIn(b"uvs\x01\x02", sections["mesh/gallery/CeilingB"][1])
        self.assertNotIn("mesh/hive/CornerA_Ground", sections)
        growth = payload.decode_levels(sections["mesh/floor_growth/chitin"][1])
        self.assertEqual(growth[0]["points"][0], 9)
        self.assertEqual(json.loads(sections["json/floor_growth"][1]), dict(half_cm=1500.))

    def test_swaps_and_json_match_the_fitters_own_measures(self):
        sections = payload.unpack(self.build())
        def doubles(name):
            raw = sections[name][1]
            count = int.from_bytes(raw[:4], "little")
            return list(memoryview(raw[4:]).cast("d"))[:count]
        walls = json.loads((self.dungeons / "OlthoiWideRoomSpines/wall_entrance.json").read_text())
        self.assertEqual(doubles("swaps/wall_entrance"), payload.lod_plan(walls))
        donor = json.loads((self.dungeons / "OlthoiGallery/geometry.mesh.json").read_text())
        jambs = [entrance.risers(level) for level in donor["floor_spines_MouthB"]]
        self.assertEqual(doubles("swaps/gallery/jambs"), payload.lod_plan(jambs))
        self.assertEqual(json.loads(sections["json/profile/olthoi_offset_gallery"][1])["scale"], .62)

    def test_build_is_deterministic_and_refuses_a_changed_donor(self):
        self.assertEqual(self.build(), self.build())
        with (self.dungeons / "OlthoiGallery/geometry.mesh.json").open("ab") as stream:
            stream.write(b" ")
        with self.assertRaises(ValueError):
            self.build()


if __name__ == "__main__":
    unittest.main()
