"""Publish world-wide desert coasts for the regional scenery streamer."""

import argparse
from collections import deque
from concurrent.futures import ProcessPoolExecutor
import hashlib
import io
import json
import os
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import time
from zipfile import ZipFile
import zlib

ROOT = Path(__file__).resolve().parents[2]
CONTENT_PATH = Path("Mattekar/Rendition/BiomeDesertCoast/shore.acds")
HEADER = struct.Struct("<4s32sI")
PAGE = struct.Struct("<H8I")
FIELD_NAMES = ("swash", "bluff", "upper", "dune")

_WORKER_WORLD = None
_WORKER_HEIGHTS = None
_WORKER_BLOCKED = None


def landblocks(windows):
    words = set()
    for row in windows:
        x, y = divmod(int(row["center"], 16), 256)
        radius = row["radius"]
        if not (0 <= x < 255 and 0 <= y < 255 and 0 <= radius < 255):
            raise ValueError("Invalid desert coast window")
        words.update(
            i * 256 + j
            for i in range(max(0, x - radius), min(255, x + radius + 1))
            for j in range(max(0, y - radius), min(255, y + radius + 1))
        )
    return sorted(words)


def _higher_priority_words(assets, world):
    """Landblocks owned by Canyon or Wetland (higher priority than DesertCoast)."""
    from tools.biome import canyon_bake, wetland_tier
    from tools.biome.wetland_region import MarshRegion

    blocked = set(
        canyon_bake.eligible_words(
            canyon_bake.read_terrain_control(assets / "terrain_control.bin")
        )
    )
    cfg = json.loads(wetland_tier.REGION.read_text())
    bank, span = cfg["grass_bank_center_cm"], cfg["grass_bank_span_m"]
    blocked.update(wetland_tier.pilot_words(bank, span))
    blocked.update(MarshRegion(world, grass_windows=[(bank, span)]).words)
    return blocked


def discover_words(assets, world, blocked_words=None):
    """Discover all world-wide DesertCoast pages outside higher-priority regions."""
    from tools.biome import desert_coast_bluffs

    if blocked_words is None:
        blocked_words = _higher_priority_words(assets, world)
    return desert_coast_bluffs.discover_words(world.terrain, blocked_words=blocked_words)


def source_identity(assets):
    digest = hashlib.sha256()
    sources = [
        Path(__file__).with_name(name + ".py")
        for name in (
            "desert_coast_tier",
            "desert_coast",
            "desert_coast_bluffs",
            "desert_coast_upper",
            "desert_coast_edge",
            "canyon_bake",
            "canyon_drainage",
            "wetland_world",
            "wetland_fields",
            "wetland_tier",
            "wetland_region",
            "scenery_footprints_v1",
        )
    ]
    sources.extend(
        (
            Path(__file__).with_name("data") / "northern_direlands.json",
            Path(__file__).with_name("data") / "wetlands/sawato.json",
            ROOT / "tools/map/p0_spike.py",
            ROOT / "tools/terrain_conformance/terrain_model.py",
        )
    )
    for path in sources:
        digest.update(
            hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).digest()
        )
    for name in (
        "terrain_world.bin",
        "terrain_control.bin",
        "biome_scenery_footprints_v1.acbf",
    ):
        with (assets / name).open("rb") as stream:
            digest.update(hashlib.file_digest(stream, "sha256").digest())
    return digest.digest()


def current(path, identity, expected_magic=b"ACD2"):
    if not path.is_file():
        return False
    with path.open("rb") as stream:
        raw = stream.read(HEADER.size)
        if len(raw) != HEADER.size:
            return False
        magic, source, expected = HEADER.unpack(raw)
        if magic != expected_magic or source != identity:
            return False
        crc = 0
        for block in iter(lambda: stream.read(1 << 20), b""):
            crc = zlib.crc32(block, crc)
        return stream.tell() > HEADER.size and crc == expected


def _png_bytes(image):
    if image is None:
        return b""
    buf = io.BytesIO()
    image.save(buf, format="PNG")
    return buf.getvalue()


def _init_worker(assets_str, blocked_words):
    global _WORKER_WORLD, _WORKER_HEIGHTS, _WORKER_BLOCKED
    from tools.biome.canyon_drainage import Elevations
    from tools.biome.wetland_world import WetlandWorld

    assets = Path(assets_str)
    _WORKER_WORLD = WetlandWorld(assets)
    _WORKER_HEIGHTS = Elevations(assets / "terrain_world.bin")
    _WORKER_BLOCKED = frozenset(blocked_words)


def _bake_chunk(items):
    import numpy as np
    from PIL import Image
    from tools.biome import (
        desert_coast,
        desert_coast_bluffs,
        desert_coast_edge,
        desert_coast_upper,
    )

    results = []
    for word, footprint in items:
        contacts = desert_coast_bluffs.beach_contacts(_WORKER_WORLD.terrain, word)
        if not contacts:
            continue
        fields = desert_coast.shore_fields(
            _WORKER_WORLD, word, contacts, _WORKER_BLOCKED
        )
        bluff = desert_coast_bluffs.build(
            _WORKER_WORLD, _WORKER_HEIGHTS, word, contacts, _WORKER_BLOCKED
        )
        upper, catches = desert_coast_upper.build(
            _WORKER_WORLD, _WORKER_HEIGHTS, word, contacts, footprint, _WORKER_BLOCKED
        )
        dune, trimming, edge_catches = desert_coast_edge.build(
            _WORKER_WORLD,
            _WORKER_HEIGHTS,
            word,
            contacts,
            footprint,
            bluff,
            upper,
            _WORKER_BLOCKED,
        )
        catches += edge_catches
        strand = b""
        swash = None
        if fields is not None:
            pixels = np.uint8(np.clip(fields[0], 0, 1) * 255 + 0.5)
            g = desert_coast.GUTTER
            if pixels[g:-g, g:-g, 3].any():
                strand = desert_coast.strand(fields, _WORKER_HEIGHTS, word, footprint)
                swash = Image.fromarray(pixels)
        encoded_fields = [_png_bytes(img) for img in (swash, bluff, upper, dune)]
        if not any(encoded_fields):
            continue
        pieces = zlib.compress(strand + catches) if strand or catches else b""
        results.append(
            (
                word,
                encoded_fields,
                trimming,
                len(strand) // desert_coast.PEBBLE.size,
                len(catches) // desert_coast_upper.CATCH.size,
                pieces,
            )
        )
    return results


