"""Pilot bake of the swash, upper beach and rocky slopes of native desert coasts.

Run with --output outside the source tree or under ue/Saved and pass landblock
words to audition. Each landblock owns its placements; field gutters come from
the neighbouring terrain without extending that ownership.
"""

import argparse
import io
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

import numpy as np
from PIL import Image

from tools.biome import (
    desert_coast_bluffs,
    desert_coast_edge,
    desert_coast_ripples,
    desert_coast_upper,
    scenery_footprints_v1,
)
from tools.biome.canyon_drainage import Elevations
from tools.biome.wetland_fields import STEP, noise, smooth
from tools.biome.wetland_world import WetlandWorld

SIDE = round(192 / STEP)
GUTTER = 2
# Mesh slot, local east/north in half cm, terrain height in cm, yaw and
# the three mesh scales (1/256). Each point belongs to exactly one landblock.
PEBBLE = struct.Struct("<BHHfHHHH")
SEA = (18, 19, 20)


def native_patch(terrain, word):
    bx, by = divmod(word, 256)
    patch = np.full((11, 11), 255, np.uint8)
    for oy in range(-1, 2):
        for ox in range(-1, 2):
            x, y = bx + ox, by + oy
            if not (0 <= x < 255 and 0 <= y < 255):
                continue
            record = terrain.record(x * 256 + y)
            if record is None:
                continue
            i, j = 1 + ox * 8, 1 + oy * 8
            left, top = max(0, i), max(0, j)
            right, bottom = min(11, i + 9), min(11, j + 9)
            patch[top:bottom, left:right] = (
                record[1][top - j : bottom - j, left - i : right - i] >> 2
            ) & 31
    return patch


def shore_fields(world, word, contacts=None, blocked_words=()):
    if contacts is None:
        contacts = desert_coast_bluffs.beach_contacts(world.terrain, word)
    if not contacts:
        return None
    patch = native_patch(world.terrain, word)
    if not np.isin(patch, SEA).any() or not np.isin(patch, (10, 12)).any():
        return None
    # Include an extra sample for centred gradients at both gutter edges.
    axis = (np.arange(-GUTTER - 1, SIDE + GUTTER + 1) + 0.5) * STEP
    east, south = np.meshgrid(axis, axis)
    u, v = east / 24 + 1, (192 - south) / 24 + 1
    i, j = np.floor(u).astype(int), np.floor(v).astype(int)
    u, v = u - i, v - j
    sea = np.zeros_like(east)
    sand = np.zeros_like(east)
    stony = np.zeros_like(east)
    for a, b, weight in (
        (0, 0, (1 - u) * (1 - v)),
        (1, 0, u * (1 - v)),
        (0, 1, (1 - u) * v),
        (1, 1, u * v),
    ):
        material = patch[j + b, i + a]
        sea += np.isin(material, SEA) * weight
        sand += (material == 10) * weight
        stony += (material == 12) * weight
    gy, gx = np.gradient(sea, STEP)
    gradient = np.maximum(0.001, np.hypot(gx, gy))
    shore = (0.5 - sea) / gradient
    cover = smooth(0.13, 0.44, sand + stony * 0.82) * (1 - smooth(9.0, 11.0, shore))
    keep = np.s_[1:-1, 1:-1]
    if not np.any(cover[keep] > 0.002):
        return None
    x = (word >> 8) * 192 + east[keep]
    y = -((word & 255) + 1) * 192 + south[keep]
    road = world.weights(
        np.clip(x, 0.76, 255 * 192 - 0.76), np.clip(y, -255 * 192 + 0.76, -0.76), []
    )[0]
    coast = desert_coast_bluffs.desert_influence(
        x, y, contacts, 48.0, 112.0
    ) * desert_coast_bluffs.border_clearance(x, y, word, blocked_words)
    cover = cover[keep] * (1 - smooth(0.01, 0.20, road)) * coast
    shore = shore[keep]
    rgba = np.stack(
        (
            (np.clip(shore, -8, 12) + 8) / 20,
            0.5 - 0.5 * (gx / gradient)[keep],
            0.5 - 0.5 * (gy / gradient)[keep],
            cover,
        ),
        axis=-1,
    )
    return rgba, shore, sand[keep], stony[keep], x, y


