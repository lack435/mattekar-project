"""Refresh the Obsidian Plains surface and landblock dressing for developer staging."""
import argparse
import hashlib
from io import BytesIO
import json
import math
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import zlib

ROOT = Path(__file__).resolve().parents[2]
CONTENT_PATH = Path("Mattekar/Rendition/BiomeObsidian/plains.acob")
WORLD_ART = ROOT / "ue/SourceArt/Mattekar/Rendition/WorldArt"
SITES = WORLD_ART / "ObsidianPlains/landmarks.json"
HEADER = struct.Struct("<4s32sI")
PIECE = struct.Struct("<BHHfHbbHH")
MAGIC = b"ACO1"


def source_identity(assets):
    sources = [Path(__file__).with_name(name + ".py") for name in (
        "obsidian_tier", "obsidian_surface", "obsidian_scatter", "canyon_drainage", "scenery_footprints_v1")]
    sources.extend((SITES, ROOT / "tools/map/p0_spike.py", ROOT / "tools/terrain_conformance/terrain_model.py"))
    digest = hashlib.sha256()
    for path in sources:
        digest.update(hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).digest())
    for name in ("terrain_world.bin", "biome_scenery_footprints_v1.acbf"):
        with (assets / name).open("rb") as stream:
            digest.update(hashlib.file_digest(stream, "sha256").digest())
    return digest.digest()


def current(target, identity):
    if not target.is_file():
        return False
    with target.open("rb") as stream:
        header = stream.read(HEADER.size)
        if len(header) != HEADER.size:
            return False
        magic, source, checksum = HEADER.unpack(header)
        return magic == MAGIC and source == identity and zlib.crc32(stream.read()) == checksum


def landblocks(x, north, radius):
    return {(bx << 8) | by
            for bx in range(math.floor((x-radius)/192), math.floor((x+radius)/192)+1)
            for by in range(math.floor((north-radius)/192), math.floor((north+radius)/192)+1)}


def fitted_pieces(assets, centre):
    from tools.biome import scenery_footprints_v1 as scenery
    from tools.biome.canyon_drainage import Elevations
    from tools.biome.obsidian_scatter import scatter
    cx, cy, _ = centre
    terrain = Elevations(assets / "terrain_world.bin")
    targets = landblocks(cx, -cy, 84)
    footprints = scenery.read(assets / scenery.ARTIFACT_NAME, required_targets=tuple(sorted(targets)))
    if footprints.failed_words:
        raise ValueError("Incomplete scenery footprints at Golem Vent")

    def fit(east, north):
        word = int(east//192)*256 + int(north//192)
        bit = int(north%192/1.5)*128 + int(east%192/1.5)
        if footprints.fine_masks[128][word] & (1 << bit):
            return None
        z = float(terrain.sample(east, north))
        dx = (terrain.sample(east+.05, north)-z)/.05
        dy = (terrain.sample(east, north+.05)-z)/.05
        return z if 20 <= z <= 190 and 1+dx*dx+dy*dy <= 1/.84**2 else None

    return scatter(cx, cy, fit)


def encode(surface, atmosphere, pieces):
    if surface.size != (1024, 1024) or surface.mode != "RGBA":
        raise ValueError("Unexpected obsidian fragment atlas format")
    # Keep mip zero lossless for the crest flag bits. The loader builds the linear mips once.
    packed = BytesIO()
    surface.save(packed, format="PNG", compress_level=9)
    compressed = packed.getvalue()
    pages = {}
    for slot, east, north, z, yaw, roll, pitch, sx, sy in pieces:
        word = int(east//192)*256 + int(north//192)
        pages.setdefault(word, bytearray()).extend(PIECE.pack(
            slot, round(east%192*200), round(north%192*200), z*100,
            round(yaw/360*65536) % 65536, round(roll*16), round(pitch*16), round(sx*4096), round(sy*4096)))
    body = bytearray(struct.pack("<I", len(compressed)) + compressed)
    body.extend(struct.pack("<H", len(atmosphere)))
    for word in sorted(atmosphere):
        body.extend(struct.pack("<H", word))
    for word, records in sorted(pages.items()):
        body.extend(struct.pack("<HH", word, len(records)//PIECE.size))
        body.extend(records)
    return body


def bake(assets):
    from tools.biome.obsidian_surface import packed_surface
    sites = json.loads(SITES.read_bytes())
    atmosphere = set()
    for site in sites.values():
        if site.get("atmosphere", True):
            x, y, _ = site["centre_m"]
            atmosphere.update(landblocks(x, -y, site.get("terrain_radii_m", (240, 360))[1]))
    surface = packed_surface(assets / "terrain_world.bin", sites)
    return encode(surface, atmosphere, fitted_pieces(assets, sites["golem_vent"]["centre_m"]))


def refresh(assets, target):
    identity = source_identity(assets)
    if current(target, identity):
        print("Obsidian Plains tier is current; skipping the bake", flush=True)
        return
    body = bake(assets)
    target.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".obsidian-", dir=target.parent.parent) as scratch:
        output = Path(scratch) / target.name
        output.write_bytes(HEADER.pack(MAGIC, identity, zlib.crc32(body)) + body)
        if not current(output, identity) or source_identity(assets) != identity:
            raise ValueError("Obsidian tier validation or input freshness check failed")
        output.replace(target)
    print(f"Published Obsidian Plains tier, {target.stat().st_size:,} bytes", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=ROOT / "ue/Content/AcAssets")
    parser.add_argument("--output", type=Path, default=ROOT / "ue/Content" / CONTENT_PATH)
    args = parser.parse_args()
    # Public checkouts omit the whole authored WorldArt tree and run with Classic art.
    # In a checkout with WorldArt, a missing Obsidian recipe must still fail the bake.
    if WORLD_ART.is_dir():
        refresh(args.assets, args.output)
    else:
        print("Skipping the Obsidian Plains tier: this checkout has no authored WorldArt tree", flush=True)
