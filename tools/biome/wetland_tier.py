"""Developer-baked freshwater banks and wooded marsh. The player only streams the tier."""

import argparse
from concurrent.futures import ProcessPoolExecutor
import hashlib
import io
import json
import math
import os
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import time
import zlib


ROOT = Path(__file__).resolve().parents[2]
CONTENT_PATH = Path("Mattekar/Rendition/BiomeWetland/banks.acwl")
REGION = Path(__file__).with_name("data") / "wetlands" / "sawato.json"
HEADER = struct.Struct("<4s32sI")
PAGE = struct.Struct("<HBffIIIII")
PIECE = struct.Struct("<BHHfhhHH")
SLOTS = {"sedge": 0, "runner": 4, "reed": 12, "leaf": 16, "branch": 20, "swath": 21}
WORLD_INPUTS = (
    "terrain_world.bin",
    "terrain_control.bin",
    "landblock_scenery.bin",
    "landblock_objects.bin",
    "biome_scenery_footprints_v1.acbf",
)


def source_identity(assets):
    digest = hashlib.sha256()
    modules = (
        "wetland_tier",
        "wetland_world",
        "wetland_fields",
        "wetland_bank",
        "wetland_floor",
        "wetland_region",
        "wetland_flood_grass",
        "scenery_footprints_v1",
    )
    sources = [Path(__file__).with_name(name + ".py") for name in modules]
    sources.append(REGION)
    sources.extend(
        ROOT / p
        for p in (
            "tools/map/p0_spike.py",
            "tools/lighting/prefab_light_inventory.py",
            "tools/terrain_conformance/terrain_model.py",
        )
    )
    for path in sources:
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
        return magic == b"ACW2" and source == identity and zlib.crc32(stream.read()) == checksum


def pilot_words(center, span):
    x, y = center[0] / 100, -center[1] / 100
    return [
        (a << 8) | b
        for a in range(math.floor((x - span / 2) / 192), math.ceil((x + span / 2) / 192))
        for b in range(math.floor((y - span / 2) / 192), math.ceil((y + span / 2) / 192))
    ]


def tile(image, west, south, center, span, side, spacing):
    """Resample the region-wide field at fixed world texel centres, including the gutter."""
    import numpy as np
    from PIL import Image

    grid = (np.arange(side) + 0.5) * spacing
    u = (west + grid - center[0] / 100 + span / 2) * len(image) / span - 0.5
    v = (south + grid - center[1] / 100 + span / 2) * len(image) / span - 0.5

    def axis(t):
        low = np.floor(t).astype(int)
        return np.clip(low, 0, len(image) - 1), np.clip(low + 1, 0, len(image) - 1), t - low

    i, ii, fx = axis(u)
    j, jj, fy = axis(v)
    if image.ndim == 3:
        fx = fx[:, None]
    fy = fy.reshape((side,) + (1,) * (image.ndim - 1))
    first = image[j[:, None], i] * (1 - fx) + image[j[:, None], ii] * fx
    second = image[jj[:, None], i] * (1 - fx) + image[jj[:, None], ii] * fx
    result = first * (1 - fy) + second * fy
    result[(v < -0.5) | (v > len(image) - 0.5)] = 0
    result[:, (u < -0.5) | (u > len(image) - 0.5)] = 0
    return Image.fromarray((np.clip(result, 0, 1) * 255 + 0.5).astype(np.uint8))


def png(image):
    buffer = io.BytesIO()
    image.save(buffer, format="PNG")
    return buffer.getvalue()


