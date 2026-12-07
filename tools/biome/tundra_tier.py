"""Refresh the developer-baked tundra placements and contact masks before staging."""
import argparse
import base64
import hashlib
import io
import math
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import time
import zlib


CONTENT_PATH = Path("Mattekar/Rendition/BiomeTundra/outcrops.actu")
BOUNDS = (0xA71E, 0xAD28)
HEADER = struct.Struct("<4s32sI")
PAGE = struct.Struct("<HddHIII")
PIECE = struct.Struct("<B10f")
COVER = struct.Struct("<BHHfhhHH")
COVER_BOUNDS = (0xA61A, 0xAF26)
MESHES = ("SM_TundraEmbeddedSlate", "SM_TundraScreeCluster", "SM_TundraLooseGravel",
          "SM_TundraJuniperMat", "SM_TundraRibbonGrass", "SM_TundraCushionGrass")
WORLD_INPUTS = ("terrain_world.bin", "terrain_control.bin", "biome_scenery_footprints_v1.acbf")


def source_identity(assets):
    root = Path(__file__).resolve().parents[2]
    modules = (
        "tundra_tier", "tundra_outcrop_region", "tundra_outcrop_trial", "tundra_exposure_preview",
        "tundra_cover_bake", "tundra_slate_bake",
        "snow_corner_v1", "family_v1", "canyon_bake", "canyon_drainage", "contracts_v1",
        "production_common_v1", "production_temperate_v1", "scenery_footprints_v1", "production_source_v1")
    recipe = [Path(__file__).with_name(name + ".py") for name in modules]
    recipe.extend((root / "tools/terrain_conformance/terrain_model.py", root / "tools/map/p0_spike.py"))
    digest = hashlib.sha256()
    for path in recipe:
        digest.update(hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).digest())
    for name in WORLD_INPUTS:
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
        return magic == b"ACT2" and source == identity and checksum == zlib.crc32(stream.read())


def _pack_cover_rows(word, groups):
    packed = bytearray()
    for kind, rows in groups.get(f"{word:04X}", {}).items():
        for east, north, z, dx, dy, yaw, scale in rows:
            packed.extend(COVER.pack(kind, round((east%192)*200), round((north%192)*200),
                                     z*100, round(dx*4096), round(dy*4096),
                                     round(yaw/math.tau*65536) % 65536, round(scale*4096)))
    return packed


