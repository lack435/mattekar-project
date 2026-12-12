"""Bake the chunks of a chunked world tier (compact coverage, family dressing) on one process pool.

Two things make a rebake cheap (issue #7822):

- Each chunk has a key: a digest of exactly what its blocks are built from -- the producer's
  version and recipe, the ground-cover fields, the block tasks the parent hands the workers
  (source blocks and their neighbours, keepouts, footprint masks) and the terrain control the
  workers read around the chunk. A chunk whose key matches one an earlier bake recorded is
  copied from that bake instead of rebuilt, so a DAT patch that touches a few landblocks
  rebuilds only the chunks that read them. The bake is deterministic, so a reused chunk is the
  same bytes a rebuild would write.
- Several chunks are in flight at once on the shared pool. One chunk at a time left the
  workers idle while the slowest blocks of each chunk finished and while the parent wrote the
  chunk file and measured its compressed size.
"""

from __future__ import annotations

import concurrent.futures
import hashlib
import os
import pickle
import shutil
import struct
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

# How far, in landblocks, a worker reads terrain control past the block it builds: the road,
# water-bank and texel-context scans reach a few texels into the neighbouring blocks.
# test_biome_tier_chunks_v1 traces a bake to hold the producers to it.
CONTROL_REACH = 1
# Chunks built at once on the shared pool (see the module docstring).
CHUNKS_IN_FLIGHT = 3
KEY_DOMAIN = b"MattekarWorldTierChunkKeyV1\0"


@dataclass(frozen=True)
class Producer:
    """What tier_chunks needs from a chunked tier producer."""

    label: str
    tier: object  # the biome tier module (biome_coverage_tier_v1, biome_family_dressing_tier_v1)
    artifact_name: str
    worker_init: Callable
    build_region: Callable
    # (inputs, targets) -> (block tasks, failed footprint words); the tasks _build_region sends.
    region_tasks: Callable
    # inputs -> bytes naming the producer version, recipe and every whole-world input it reads.
    recipe: Callable


class _DigestWriter:
    def __init__(self, digest):
        self.write = digest.update


def reach(targets, distance: int) -> list[int]:
    """The in-world landblocks within `distance` (Chebyshev) of any target, ascending."""
    words = set()
    for word in targets:
        x, y = word >> 8, word & 0xFF
        for nx in range(max(0, x - distance), min(0xFE, x + distance) + 1):
            for ny in range(max(0, y - distance), min(0xFE, y + distance) + 1):
                words.add((nx << 8) | ny)
    return sorted(words)


def chunk_key(producer: Producer, inputs, targets) -> str:
    tasks, failed = producer.region_tasks(inputs, targets)
    digest = hashlib.sha256(KEY_DOMAIN)
    recipe = producer.recipe(inputs)
    digest.update(struct.pack("<I", len(recipe)) + recipe)
    # A failed footprint target still writes its surface frames from its source block.
    incomplete = [inputs.source.blocks[word] for word in sorted(failed)]
    pickle.Pickler(_DigestWriter(digest), protocol=5).dump((list(targets), tasks, incomplete))
    control = inputs.control
    view = memoryview(control.data)
    for word in reach(targets, CONTROL_REACH):
        entry = control.entries.get(word)
        if entry is None:
            digest.update(struct.pack("<HB", word, 0xFF))
            continue
        digest.update(struct.pack("<HB4sI", word, entry.kind, entry.uniform, entry.compressed_length))
        digest.update(view[entry.payload_offset:entry.payload_offset + entry.compressed_length])
    return digest.hexdigest()


def prepare_directory(tier, tier_directory: Path, wanted: set[str]) -> None:
    """Clear an earlier bake's residue and marker and every chunk this bake will not write."""
    tier_directory.mkdir(parents=True, exist_ok=True)
    shutil.rmtree(tier_directory / ".chunk.tmp", ignore_errors=True)
    tier.sweep_temporaries(tier_directory)
    (tier_directory / tier.VERSION_MARKER_NAME).unlink(missing_ok=True)
    for name in tier.list_tier_files(tier_directory):
        if name not in wanted:
            (tier_directory / name).unlink()


def write_chunks(producer: Producer, inputs, tier_directory: Path, *, chunk_side: int,
                 pool_size: int, workers: int | None, reuse=None):
    """Write every chunk of the world at `chunk_side` into `tier_directory` (not its marker).

    `reuse(name, key, destination)` may place an earlier bake's chunk with that key at
    `destination` and return True. Returns (built reports by origin, keys by chunk name, the
    names reused)."""
    from tools.biome import compact_coverage_v1 as compact

    tier = producer.tier
    tier_directory = Path(tier_directory)
    origins = tier.world_chunk_origins(chunk_side)
    names = {origin: tier.chunk_file_name(origin, chunk_side) for origin in origins}
    prepare_directory(tier, tier_directory, set(names.values()))
    # The scratch directory lives BESIDE the tier, never inside it: the tier directory must
    # hold only chunk files and the marker.
    scratch = tier_directory.parent / f".{tier_directory.name}.bake.tmp"
    shutil.rmtree(scratch, ignore_errors=True)
    keys: dict[str, str] = {}
    reused: list[str] = []
    reports: dict[int, dict] = {}
    total = len(origins)

    def build(origin, executor):
        output = scratch / f"{origin:04X}"
        report = producer.build_region(inputs, output, origin_word=origin, side=chunk_side,
                                       workers=workers, write_report=False,
                                       pool=(executor, pool_size), tier_chunk=True)
        os.replace(output / producer.artifact_name, tier_directory / names[origin])
        shutil.rmtree(output, ignore_errors=True)
        return report

    def progress(origin, verb, report=None):
        detail = (f": {report['accepted_placements']:,} placements, {report['raw_bytes']:,} bytes"
                  if report else "")
        print(f"[{producer.label}] chunk {len(reports) + len(reused)}/{total} 0x{origin:04X} {verb}{detail}",
              flush=True)

    try:
        with compact.block_pool(inputs, pool_size, producer.worker_init) as executor, \
                concurrent.futures.ThreadPoolExecutor(CHUNKS_IN_FLIGHT) as drivers:
            running: dict[concurrent.futures.Future, int] = {}

            def collect(block):
                if block:
                    done, _pending = concurrent.futures.wait(
                        running, return_when=concurrent.futures.FIRST_COMPLETED)
                else:
                    done = [future for future in running if future.done()]
                for future in done:
                    origin = running.pop(future)
                    reports[origin] = future.result()
                    progress(origin, "built", reports[origin])

            try:
                for origin in origins:
                    name = names[origin]
                    keys[name] = chunk_key(producer, inputs, compact.region_words(origin, chunk_side))
                    if reuse is not None and reuse(name, keys[name], tier_directory / name):
                        reused.append(name)
                        progress(origin, "reused")
                        continue
                    # Keep at most a few chunks queued behind the running ones, so a failure
                    # stops the bake promptly and the keys stay ahead of the pool.
                    while len(running) >= CHUNKS_IN_FLIGHT * 2:
                        collect(True)
                    running[drivers.submit(build, origin, executor)] = origin
                    collect(False)
                while running:
                    collect(True)
            except BaseException:
                for future in running:
                    future.cancel()
                raise
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    return [reports[origin] for origin in origins if origin in reports], keys, reused
