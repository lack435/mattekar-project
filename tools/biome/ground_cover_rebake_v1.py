"""Re-bake only what a ground-cover region edit changes (ADR 0049 section 4, Iteration).

The authoring loop: edit a region file under tools/biome/data/ground_cover/, run

    py -m tools.biome.ground_cover_rebake_v1

then `ac.biome.ReloadGroundFields` in the running editor. A runtime-channel edit (height,
height_variation, scale) only rewrites the ground-fields tier, in milliseconds. A bake-channel
edit (density, kit shares) also re-bakes, in the project's world tiers, exactly the 17x17
chunks holding a landblock whose bake channels changed -- about 15 s per chunk for both tiers
-- and rewrites each tier's version marker with the new fields tag.

The shipped ground-fields tier is the baseline: a world tier whose marker does not carry the
baseline's tag for its channels, or that was baked by another producer revision, was not
baked against it, and only the full tier bake (setup_and_refresh) can repair that.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass, replace
import json
import os
from pathlib import Path
import shutil
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import compact_coverage_v1 as compact
from tools.biome import family_dressing_v1 as dressing
from tools.biome import ground_cover_fields_v1 as ground_fields
from tools.biome import ground_cover_regions_v1 as regions
from tools.rendition import biome_coverage_tier_v1 as coverage_tier
from tools.rendition import biome_family_dressing_tier_v1 as family_tier
from tools.rendition import biome_ground_fields_tier_v1 as fields_tier

DEFAULT_SOURCE = ROOT / "ue" / "Saved" / "BiomeCoverageSource" / "biome_production_source_v1.acbs"
DEFAULT_FOOTPRINTS = ROOT / "ue" / "Content" / "AcAssets" / "biome_scenery_footprints_v1.acbf"
DEFAULT_CONTROL = ROOT / "ue" / "Content" / "AcAssets" / "terrain_control.bin"


class RebakeError(RuntimeError):
    pass


@dataclass(frozen=True)
class WorldTier:
    """One world tier the fields steer: its tier module, producer and bake channels."""
    tier: object
    producer: object
    artifact_name: str

    @property
    def channels(self) -> tuple[str, ...]:
        return self.producer.FIELD_CHANNELS


WORLD_TIERS = (
    WorldTier(coverage_tier, compact, "biome_compact_coverage.acbc"),
    WorldTier(family_tier, dressing, "biome_family_dressing.acbk"),
)


@dataclass(frozen=True)
class TierPlan:
    world: WorldTier
    directory: Path
    origins: tuple[int, ...]
    marker: object  # the VersionMarker to write once the chunks are re-baked


def changed_blocks(old: ground_fields.Fields, new: ground_fields.Fields, names) -> set[int]:
    """Landblocks where any of `names` differs between two rasters (absent is neutral)."""
    def grids(fields, word):
        stored = fields.blocks.get(word, {})
        return tuple(stored.get(fields.channel_index[name]) if name in fields.channel_index else None
                     for name in names)
    return {word for word in set(old.blocks) | set(new.blocks) if grids(old, word) != grids(new, word)}


def chunk_origins(words, side: int) -> tuple[int, ...]:
    return tuple(sorted({((word >> 8) - (word >> 8) % side) << 8 | ((word & 0xFF) - (word & 0xFF) % side)
                         for word in words}))


def baseline(directory: Path) -> ground_fields.Fields:
    """The shipped ground fields the world tiers were baked against; none means no regions."""
    side = fields_tier.WORLD_CHUNK_SIDE
    chunk = Path(directory) / fields_tier.chunk_file_name(0, side)
    if not chunk.is_file():
        return ground_fields.Fields(ground_fields.to_bytes(ground_fields.rasterize([])))
    return ground_fields.Fields.read(chunk)


def plan(old: ground_fields.Fields, new: ground_fields.Fields, repo: Path = ROOT) -> list[TierPlan]:
    plans = []
    for world in WORLD_TIERS:
        directory = world.tier.project_cache_directory(repo)
        marker = world.tier.read_version_marker(directory)
        expected = world.tier.source_versions(repo)
        if replace(marker, fields_tag=0) != replace(expected, fields_tag=0):
            raise RebakeError(
                f"{directory} was baked as {marker.describe()}, but the producer gives "
                f"{expected.describe()}: run the full tier bake (tools/setup_and_refresh.py)")
        if marker.fields_tag != old.tag(world.channels):
            raise RebakeError(
                f"{directory} was not baked against the shipped ground fields "
                f"({fields_tier.DIRECTORY_NAME}): run the full tier bake")
        origins = chunk_origins(changed_blocks(old, new, world.channels), marker.chunk_side)
        plans.append(TierPlan(world, directory, origins,
                              replace(marker, fields_tag=new.tag(world.channels))))
    return plans


def _swap_in(new: Path, target: Path, scratch: Path) -> None:
    """Replace `target` with `new`. A running editor holds tier chunks open with
    FILE_SHARE_DELETE, and Windows lets such a file be renamed away but not replaced in place, so
    the old chunk first moves into the scratch directory (deleted with it once unheld)."""
    aside = scratch / f"{target.name}.replaced"
    if target.exists():
        os.replace(target, aside)
    try:
        os.replace(new, target)
    except BaseException:
        if aside.exists():
            os.replace(aside, target)
        raise


def rebake(*, source: Path = DEFAULT_SOURCE, footprints: Path = DEFAULT_FOOTPRINTS,
           control: Path = DEFAULT_CONTROL, region_directory: Path | None = None,
           workers: int | None = None, repo: Path = ROOT) -> dict[str, object]:
    started = time.perf_counter()
    fields_directory = fields_tier.project_cache_directory(repo)
    old = baseline(fields_directory)
    new = ground_fields.load(region_directory)
    plans = plan(old, new, repo)
    rebaked = {}
    words = sorted({word for item in plans for origin in item.origins
                    for word in compact.region_words(origin, item.marker.chunk_side)})
    if words:
        inputs = compact.Inputs(source, footprints, control, tuple(words),
                                region_directory or regions.REGION_DIRECTORY)
        for item in plans:
            if not item.origins:
                continue
            tier = item.world.tier
            side = item.marker.chunk_side
            # The marker goes first, so an interrupted re-bake reads as incomplete and the
            # full bake (not a stale tier) is what the stage asks for.
            previous = tier.read_version_marker(item.directory)
            (item.directory / tier.VERSION_MARKER_NAME).unlink(missing_ok=True)
            scratch = item.directory.parent / f".{item.directory.name}.rebake.tmp"
            shutil.rmtree(scratch, ignore_errors=True)
            swapping = False
            try:
                for origin in item.origins:
                    item.world.producer._build_region(
                        inputs, scratch, origin_word=origin, side=side, workers=workers,
                        write_report=False)
                    # Set before the swap: from here a chunk may hold new bytes.
                    swapping = True
                    _swap_in(scratch / item.world.artifact_name,
                             item.directory / tier.chunk_file_name(origin, side), scratch)
            except BaseException:
                # Before any swap every chunk still matches the old marker; once one may have
                # started, the tier stays marked incomplete for the full bake.
                if not swapping:
                    tier.write_version_marker(item.directory, previous)
                raise
            finally:
                shutil.rmtree(scratch, ignore_errors=True)
            tier.write_version_marker(item.directory, item.marker)
            rebaked[tier.DIRECTORY_NAME] = [f"0x{origin:04X}" for origin in item.origins]
    ground_fields.build_tier(fields_directory, region_directory)
    return {
        "schema": "mattekar.biome-ground-cover-rebake-report.v1",
        "steered_blocks": len(new.blocks),
        "rebaked_chunks": rebaked,
        "seconds": round(time.perf_counter() - started, 3),
        "next": "run ac.biome.ReloadGroundFields in the editor",
    }


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--regions", type=Path, default=None,
                        help="ground-cover region directory (default: tools/biome/data/ground_cover)")
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--footprints", type=Path, default=DEFAULT_FOOTPRINTS)
    parser.add_argument("--terrain-control", type=Path, default=DEFAULT_CONTROL)
    parser.add_argument("--workers", type=int)
    args = parser.parse_args()
    try:
        report = rebake(source=args.source, footprints=args.footprints, control=args.terrain_control,
                        region_directory=args.regions, workers=args.workers)
    except (RebakeError, regions.RegionError, ground_fields.FieldError, ValueError) as error:
        print(f"ground-cover rebake: {error}", file=sys.stderr)
        return 1
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