def cover_pages(assets, paint_words=None, weights=None, grass=None, workers=None):
    if paint_words is not None:
        from tools.biome.tundra_cover_bake import bake_world_cover
        groups, pngs = bake_world_cover(assets, paint_words, weights, grass, workers=workers)
        return {word: (png_bytes, _pack_cover_rows(word, groups)) for word, png_bytes in pngs.items()}
    import numpy as np
    from PIL import Image
    from tools.biome.tundra_cover_bake import bake_cover
    groups, atlas = bake_cover(assets, *COVER_BOUNDS)
    linear = atlas.astype(np.float32) / 255
    srgb = np.where(linear <= .0031308, linear*12.92, 1.055*linear**(1/2.4)-.055)
    # One texel from the adjacent page preserves bilinear filtering across block seams.
    padded = np.pad(np.rint(srgb*255).astype(np.uint8), 1, mode="edge")
    x0, y0 = divmod(COVER_BOUNDS[0], 256)
    pages = {}
    for y in range(0, atlas.shape[0], 128):
        for x in range(0, atlas.shape[1], 128):
            if not atlas[y:y+128, x:x+128].any():
                continue
            word = (x0+x//128)*256 + y0+y//128
            png = io.BytesIO()
            Image.fromarray(padded[y:y+130, x:x+130]).convert("RGB").save(png, format="PNG")
            pages[word] = png.getvalue(), _pack_cover_rows(word, groups)
    return pages


def encode(features, cover):
    body = bytearray()
    previous = -1
    by_word = {feature["landblock"]: feature for feature in features}
    if len(by_word) != len(features):
        raise ValueError("Duplicate tundra feature")
    for word in sorted(by_word.keys() | cover.keys()):
        bx, by = divmod(word, 256)
        feature = by_word.get(word, {})
        ground = feature.get("ground", {})
        mask = base64.b64decode(ground.get("png", ""), validate=True)
        paint, plants = cover.get(word, (b"", b""))
        if (not previous < word <= 0xffff or (feature and (not feature["pieces"] or
                mask[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack_from(">II", mask, 16) != (128, 128)))):
            raise ValueError("Invalid tundra page")
        previous = word
        pieces = feature.get("pieces", ())
        origin = ground.get("origin_scale_cm", (bx*19200, -by*19200))
        body.extend(PAGE.pack(word, *origin[:2], len(pieces), len(mask), len(paint), len(plants)//COVER.size))
        body.extend(mask + paint)
        for piece in pieces:
            x, y, z = piece["absolute_cm"]
            values = (x-bx*19200, y+by*19200, z, *piece["forward"], *piece["up"], piece["scale"])
            if not all(map(math.isfinite, values)) or piece["scale"] <= 0:
                raise ValueError(f"Invalid tundra transform in {word:04X}")
            body.extend(PIECE.pack(MESHES.index(piece["mesh"]), *values))
        body.extend(plants)
    return body


def refresh(assets, target, workers=None):
    identity = source_identity(assets)
    if current(target, identity):
        print("Tundra outcrop tier is current; skipping the bake", flush=True)
        return
    started = time.monotonic()
    from tools.biome.tundra_outcrop_region import fitted_features_for_words
    from tools.biome.tundra_slate_bake import world_fields
    from tools.map.p0_spike import TerrainWorld

    outcrop_words, paint_words, weights, grass = world_fields(TerrainWorld(assets / "terrain_world.bin"))
    print(
        f"Discovered {len(outcrop_words)} tundra outcrop candidate blocks and "
        f"{len(paint_words)} painted cover blocks...",
        flush=True,
    )
    features = list(fitted_features_for_words(assets, outcrop_words, workers=workers))
    cover = cover_pages(assets, paint_words=paint_words, weights=weights, grass=grass, workers=workers)
    body = encode(features, cover)
    target.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".tundra-", dir=target.parent.parent) as scratch:
        output = Path(scratch) / target.name
        output.write_bytes(HEADER.pack(b"ACT2", identity, zlib.crc32(body)) + body)
        if not current(output, identity) or source_identity(assets) != identity:
            raise ValueError("Tundra tier validation or input freshness check failed")
        output.replace(target)
    elapsed = time.monotonic() - started
    print(f"Published {len(features)} outcrop blocks and {len(cover)} painted blocks, "
          f"{target.stat().st_size:,} bytes in {elapsed:.1f}s", flush=True)


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=root / "ue/Content/AcAssets")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--workers", type=int, default=None)
    preview = parser.add_mutually_exclusive_group()
    preview.add_argument("--preview-slate", nargs=2, type=lambda value: int(value, 16),
                        metavar=("SOUTHWEST", "NORTHEAST"), help="Bake a regional terrain paint audition")
    preview.add_argument("--preview-cover", nargs=2, type=lambda value: int(value, 16),
                         metavar=("SOUTHWEST", "NORTHEAST"), help="Bake regional lichen and willow colonies")
    args = parser.parse_args()
    if args.preview_slate:
        if not args.output:
            parser.error("--preview-slate requires --output PATH.png")
        from tools.biome.tundra_slate_bake import write_preview
        write_preview(args.assets, *args.preview_slate, args.output)
    elif args.preview_cover:
        if not args.output:
            parser.error("--preview-cover requires --output PATH.json")
        from tools.biome.tundra_cover_bake import write_preview
        write_preview(args.assets, *args.preview_cover, args.output)
    else:
        refresh(args.assets, args.output or root / "ue/Content" / CONTENT_PATH, workers=args.workers)
