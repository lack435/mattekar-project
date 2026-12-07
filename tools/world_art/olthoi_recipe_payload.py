"""Bake the authored, DAT-free inputs of the wide Olthoi room fit into one payload (#4432).

    python -m tools.world_art.olthoi_recipe_payload            # writes the default payload
    python -m tools.world_art.olthoi_recipe_payload --output out/olthoi-port/recipe.bin

The run-time generator (AcOlthoiWideRoomRecipe.cpp) reads this file instead of the
SourceArt tree: the blurred relief maps the patch fitter samples, the authored meshes the
fitters place or measure, the small JSON profiles, and the swap distances of meshes that
are only ever placed as authored. Nothing here comes from the player's DATs.

ACOR v1, little-endian: a 16-byte <4sIII header (magic, version, section count, 0), then
per section <BB kind and name length, the ASCII name, <QQQ body offset, stored size and
raw size. The body holds each section zlib-compressed. Kinds:
  1 relief  <II width, height, then one byte per pixel (the blurred map's G channel)
  2 levels  <I level count; per level <B channel count; per channel <B name length, name,
            <BBI type (1 float32, 2 float64, 3 uint32), stride, scalar count, then data.
            A float channel is float32 only when every value survives that exactly.
  3 json    UTF-8 JSON, compact separators, key order kept
  4 doubles <I count, then float64 values
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

from tools.world_art import olthoi_entrance_fit as entrance
from ue.Tools import dungeon_lod_budget as budget

REPO = Path(__file__).resolve().parents[2]
DUNGEONS = REPO / "ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons"
PROFILES = Path(__file__).resolve().parent
DEFAULT_OUTPUT = DUNGEONS / "OlthoiWideRooms/recipe_payload.bin"
MAGIC = b"ACOR"
VERSION = 1
HEADER = struct.Struct("<4sIII")
ENTRY = struct.Struct("<QQQ")
RELIEF, LEVELS, JSON, DOUBLES = 1, 2, 3, 4
FLOAT32, FLOAT64, UINT32 = 1, 2, 3
# The relief folders and blur widths of audition_olthoi_room.height_sampler.
RELIEF_MAPS = (("floor", "olthoi-worked-floor-v2", 300., 12.),
               ("crown", "olthoi-pincer-crown-v1", 450., 8.),
               ("wall", "olthoi-wall-relief-v8", 750., 3.))
PROFILE_NAMES = ("olthoi_wide_room_profile", "olthoi_single_mouth_gallery", "olthoi_offset_gallery",
                 "olthoi_stepped_gallery", "olthoi_descending_gallery")
SANCTUARY_NAMES = ("olthoi_stepped_gallery", "olthoi_descending_gallery")
MESH_CHANNELS = ("vertices", "uvs", "colors", "triangles")


def _strides(key):
    return {"vertices": 3, "uvs": 2, "colors": 4, "triangles": 1, "indices": 1}.get(key)


def _encode_channel(name, values, stride):
    flat = [v for item in values for v in item] if stride > 1 else list(values)
    if stride and len(flat) != len(values) * stride:
        raise ValueError(f"Channel {name} is not {stride} wide")
    if name in ("triangles", "indices"):
        if any(not isinstance(v, int) or v < 0 or v > 0xFFFFFFFF for v in flat):
            raise ValueError(f"Channel {name} holds invalid indices")
        kind, data = UINT32, struct.pack(f"<{len(flat)}I", *flat)
    else:
        doubles = [float(v) for v in flat]
        narrow = struct.pack(f"<{len(doubles)}f", *doubles) if all(abs(v) < 3e38 for v in doubles) else None
        if narrow is not None and list(struct.unpack(f"<{len(doubles)}f", narrow)) == doubles:
            kind, data = FLOAT32, narrow
        else:
            kind, data = FLOAT64, struct.pack(f"<{len(doubles)}d", *doubles)
    encoded = name.encode("ascii")
    return struct.pack("<B", len(encoded)) + encoded + struct.pack("<BBI", kind, stride, len(flat)) + data


def encode_levels(levels, channels=MESH_CHANNELS, strides=None):
    """Levels of named channels; a level without a requested channel is an error."""
    output = bytearray(struct.pack("<I", len(levels)))
    for level in levels:
        output.extend(struct.pack("<B", len(channels)))
        for name in channels:
            stride = (strides or {}).get(name) or _strides(name)
            output.extend(_encode_channel(name, level[name], stride))
    return bytes(output)


def encode_relief(image):
    green = image.getchannel("G")
    return struct.pack("<II", green.width, green.height) + green.tobytes()


def relief_image(dungeons, folder, repeat, width):
    from PIL import Image, ImageFilter

    image = Image.open(dungeons / "OlthoiHive/Recipe/exports" / folder / "surface.png").convert("RGB")
    # Exactly the filter height_sampler applies: blur the RGB image, then read G.
    return image.filter(ImageFilter.GaussianBlur(image.width * width / repeat))


def compact(value):
    return json.dumps(value, separators=(",", ":"), allow_nan=False).encode("ascii")


def lod_plan(levels):
    triangles = [[[mesh["vertices"][i] for i in mesh["triangles"][at:at+3]]
                  for at in range(0, len(mesh["triangles"]), 3)] for mesh in levels]
    return budget.swap_distances([budget.surface_move(a, b) for a, b in zip(triangles, triangles[1:])])


def _read_json(path):
    return json.loads(Path(path).read_bytes())


def sections(dungeons=DUNGEONS, profiles=PROFILES):
    """(kind, name, raw bytes) in a fixed order."""
    result = []
    for role, folder, repeat, width in RELIEF_MAPS:
        result.append((RELIEF, "relief/" + role, encode_relief(relief_image(dungeons, folder, repeat, width))))
    modules = _read_json(dungeons / "OlthoiHive/modules.json")
    result.append((JSON, "json/modules", compact(modules)))
    spines = dungeons / "OlthoiWideRoomSpines"
    result.append((JSON, "json/network", compact(_read_json(spines / "network.json"))))
    for name in PROFILE_NAMES:
        result.append((JSON, "json/profile/" + name, compact(_read_json(profiles / (name + ".json")))))
    for name in SANCTUARY_NAMES:
        result.append((JSON, "json/sanctuary/" + name, compact(_read_json(spines / "Sanctuary" / (name + ".json")))))
    gallery = dungeons / "OlthoiGallery"
    payload = _read_json(gallery / "payload.json")
    result.append((JSON, "json/gallery_payload", compact(payload)))
    result.append((JSON, "json/platform_fans", compact(_read_json(dungeons / "IncunabulaBridge/platform_fans.json"))))
    # The wall field reads level 0 of the hive's saved wall pieces: positions and faces only.
    pieces = sorted({piece["name"] for group in modules["groups"].values() for piece in group["pieces"]
                     if piece["finish"] in ("wall", "join", "lower")})
    for name in pieces:
        level = _read_json(dungeons / "OlthoiHive/Meshes" / (name + ".json"))["levels"][0]
        result.append((LEVELS, "mesh/hive/" + name, encode_levels([level], ("vertices", "triangles"))))
    # Ramp feeds read the straight tunnel arms' level 0, including the vein mask colour.
    for arm in ("arm_x", "arm_y"):
        for finish in ("bed", "veins"):
            level = _read_json(dungeons / "OlthoiTunnel/Meshes" / f"{arm}_{finish}.json")["levels"][0]
            result.append((LEVELS, f"mesh/tunnel/{arm}_{finish}", encode_levels([level], ("vertices", "triangles", "colors"))))
    # The gallery donor, checked against its own payload pin as the route cache does.
    raw = (gallery / "geometry.mesh.json").read_bytes()
    if hashlib.sha256(raw).hexdigest() != payload["files"]["geometry.mesh.json"]:
        raise ValueError("Gallery entrance donor does not match its payload")
    original = json.loads(raw)
    mouth, canopy = original["floor_spines_MouthB"], original["floor_spines_CeilingB"]
    result.append((LEVELS, "mesh/gallery/MouthB", encode_levels(mouth)))
    result.append((LEVELS, "mesh/gallery/CeilingB", encode_levels(canopy)))
    result.append((DOUBLES, "swaps/gallery/jambs", _doubles(lod_plan([entrance.risers(level) for level in mouth]))))
    result.append((DOUBLES, "swaps/gallery/throat", _doubles(lod_plan(canopy))))
    for name in ("back", "entrance"):
        levels = _read_json(spines / f"wall_{name}.json")
        result.append((LEVELS, "mesh/wall_" + name, encode_levels(levels)))
        result.append((DOUBLES, "swaps/wall_" + name, _doubles(lod_plan(levels))))
    growth = _read_json(spines / "floor_growth.json")
    result.append((JSON, "json/floor_growth", compact({k: v for k, v in growth.items() if k != "groups"})))
    for finish, levels in growth["groups"].items():
        result.append((LEVELS, "mesh/floor_growth/" + finish,
                       encode_levels(levels, ("points", "indices"), {"points": 9, "indices": 1})))
    return result


def _doubles(values):
    return struct.pack(f"<I{len(values)}d", len(values), *values)


def pack(entries):
    table, body = bytearray(), bytearray()
    names = set()
    for kind, name, raw in entries:
        encoded = name.encode("ascii")
        if name in names or not 0 < len(encoded) < 256:
            raise ValueError("Recipe section names are unique ASCII of 1-255 bytes")
        names.add(name)
        stored = zlib.compress(raw, 9)
        table.extend(struct.pack("<BB", kind, len(encoded)) + encoded + ENTRY.pack(len(body), len(stored), len(raw)))
        body.extend(stored)
    return HEADER.pack(MAGIC, VERSION, len(entries), 0) + bytes(table) + bytes(body)


def unpack(data):
    """name -> (kind, raw bytes): the reader the test and any Python consumer use."""
    magic, version, count, _ = HEADER.unpack_from(data)
    if magic != MAGIC or version != VERSION:
        raise ValueError("Not an ACOR v1 recipe payload")
    cursor, entries = HEADER.size, []
    for _ in range(count):
        kind, length = struct.unpack_from("<BB", data, cursor)
        name = data[cursor+2:cursor+2+length].decode("ascii")
        cursor += 2 + length
        entries.append((kind, name, *ENTRY.unpack_from(data, cursor)))
        cursor += ENTRY.size
    result = {}
    for kind, name, offset, stored, size in entries:
        raw = zlib.decompress(data[cursor+offset:cursor+offset+stored])
        if len(raw) != size:
            raise ValueError(f"Recipe section {name} has the wrong size")
        result[name] = (kind, raw)
    return result


def decode_levels(raw):
    """The inverse of encode_levels: a list of {channel: flat list}."""
    (count,), cursor, levels = struct.unpack_from("<I", raw), 4, []
    for _ in range(count):
        channels, cursor = raw[cursor], cursor + 1
        level = {}
        for _ in range(channels):
            length = raw[cursor]
            name = raw[cursor+1:cursor+1+length].decode("ascii")
            kind, stride, scalars = struct.unpack_from("<BBI", raw, cursor + 1 + length)
            cursor += 1 + length + 6
            code, width = {FLOAT32: ("f", 4), FLOAT64: ("d", 8), UINT32: ("I", 4)}[kind]
            level[name] = (stride, list(struct.unpack_from(f"<{scalars}{code}", raw, cursor)))
            cursor += scalars * width
        levels.append(level)
    if cursor != len(raw):
        raise ValueError("Trailing bytes after recipe levels")
    return levels


def build(output, dungeons=DUNGEONS, profiles=PROFILES):
    data = pack(sections(dungeons, profiles))
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + ".tmp")
    temporary.write_bytes(data)
    temporary.replace(output)
    return len(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()
    size = build(args.output)
    print("OLTHOI_RECIPE_PAYLOAD", args.output, size, "bytes")


if __name__ == "__main__":
    main()
