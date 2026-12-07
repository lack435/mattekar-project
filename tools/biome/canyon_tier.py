"""Build the local Northern Direlands tier from the reconciled world export."""
import argparse
from concurrent.futures import ProcessPoolExecutor, as_completed
import hashlib
import os
from pathlib import Path
from tempfile import TemporaryDirectory

from tools.biome import canyon_tile


RECIPE_REVISION = 1
CONTENT_PATH = Path("Mattekar/Rendition/BiomeCanyon/northern_direlands.accn")
WORLD_INPUTS = ("terrain_world.bin", "terrain_control.bin", "biome_scenery_footprints_v1.acbf")


def source_identity(assets):
    digest = hashlib.sha256(f"canyon:{RECIPE_REVISION}".encode("ascii"))
    region = Path(__file__).with_name("data") / "northern_direlands.json"
    for path in (region, *(assets / name for name in WORLD_INPUTS)):
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
    return digest.digest()


def refresh(assets, target, workers):
    identity = source_identity(assets)
    if canyon_tile.current(target, identity):
        print("Northern Direlands canyon tier is current; skipping the bake", flush=True)
        return
    from tools.biome import canyon_bake
    words = sorted(canyon_bake.eligible_words(
        canyon_bake.read_terrain_control(assets / "terrain_control.bin")))
    if not words:
        raise ValueError("The Northern Direlands boundary has no eligible terrain")
    workers = min(len(words), workers)
    target.parent.mkdir(parents=True, exist_ok=True)
    # A failed or concurrent run owns its own scratch files. The last complete
    # tier remains readable until the replacement is closed and validated.
    with TemporaryDirectory(prefix=".canyon-", dir=target.parent.parent) as scratch:
        directory = Path(scratch)
        with ProcessPoolExecutor(max_workers=workers) as pool:
            tasks = [pool.submit(canyon_bake.bake, assets, directory, words[i::workers])
                     for i in range(workers)]
            for task in as_completed(tasks):
                print(f"Baked {task.result()} canyon landblocks", flush=True)
        output = directory / target.name
        tiles = [directory / f"{(w >> 8) // 17 * 17:02x}{(w & 255) // 17 * 17:02x}"
                 / f"{w:04x}.npz" for w in words]
        canyon_tile.write_chunk(output, tiles, identity)
        if source_identity(assets) != identity or not canyon_tile.current(output, identity):
            raise ValueError("Canyon tier validation or input freshness check failed")
        output.replace(target)
    print(f"Published {len(words)} canyon landblocks, {target.stat().st_size:,} bytes", flush=True)


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=root / "ue/Content/AcAssets")
    parser.add_argument("--output", type=Path, default=root / "ue/Content" / CONTENT_PATH)
    parser.add_argument("--workers", type=int, default=min(8, max(1, (os.cpu_count() or 2) - 1)))
    args = parser.parse_args()
    if args.workers < 1:
        parser.error("--workers must be positive")
    refresh(args.assets, args.output, args.workers)
