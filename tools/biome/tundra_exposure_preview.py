"""Preview terrain-driven tundra exposure on the four promotion study sites.

Run with python -m tools.biome.tundra_exposure_preview OUTPUT.png [--assets DIR].
Cells are scored for bedrock exposure only. Fitting individual pieces comes later.
"""

import argparse
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

from tools.biome import family_v1 as family
from tools.biome import production_v1 as production
from tools.biome import scenery_footprints_v1 as scenery
from tools.biome.canyon_bake import smooth
from tools.biome.canyon_drainage import Elevations
from tools.biome.production_source_v1 import read_terrain_control


SITES = ((0xA924, "Reference"), (0xAB1E, "Independent highland"),
         (0xA728, "Family transition"), (0xAD27, "Outside control"))
BLOCK_M = 192
STRONG = 0.60
# snow_corner_v1.scour_transition_value uses this axis with Y pointing south.
# Here both positions and derivatives use AC east/north.
WIND_EAST, WIND_NORTH = np.array([0.83, -0.55]) / np.hypot(0.83, 0.55)


def terrain_exposure(heights, east, north):
    """Windward grade and convex shoulders, sampled across tile boundaries."""
    z = heights.sample(east, north)
    dx = (heights.sample(east + 12, north) - heights.sample(east - 12, north)) / 24
    dy = (heights.sample(east, north + 12) - heights.sample(east, north - 12)) / 24
    neighbors = [heights.sample(east + x, north + y)
                 for x, y in ((48, 0), (-48, 0), (0, 48), (0, -48))]
    relief = z - np.mean(neighbors, axis=0)
    grade = np.hypot(dx, dy)
    shoulder = smooth(-0.5, 4.0, relief)
    windward = smooth(-0.12, 0.35, dx * WIND_EAST + dy * WIND_NORTH)
    # Flat basins stay quiet. Rigid shelf pieces already have a 32-degree ceiling.
    support = 1.0 - smooth(np.tan(np.deg2rad(25)), np.tan(np.deg2rad(32)), grade)
    return (0.60 * shoulder + 0.40 * windward) * support, dx, dy


@lru_cache(maxsize=65536)
def snow_weight(primary, secondary, blend, volcanic):
    sample = family.classify_texel((primary, secondary, blend, 0), volcanic_context=volcanic)
    if sample.dominant != family.SNOW:
        return 0.0
    return float(1 - sample.blend)


def block_preview(control, heights, word):
    n = control.resolution
    bx, by = divmod(word, 256)
    offset = (np.arange(n) + 0.5) * BLOCK_M / n
    east, north = np.meshgrid(bx * BLOCK_M + offset, by * BLOCK_M + offset)
    exposure, dx, dy = terrain_exposure(heights, east, north)
    indices, weights = control.decode(word)
    volcanic = family.volcanic_context(control, word)
    admission = np.fromiter(
        (0.0 if road else snow_weight(a, b, blend, volcanic)
         for a, b, blend, road in zip(indices[::2], indices[1::2], weights[::2], weights[1::2])),
        dtype=float, count=n*n,
    ).reshape(n, n)
    score = exposure * admission
    # Neutral relief preserves the context where terrain or roads veto the treatment.
    shade = np.clip(74 + dx * 32 + dy * 42, 34, 115)
    gray = np.stack((shade, shade + 4, shade + 7), axis=-1)
    snow = np.array([165, 190, 201]) + (shade[:, :, None] - 74) * 0.55
    base = np.where(admission[:, :, None] > 0, snow, gray)
    tint = smooth(0.32, 0.85, score)[:, :, None]
    rgb = base * (1 - tint) + np.array([176, 76, 22]) * tint
    return Image.fromarray(np.uint8(np.clip(rgb[::-1], 0, 255))), score, admission


def frozen_weight(control, word):
    """Share of actual ice or snow. Alpine rock belongs to the snow family too."""
    n = control.resolution
    index, weight = (np.frombuffer(data, np.uint8).reshape(n, n, 2)
                     for data in control.decode(word))
    secondary = weight[:, :, 0] / 255.0
    return (1.0 - secondary) * np.isin(index[:, :, 0], (2, 15)) + secondary * np.isin(index[:, :, 1], (2, 15))


