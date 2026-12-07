"""Publish world-wide barren mountain pages for regional scenery streaming."""
import argparse
from concurrent.futures import ProcessPoolExecutor
import hashlib
import io
import json
import os
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import time
import zlib

from tools.biome import desert_coast_tier

ROOT = Path(__file__).resolve().parents[2]
CONTENT_PATH = Path("Mattekar/Rendition/BiomeBarrenMountains/ridges.acbm")
MAGIC = b"ACM2"
HEADER = struct.Struct("<4s32sI")
PAGE = struct.Struct("<HIIIII")

_WORKER_WORLD = None
_WORKER_HEIGHTS = None


def source_identity(assets):
    digest = hashlib.sha256()
    paths = [Path(__file__).with_name(name + ".py") for name in (
        "barren_mountains", "barren_mountains_tier", "tundra_slate_bake",
        "canyon_drainage", "canyon_bake", "desert_coast_tier",
        "wetland_world", "wetland_fields", "wetland_tier", "wetland_region",
        "scenery_footprints_v1")]
    paths.extend([
        Path(__file__).with_name("data") / "northern_direlands.json",
        Path(__file__).with_name("data") / "wetlands/sawato.json",
        ROOT/"tools/map/p0_spike.py",
        ROOT/"tools/terrain_conformance/terrain_model.py",
    ])
    for path in paths:
        digest.update(hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).digest())
    for name in ("terrain_world.bin", "terrain_control.bin", "biome_scenery_footprints_v1.acbf"):
        with (assets/name).open("rb") as stream:
            digest.update(hashlib.file_digest(stream, "sha256").digest())
    return digest.digest()


def _higher_priority_words(assets, world):
    """Landblocks owned by Canyon or Wetland (Tundra and DesertCoast compose with BarrenMountains)."""
    from tools.biome import canyon_bake, wetland_tier
    from tools.biome.wetland_region import MarshRegion

    blocked = set(canyon_bake.eligible_words(
        canyon_bake.read_terrain_control(assets / "terrain_control.bin")))
    cfg = json.loads(wetland_tier.REGION.read_text())
    bank, span = cfg["grass_bank_center_cm"], cfg["grass_bank_span_m"]
    blocked.update(wetland_tier.pilot_words(bank, span))
    blocked.update(MarshRegion(world, grass_windows=[(bank, span)]).words)
    return blocked


def current(target, identity):
    return desert_coast_tier.current(target, identity, MAGIC)


def _init_worker(assets_str):
    global _WORKER_WORLD, _WORKER_HEIGHTS
    from tools.biome.canyon_drainage import Elevations
    from tools.biome.wetland_world import WetlandWorld
    assets = Path(assets_str)
    _WORKER_WORLD = WetlandWorld(assets)
    _WORKER_HEIGHTS = Elevations(assets / "terrain_world.bin")


def _bake_chunk(items):
    import numpy as np
    from PIL import Image
    from tools.biome.barren_mountains import INSTANCE, fields, instances, pack_instances

    results = []
    for word, ctx_slice, obstacles in items:
        page = fields(_WORKER_WORLD, _WORKER_HEIGHTS, word, context_override=(ctx_slice, 10))
        if page is None or not page[0][1:-1, 1:-1, 3].any():
            continue
        pngs = []
        for field in page[:2]:
            buf = io.BytesIO()
            Image.fromarray(np.uint8(field * 255 + 0.5)).save(buf, format="PNG")
            pngs.append(buf.getvalue())
        trim = np.uint8(255 * page[2][1:-1, 1:-1] + 0.5).tobytes()
        raw_rows = instances(_WORKER_WORLD, word, page[3:], _WORKER_HEIGHTS, obstacles)
        count = len(raw_rows) // INSTANCE.size
        packed = pack_instances(raw_rows) if count else b""
        grass = zlib.compress(trim)
        cover = zlib.compress(packed) if packed else b""
        results.append((word, pngs[0], pngs[1], grass, count, cover))
    return results


def refresh(assets, target, workers=None):
    identity = source_identity(assets)
    if current(target, identity):
        print("Barren mountain tier is current", flush=True)
        return
    started = time.monotonic()
    from tools.biome import scenery_footprints_v1
    from tools.biome.barren_mountains import slice_world_context, world_context
    from tools.biome.canyon_drainage import Elevations
    from tools.biome.wetland_world import WetlandWorld

    world = WetlandWorld(assets)
    heights = Elevations(assets / "terrain_world.bin")
    blocked = _higher_priority_words(assets, world)
    world_channels, words = world_context(world, heights, blocked_words=blocked)
    masks = scenery_footprints_v1.read(assets / scenery_footprints_v1.ARTIFACT_NAME, required_targets=words)
    failed = sorted(set(words) & set(masks.failed_words))
    if failed:
        raise ValueError(f"Incomplete scenery footprints in barren mountain bake: {len(failed)} failed page(s)")
    words = sorted(words)
    if not words:
        raise ValueError("Empty mountain discovery")
    print(f"Discovered {len(words)} barren mountain pages...", flush=True)

    fine = masks.fine_masks[128]
    chunk_size = 48
    chunks = [
        [(w, slice_world_context(world_channels, w, pad=10), fine[w]) for w in words[i:i+chunk_size]]
        for i in range(0, len(words), chunk_size)
    ]
    max_workers = workers or min(max(1, (os.cpu_count() or 4) - 1), 16)
    encoded = []
    if max_workers <= 1 or len(chunks) <= 1:
        _init_worker(str(assets))
        for chunk in chunks:
            encoded.extend(_bake_chunk(chunk))
    else:
        with ProcessPoolExecutor(max_workers=max_workers, initializer=_init_worker, initargs=(str(assets),)) as pool:
            for chunk_out in pool.map(_bake_chunk, chunks):
                encoded.extend(chunk_out)
    encoded.sort(key=lambda row: row[0])
    if not encoded:
        raise ValueError("Empty mountain bake")

    target.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=target.parent) as scratch:
        output = Path(scratch) / target.name
        checksum = 0
        with output.open("wb") as stream:
            stream.write(bytes(HEADER.size))
            for word, context, surface, grass, count, cover in encoded:
                header = PAGE.pack(word, len(context), len(surface), len(grass), count, len(cover))
                for part in (header, context, surface, grass, cover):
                    stream.write(part)
                    checksum = zlib.crc32(part, checksum)
            stream.seek(0)
            stream.write(HEADER.pack(MAGIC, identity, checksum))
        if not current(output, identity) or source_identity(assets) != identity:
            raise ValueError("Mountain bake or source changed during publication")
        output.replace(target)
    elapsed = time.monotonic() - started
    print(f"Published {len(encoded)} mountain pages, {target.stat().st_size:,} bytes in {elapsed:.1f}s", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=ROOT/"ue/Content/AcAssets")
    parser.add_argument("--output", type=Path, default=ROOT/"ue/Content"/CONTENT_PATH)
    parser.add_argument("--workers", type=int, default=None)
    args = parser.parse_args()
    if (ROOT/"ue/SourceArt/Mattekar/Rendition/WorldArt").is_dir():
        refresh(args.assets, args.output, workers=args.workers)
    else:
        print("Skipping mountain tier in Classic-only checkout")