def strand(fields, height, word, footprint):
    rgba, shore, sand, stony, x, y = fields
    # This phase is shared with the material. Only metre-scale coordinates
    # enter the waves, and they are continuous across landblock edges.
    tide = (
        0.35 * np.sin(x * 0.41 + y * 0.28)
        + 0.27 * np.sin(y * 0.67 - x * 0.22)
        + 0.12 * np.sin(y * 2.2 + x * 0.9)
    )
    offset = (
        shore
        + tide
        - 5.15
        - 0.96 * (noise(x, y, 4.7, 451) - 0.5)
        - 0.37 * (noise(x, y, 1.8, 870) - 0.5)
    )
    width = 0.18 + 0.25 * noise(x, y, 3.6, 2711)
    core = np.exp(-0.5 * (offset / width) ** 2)
    fringe = np.exp(-0.5 * (offset / (width + 0.52)) ** 2)
    run = 0.26 + 0.74 * smooth(0.16, 0.68, noise(x, y, 2.5, 8327))
    # Preserve a thin trace on native gravel instead of doubling its shingle.
    stone_share = stony / np.maximum(0.001, sand + stony)
    density = (
        (1 - 0.86 * smooth(0.08, 0.82, stone_share))
        * rgba[:, :, 3]
        * run
        * (0.55 + 0.45 * noise(x, y, 6.1, 911))
    )
    chance = density * (0.62 * core + 0.034 * fringe)
    interior = np.s_[GUTTER:-GUTTER, GUTTER:-GUTTER]
    rows, cols = np.nonzero((abs(offset[interior]) < 2.8) & (chance[interior] > 0.0001))
    rng = np.random.default_rng(98211 + word)
    rows = np.repeat(rows + GUTTER, 9)
    cols = np.repeat(cols + GUTTER, 9)
    ox, oy = rng.uniform(-0.5, 0.5, (2, len(rows)))

    # Sample continuously inside each candidate cell, including its neighbour
    # across a page edge. Jitter itself never crosses the owning cell boundary.
    def sample(field):
        fx, fy = ox % 1, oy % 1
        i, j = cols + (ox < 0) * -1, rows + (oy < 0) * -1
        return ((1 - fx) * field[j, i] + fx * field[j, i + 1]) * (1 - fy) + (
            (1 - fx) * field[j + 1, i] + fx * field[j + 1, i + 1]
        ) * fy

    keep = (rng.random(len(rows)) < sample(chance)) & (sample(shore) > 1.65)
    px, north = (
        x[rows, cols][keep] + ox[keep] * STEP,
        -y[rows, cols][keep] - oy[keep] * STEP,
    )
    bits = ((north % 192) / 1.5).astype(int) * 128 + ((px % 192) / 1.5).astype(int)
    clear = np.fromiter(
        (not ((footprint >> int(bit)) & 1) for bit in bits), bool, count=len(bits)
    )
    px, north = px[clear], north[clear]
    count = len(px)
    size = rng.triangular(1.9, 5.4, 13.2, count) * np.where(
        rng.random(count) < 0.045, 1.4, 1.0
    )
    sx, sy, sz = np.clip(
        np.rint(
            np.stack(
                (
                    size,
                    size * rng.uniform(0.69, 1.04, count),
                    size * rng.uniform(0.75, 1.26, count),
                )
            )
            * 256
        ).astype(int),
        1,
        65535,
    )
    z = height.sample(px, north) * 100
    if not np.isfinite(z).all():
        raise ValueError(f"Missing terrain height in coastal page {word:04X}")
    records = zip(
        rng.integers(9, size=count),
        np.clip(np.rint(px % 192 * 200), 0, 38399).astype(int),
        np.clip(np.rint(north % 192 * 200), 0, 38399).astype(int),
        z,
        rng.integers(65536, size=count),
        sx,
        sy,
        sz,
    )
    return b"".join(PEBBLE.pack(*row) for row in records)


def bake(assets, words, target):
    words = sorted(set(words))
    if not words or any(
        word < 0 or word > 0xFEFE or (word & 255) == 255 for word in words
    ):
        raise ValueError("Expected outdoor landblock words")
    world = WetlandWorld(assets)
    height = Elevations(assets / "terrain_world.bin")
    masks = scenery_footprints_v1.read(
        assets / scenery_footprints_v1.ARTIFACT_NAME, required_targets=words
    )
    if masks.failed_words:
        raise ValueError(
            f"Incomplete coastal scenery footprints: {sorted(masks.failed_words)}"
        )
    counts = {}
    target.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".desert-coast-", dir=target.parent) as scratch:
        output = Path(scratch) / target.name
        with ZipFile(output, "w", compression=ZIP_DEFLATED) as archive:
            has_upper = False
            for word in words:
                contacts = desert_coast_bluffs.beach_contacts(world.terrain, word)
                fields = shore_fields(world, word, contacts)
                bluff = desert_coast_bluffs.build(world, height, word, contacts)
                upper, catches = desert_coast_upper.build(
                    world, height, word, contacts, masks.fine_masks[128][word]
                )
                dune, trimming, edge_catches = desert_coast_edge.build(
                    world, height, word, contacts, masks.fine_masks[128][word], bluff, upper
                )
                catches += edge_catches
                pieces = b""
                images = {}
                if fields is not None:
                    pixels = np.uint8(np.clip(fields[0], 0, 1) * 255 + 0.5)
                    if pixels[GUTTER:-GUTTER, GUTTER:-GUTTER, 3].any():
                        pieces = strand(
                            fields, height, word, masks.fine_masks[128][word]
                        )
                        images["swash"] = Image.fromarray(pixels)
                if bluff is not None:
                    images["bluff"] = bluff
                if upper is not None:
                    images["upper"] = upper
                    has_upper = True
                if dune is not None:
                    images["dune"] = dune
                if trimming:
                    archive.writestr(ZipInfo(f"{word:04x}/grass.z"), trimming)
                if catches:
                    archive.writestr(
                        ZipInfo(f"{word:04x}/catches.bin"),
                        catches,
                        compress_type=ZIP_DEFLATED,
                    )
                if not images:
                    continue
                for name, image in images.items():
                    buf = io.BytesIO()
                    image.save(buf, format="PNG")
                    archive.writestr(ZipInfo(f"{word:04x}/{name}.png"), buf.getvalue())
                archive.writestr(
                    ZipInfo(f"{word:04x}/pebbles.bin"),
                    pieces,
                    compress_type=ZIP_DEFLATED,
                )
                counts[word] = len(pieces) // PEBBLE.size
            if has_upper:
                packed = io.BytesIO()
                desert_coast_ripples.surface().save(packed, format="PNG")
                archive.writestr(
                    ZipInfo("surfaces/wind-ripples.png"), packed.getvalue()
                )
        output.replace(target)
    return counts


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--assets",
        type=Path,
        default=Path(__file__).resolve().parents[2] / "ue/Content/AcAssets",
    )
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("landblocks", nargs="+", type=lambda text: int(text, 16))
    args = parser.parse_args()
    print(
        {
            f"{w:04X}": n
            for w, n in bake(args.assets, args.landblocks, args.output).items()
        }
    )