def pack(archive, words, output, identity):
    from tools.biome.desert_coast import PEBBLE
    from tools.biome.desert_coast_upper import CATCH

    pages = 0
    checksum = 0
    with ZipFile(archive) as study, output.open("wb") as target:
        entries = set(study.namelist())
        target.write(bytes(HEADER.size))
        for word in words:
            stem = f"{word:04x}/"
            if stem + "pebbles.bin" not in entries:
                continue

            def entry(name):
                return study.read(stem + name) if stem + name in entries else b""

            fields = [entry(name + ".png") for name in FIELD_NAMES]
            grass = entry("grass.z")
            strand, catches = entry("pebbles.bin"), entry("catches.bin")
            if (
                not any(fields)
                or len(strand) % PEBBLE.size
                or len(catches) % CATCH.size
            ):
                raise ValueError(f"Incomplete coastal landblock {word:04X}")
            pieces = zlib.compress(strand + catches) if strand or catches else b""
            record = PAGE.pack(
                word,
                *map(len, fields),
                len(grass),
                len(strand) // PEBBLE.size,
                len(catches) // CATCH.size,
                len(pieces),
            )
            for part in (record, *fields, grass, pieces):
                target.write(part)
                checksum = zlib.crc32(part, checksum)
            pages += 1
        if not pages:
            raise ValueError("No desert coast landblocks produced")
        target.seek(0)
        target.write(HEADER.pack(b"ACD2", identity, checksum))
    return pages


def refresh(assets, target, workers=None):
    identity = source_identity(assets)
    if current(target, identity):
        print("Desert coast tier is current; skipping the bake", flush=True)
        return
    started = time.monotonic()
    from tools.biome import scenery_footprints_v1
    from tools.biome.wetland_world import WetlandWorld

    world = WetlandWorld(assets)
    blocked = _higher_priority_words(assets, world)
    words = discover_words(assets, world, blocked_words=blocked)
    if not words:
        raise ValueError("Empty desert coast discovery")
    masks = scenery_footprints_v1.read(
        assets / scenery_footprints_v1.ARTIFACT_NAME, required_targets=words
    )
    failed = sorted(set(words) & set(masks.failed_words))
    if failed:
        raise ValueError(
            f"Incomplete coastal scenery footprints: {len(failed)} failed page(s)"
        )
    print(f"Discovered {len(words)} desert coast candidate pages...", flush=True)

    words = sorted(words)
    fine = masks.fine_masks[128]
    chunk_size = 24
    chunks = [
        [(word, fine[word]) for word in words[i : i + chunk_size]]
        for i in range(0, len(words), chunk_size)
    ]
    max_workers = workers or min(max(1, (os.cpu_count() or 4) - 1), 16)
    target.parent.mkdir(parents=True, exist_ok=True)
    pages = 0
    with TemporaryDirectory(dir=target.parent, prefix=".coast-") as scratch:
        output = Path(scratch) / target.name
        checksum = 0

        def write_chunk(stream, chunk_out):
            nonlocal checksum, pages
            for word, fields, grass, strand_count, catch_count, pieces in chunk_out:
                record = PAGE.pack(
                    word,
                    *map(len, fields),
                    len(grass),
                    strand_count,
                    catch_count,
                    len(pieces),
                )
                for part in (record, *fields, grass, pieces):
                    stream.write(part)
                    checksum = zlib.crc32(part, checksum)
                pages += 1

        with output.open("wb") as stream:
            stream.write(bytes(HEADER.size))
            if max_workers <= 1 or len(chunks) <= 1:
                _init_worker(str(assets), blocked)
                for chunk in chunks:
                    write_chunk(stream, _bake_chunk(chunk))
            else:
                with ProcessPoolExecutor(
                    max_workers=max_workers,
                    initializer=_init_worker,
                    initargs=(str(assets), blocked),
                ) as pool:
                    pending = deque()
                    chunk_iter = iter(chunks)
                    for _ in range(max_workers):
                        nxt = next(chunk_iter, None)
                        if nxt is None:
                            break
                        pending.append(pool.submit(_bake_chunk, nxt))
                    while pending:
                        write_chunk(stream, pending.popleft().result())
                        nxt = next(chunk_iter, None)
                        if nxt is not None:
                            pending.append(pool.submit(_bake_chunk, nxt))
            if not pages:
                raise ValueError("No desert coast landblocks produced")
            stream.seek(0)
            stream.write(HEADER.pack(b"ACD2", identity, checksum))
        if not current(output, identity) or source_identity(assets) != identity:
            raise ValueError("Desert coast source or output changed during bake")
        output.replace(target)
    elapsed = time.monotonic() - started
    print(
        f"Published {pages} coastal landblocks, {target.stat().st_size:,} bytes in {elapsed:.1f}s",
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
        print("Skipping desert coast tier in Classic-only checkout")