def encode_site(world, site, center, span, footprints, words, chart_origin, region=None):
    from tools.biome import wetland_bank, wetland_floor, wetland_flood_grass

    if site == 0:
        import numpy as np

        bank, clearance, rows = wetland_bank.build(world, center, span, region)
        floor, litter = wetland_floor.build(world, center, span, region)
        rows.extend(litter)
        flood, grass_clearance, grass = wetland_flood_grass.build(world, center, span, region)
        rows.extend(grass)
        clearance = np.maximum(clearance, grass_clearance)
    else:
        bank, clearance, rows = wetland_flood_grass.build(world, center, span)
        floor = flood = None
    placements = {}
    for kind, style, x, y, z, dx, dy, scale, yaw in rows:
        word = int(x // 19200) * 256 + int(-y // 19200)
        if word not in words:
            continue
        bit = int((-y % 19200) // 150) * 128 + int((x % 19200) // 150)
        if footprints.fine_masks[128][word] & (1 << bit):
            continue
        slot = SLOTS[kind] + (0 if kind == "branch" else style)
        placements.setdefault(word, bytearray()).extend(
            PIECE.pack(
                slot,
                round(x % 19200 * 2),
                round((-y % 19200) * 2),
                z,
                round(dx * 4096),
                round(dy * 4096),
                round(yaw / 360 * 65536) % 65536,
                round(scale * 4096),
            )
        )
    for word in words:
        west, south = (word >> 8) * 192, -((word & 255) + 1) * 192
        # Eight texels of neighbouring input for material chart anchors (up to 3.8 m).
        wet = tile(bank, west - 6, south - 6, center, span, 272, 0.75)
        dry = tile(floor, west - 6, south - 6, center, span, 272, 0.75) if floor is not None else None
        grass_bank = tile(flood, west - 6, south - 6, center, span, 272, 0.75) if flood is not None else None
        pieces = placements.get(word, b"")
        if not (pieces or wet.getchannel("A").getbbox() or (dry and dry.getchannel("B").getbbox())
                or (grass_bank and grass_bank.getchannel("A").getbbox())):
            continue
        wet = png(wet)
        dry = png(dry) if dry is not None else b""
        grass_bank = png(grass_bank) if grass_bank is not None else b""
        # Region grass exclusion is ordered from south to north in AC coordinates.
        from PIL import Image

        clear = tile(clearance, west, south, center, span, 128, 1.5).transpose(
            Image.Transpose.FLIP_TOP_BOTTOM
        )
        grass = zlib.compress(clear.tobytes()) if clear.getbbox() else b""
        yield (
            PAGE.pack(
                word,
                site,
                west - 6 - chart_origin[0] / 100,
                south - 6 - chart_origin[1] / 100,
                len(wet),
                len(dry),
                len(grass_bank),
                len(grass),
                len(pieces) // PIECE.size,
            )
            + wet
            + dry
            + grass_bank
            + grass
            + pieces
        )


_WORKER_STATE = {}


def _init_marsh_worker(assets, marsh_state, fine_masks, chart_origin):
    for var in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMEXPR_NUM_THREADS"):
        os.environ.setdefault(var, "1")
    from types import SimpleNamespace
    from tools.biome.wetland_region import MarshRegion
    from tools.biome.wetland_world import WetlandWorld

    world = WetlandWorld(assets)
    _WORKER_STATE["marsh"] = MarshRegion.from_state(world, marsh_state)
    _WORKER_STATE["footprints"] = SimpleNamespace(fine_masks={128: fine_masks})
    _WORKER_STATE["chart_origin"] = chart_origin


def _encode_marsh_word(word):
    center = ((word >> 8) * 19200 + 9600, -(word & 255) * 19200 - 9600)
    # The 36 m halo contains the shore distance, rooted pockets and
    # texture gutters. Never emit the neighbouring page's placements.
    marsh = _WORKER_STATE["marsh"]
    return list(
        encode_site(
            marsh,
            0,
            center,
            264,
            _WORKER_STATE["footprints"],
            [word],
            _WORKER_STATE["chart_origin"],
            marsh,
        )
    )


def refresh(assets, target, workers=None):
    identity = source_identity(assets)
    if current(target, identity):
        print("Wetland tier is current; skipping the bake")
        return
    started = time.monotonic()
    from tools.biome import scenery_footprints_v1 as scenery
    from tools.biome.wetland_world import WetlandWorld
    from tools.biome.wetland_region import MarshRegion

    config = json.loads(REGION.read_text())
    world = WetlandWorld(assets)
    bank, span = config["grass_bank_center_cm"], config["grass_bank_span_m"]
    grass_words = pilot_words(bank, span)
    marsh = MarshRegion(world, grass_windows=[(bank, span)])
    remaining_grass_words = sorted(set(grass_words) - set(marsh.words))
    words = sorted(set(marsh.words) | set(remaining_grass_words))
    footprints = scenery.read(assets / scenery.ARTIFACT_NAME, required_targets=words)
    if footprints.failed_words:
        raise ValueError("Incomplete scenery footprints in wetland bake")
    chart_origin = config["marsh_chart_origin_cm"]
    pages = []
    total = len(marsh.words)
    max_workers = workers if workers is not None else min(os.cpu_count() or 1, 12)
    print(f"Baking {total} wetland landblocks across {max_workers} worker(s)...", flush=True)
    if max_workers > 1 and total > 4:
        for var in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMEXPR_NUM_THREADS"):
            os.environ.setdefault(var, "1")
        fine_masks = {word: footprints.fine_masks[128][word] for word in marsh.words}
        with ProcessPoolExecutor(
            max_workers=max_workers,
            initializer=_init_marsh_worker,
            initargs=(assets, marsh.state(), fine_masks, chart_origin),
        ) as pool:
            for done, chunk in enumerate(pool.map(_encode_marsh_word, marsh.words, chunksize=4), 1):
                pages.extend(chunk)
                if done % 100 == 0 or done == total:
                    print(
                        f"  wetland progress: {done}/{total} blocks ({len(pages)} pages, "
                        f"{time.monotonic() - started:.1f}s)",
                        flush=True,
                    )
    else:
        for word in marsh.words:
            center = ((word >> 8) * 19200 + 9600, -(word & 255) * 19200 - 9600)
            pages.extend(encode_site(marsh, 0, center, 264, footprints, [word], chart_origin, marsh))
    if remaining_grass_words:
        pages.extend(encode_site(world, 1, bank, span, footprints, remaining_grass_words, bank))
    body = b"".join(pages)
    if not body:
        raise ValueError("No wetland pages were produced")
    target.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".wetland-", dir=target.parent) as tmp:
        output = Path(tmp) / target.name
        output.write_bytes(HEADER.pack(b"ACW2", identity, zlib.crc32(body)) + body)
        if not current(output, identity) or source_identity(assets) != identity:
            raise ValueError("Wetland tier or source freshness check failed")
        output.replace(target)
    elapsed = time.monotonic() - started
    print(
        f"Published {len(pages)} wetland landblocks, {target.stat().st_size:,} bytes in {elapsed:.1f}s",
        flush=True,
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=ROOT / "ue/Content/AcAssets")
    parser.add_argument("--output", type=Path, default=ROOT / "ue/Content" / CONTENT_PATH)
    parser.add_argument("--workers", type=int, default=None)
    args = parser.parse_args()
    if (ROOT / "ue/SourceArt/Mattekar/Rendition/WorldArt").is_dir():
        refresh(args.assets, args.output, workers=args.workers)
    else:
        print("Skipping wetland tier in Classic-only checkout")
