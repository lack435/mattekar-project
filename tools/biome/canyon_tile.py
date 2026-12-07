"""Encode the raster fields and block-local scenery recipe for a canyon landblock.

The player can address a single independently deflated block in the regional
file. Shared shrub meshes and the generated relief mesh are not part of a tile.
"""
import json
from pathlib import Path
import struct
from tempfile import NamedTemporaryFile
import zlib

HEADER = struct.Struct("<4sHH32s")  # magic, version, block count, inputs and recipe SHA-256
ENTRY = struct.Struct("<HIII")  # landblock, byte offset, stored size, raw size
COUNT = struct.Struct("<I")
PLANTS = ("gold", "olive", "sage", "rust", "rosette", "wood", "lichen")
PLANT = struct.Struct("<4fB")  # x, y, uniform scale, yaw, kit variant
GRAVEL = struct.Struct("<6fB")  # x, y, radius, aspect, rise, yaw, kit variant
GRASS = struct.Struct("<4f")
CHIPS = struct.Struct("<4fB")
PLATE = struct.Struct("<6fI")  # x, y, major/minor radii, rise, yaw, profile seed


def encode(paint, banks, weight, scenery):
    raw = bytearray()
    for field, shape in ((paint, (128, 128, 4)), (banks, (128, 128, 4)), (weight, (128, 128))):
        if field.shape != shape or field.dtype.name != "uint8":
            raise ValueError(f"Invalid canyon raster: {field.shape}, {field.dtype}")
        raw.extend(field.tobytes())
    groups = [(PLANT, scenery["canyon_plants"][kind]) for kind in PLANTS]
    wash = scenery["wash_gravel"]
    groups.extend(((GRAVEL, wash["stones"]), (GRASS, scenery["grass"] + wash["grass"]),
                   (CHIPS, scenery["chip_patches"]), (PLATE, scenery["plates"])))
    for record, rows in groups:
        raw.extend(COUNT.pack(len(rows)))
        for row in rows:
            raw.extend(record.pack(*row))
    return raw


def write_chunk(target, tiles, identity):
    """Import the offline solver's tiles. Publish the index with its matching bytes."""
    import numpy as np

    tiles = sorted(tiles, key=lambda tile: tile.stem)
    target = Path(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    with NamedTemporaryFile(dir=target.parent, suffix=".tmp", delete=False) as output:
        temporary = Path(output.name)
    try:
        with temporary.open("wb") as output:
            output.write(HEADER.pack(b"ACCN", 1, len(tiles), identity))
            output.write(bytes(ENTRY.size * len(tiles)))
            entries = []
            for tile in tiles:
                word = int(tile.stem, 16)
                with np.load(tile, allow_pickle=False) as data:
                    raw = encode(data["paint"], data["banks"], data["weight"],
                                 json.loads(data["scenery"].tobytes()))
                block = zlib.compress(raw)
                entries.append(ENTRY.pack(word, output.tell(), len(block), len(raw)))
                output.write(block)
            output.seek(HEADER.size)
            output.writelines(entries)
        temporary.replace(target)
    finally:
        temporary.unlink(missing_ok=True)


def current(target, identity):
    """A current tier has the right inputs and a complete, seekable block directory."""
    try:
        with target.open("rb") as source:
            magic, version, count, saved = HEADER.unpack(source.read(HEADER.size))
            if (magic, version, saved) != (b"ACCN", 1, identity) or not count:
                return False
            offset = HEADER.size + count * ENTRY.size
            last_word = -1
            for _ in range(count):
                word, start, stored, raw = ENTRY.unpack(source.read(ENTRY.size))
                if word <= last_word or start != offset or not stored or raw < 128 * 128 * 9:
                    return False
                offset += stored
                last_word = word
            return source.seek(0, 2) == offset
    except (FileNotFoundError, struct.error):
        return False
