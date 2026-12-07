"""Preview a world-tier recipe change on a few chunks before the full bake.

A recipe change (a kit rule, a capacity, a bake neutral) re-keys the whole tier, so its real bake
is the full one (tools/setup_and_refresh.py, 20-25 minutes a tier). While the recipe is still being
tuned, this bakes only the 17x17 chunks holding the named landblocks with the working tree's
producer and swaps them into the project tier in place, about 15-20 s a chunk; the editor can stay
open and picks them up on `ac.biome.ReloadGroundFields`. The runtime reads each chunk on its own,
so new and old chunks load side by side. The tier's version marker is left as it was: the next
refresh sees a stale tier and rebakes the whole world with the settled recipe.

CLI: `py -B -m tools.biome.tier_preview_v1 (coverage|family) 0xA9B4 [0xXXYY ...]`
"""
from __future__ import annotations

import argparse
import json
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
from tools.biome import ground_cover_rebake_v1 as rebake
from tools.rendition import biome_coverage_tier_v1 as coverage_tier
from tools.rendition import biome_family_dressing_tier_v1 as family_tier
from tools.rendition import biome_ground_fields_tier_v1 as fields_tier

TIERS = {
    "coverage": rebake.WorldTier(coverage_tier, compact, "biome_compact_coverage.acbc"),
    "family": rebake.WorldTier(family_tier, dressing, "biome_family_dressing.acbk"),
}


def preview(tier_name: str, words, *, repo: Path = ROOT, workers: int | None = None) -> dict[str, object]:
    started = time.perf_counter()
    world = TIERS[tier_name]
    directory = world.tier.project_cache_directory(repo)
    side = world.tier.read_version_marker(directory).chunk_side
    origins = rebake.chunk_origins(words, side)
    # A recipe change may add channels; the producer and the editor read the regenerated fields.
    ground_fields.build_tier(fields_tier.project_cache_directory(repo))
    targets = tuple(sorted({word for origin in origins for word in compact.region_words(origin, side)}))
    inputs = compact.Inputs(rebake.DEFAULT_SOURCE, rebake.DEFAULT_FOOTPRINTS, rebake.DEFAULT_CONTROL, targets)
    scratch = directory.parent / f".{directory.name}.preview.tmp"
    shutil.rmtree(scratch, ignore_errors=True)
    try:
        for origin in origins:
            world.producer._build_region(inputs, scratch, origin_word=origin, side=side, workers=workers,
                                         write_report=False)
            rebake._swap_in(scratch / world.artifact_name, directory / world.tier.chunk_file_name(origin, side),
                            scratch)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    return {
        "schema": "mattekar.biome-tier-preview-report.v1",
        "tier": tier_name,
        "previewed_chunks": [f"0x{origin:04X}" for origin in origins],
        "seconds": round(time.perf_counter() - started, 3),
        "next": "run ac.biome.ReloadGroundFields in the editor; the full refresh rebakes the whole tier",
    }


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("tier", choices=sorted(TIERS))
    parser.add_argument("words", nargs="+", type=lambda value: int(value, 16),
                        help="landblock words (0xXXYY) whose chunks to preview")
    parser.add_argument("--workers", type=int)
    args = parser.parse_args()
    print(json.dumps(preview(args.tier, args.words, workers=args.workers), indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(_main())