def review_point(control, score, footprint, word):
    """Find a wind-exposed patch of ice or snow with an open 10.5 m square."""
    n = control.resolution
    occupied = np.unpackbits(np.frombuffer(footprint.to_bytes(n*n//8, "little"), np.uint8),
                             bitorder="little").reshape(n, n)
    open_scores = np.where(occupied | (frozen_weight(control, word) < 0.5), 0.0, score)
    windows = np.lib.stride_tricks.sliding_window_view(open_scores, (7, 7))
    weakest = windows.min(axis=(-2, -1))
    for index in np.argsort(-weakest, axis=None, kind="stable"):
        row, col = np.unravel_index(index, weakest.shape)
        if weakest[row, col] < STRONG:
            break
        if all(not production._coverage_road_masked(control, word, x, y)
               and not production._coverage_water_bank_masked(control, word, x, y)
               for y in range(row, row+7) for x in range(col, col+7)):
            return row+3, col+3
    return None


def draw_preview(assets, output):
    control = read_terrain_control(assets / "terrain_control.bin")
    heights = Elevations(assets / "terrain_world.bin")
    n = control.resolution
    width = 3 * n
    paper = Image.new("RGB", (2 * width + 54, 2 * width + 190), "#171d21")
    draw = ImageDraw.Draw(paper)
    title = ImageFont.load_default(size=22)
    label = ImageFont.load_default(size=16)
    detail = ImageFont.load_default(size=14)
    draw.text((18, 12), "Tundra outcrop exposure", font=title)
    draw.text((18, 43), "Orange: stronger exposure   |   Blue: eligible snow family   |   Gray: excluded terrain or road",
              font=detail)
    draw.text((18, 65), "North up. White box: measured block. Cross: A924 contact group. Ring: ice or snow inspection site.",
              font=detail)
    for i, (word, name) in enumerate(SITES):
        bx, by = divmod(word, 256)
        left, top = 18 + i % 2 * (width + 18), 112 + i // 2 * (width + 46)
        marker = None
        draw.text((left, top - 22), f"{word:04X}   {name}", font=label)
        for iy in (-1, 0, 1):
            for ix in (-1, 0, 1):
                tile, score, admission = block_preview(control, heights, (bx + ix) * 256 + by + iy)
                paper.paste(tile, (left + (ix + 1) * n, top + (1 - iy) * n))
                if ix == iy == 0:
                    strong = np.mean(score >= STRONG) * 100
                    eligible = np.mean(admission > 0) * 100
                    print(f"{word:04X} eligible={eligible:.1f}% strong={strong:.1f}% max={score.max():.3f}")
                    summary = f"{eligible:.1f}% eligible   |   {strong:.1f}% scores at least {STRONG:.2f}"
                    if word == 0xA924:
                        col, row = int(145.8 * n / BLOCK_M), int(30.6 * n / BLOCK_M)
                        print(f"A924 contact group score={score[row, col]:.3f}")
                        marker = row, col
                    elif name == "Independent highland":
                        masks = scenery.read(assets / scenery.ARTIFACT_NAME, required_targets=(word,))
                        footprint = masks.fine_masks[n].get(word)
                        if footprint is not None:
                            marker = review_point(control, score, footprint, word)
                        if marker is not None:
                            row, col = marker
                            x, y = (col + 0.5) * BLOCK_M / n, (row + 0.5) * BLOCK_M / n
                            z = heights.sample(bx * BLOCK_M + x, by * BLOCK_M + y)
                            cell = (word << 16) + int(x//24)*8 + int(y//24) + 1
                            print(f"Inspection point 0x{cell:08X} ({x:.2f}, {y:.2f}, {z:.2f}) m")
        draw.rectangle((left+n, top+n, left+2*n-1, top+2*n-1), outline="white")
        if marker is not None:
            row, col = marker
            cx, cy = left+n+col, top+2*n-1-row
            if word == 0xA924:
                draw.line((cx-4, cy, cx+4, cy), fill="white")
                draw.line((cx, cy-4, cx, cy+4), fill="white")
            else:
                draw.ellipse((cx-5, cy-5, cx+5, cy+5), outline="white", width=2)
        draw.text((left, top + width + 2), summary, font=detail)
    output.parent.mkdir(parents=True, exist_ok=True)
    paper.save(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--assets", type=Path, default=Path("ue/Content/AcAssets"))
    args = parser.parse_args()
    draw_preview(args.assets, args.output)
