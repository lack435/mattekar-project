"""Fit one contact outcrop to exposed ice or snow for a transient PIE audition."""
import argparse
import base64
import io
import math
from pathlib import Path
import random

import numpy as np
from PIL import Image

from tools.biome import production_v1 as production
from tools.biome import scenery_footprints_v1 as scenery
from tools.biome import snow_corner_v1 as snow
from tools.biome.canyon_drainage import Elevations
from tools.biome.production_source_v1 import read_terrain_control
from tools.biome.tundra_exposure_preview import (
    BLOCK_M, WIND_EAST, WIND_NORTH, block_preview, frozen_weight, review_point, terrain_exposure,
)
from ue.Tools.manifest_io import write_json_atomic


def layout(rng):
    """Offsets in metres along the contour and downhill across its exposed lip."""
    for along, across in ((-3.35, 0.6), (0, -0.35), (3.30, -0.45)):
        yield 9, along, across, rng.uniform(.84, .98), rng.uniform(-.12, .12), .30
    for along, across in ((-5.3, .55), (5.4, .35)):
        yield 10, along, across, rng.uniform(.55, .72), rng.uniform(-.5, .5), .10
    for along, across in ((-3.7, 1.25), (.8, 1.20), (4.0, .9)):
        for _ in range(rng.randint(3, 6)):
            yield (4, along+rng.uniform(-1.2, 1.2), across+rng.uniform(0, 1.1),
                   rng.uniform(.75, 1.25), rng.uniform(-math.pi, math.pi), .025)


MESH = {9: "SM_TundraEmbeddedSlate", 10: "SM_TundraScreeCluster", 4: "SM_TundraLooseGravel"}
PLANTS = {3: "SM_TundraJuniperMat", 6: "SM_TundraRibbonGrass", 8: "SM_TundraCushionGrass"}


def open_footprint(local, radius, control, word, ice, footprint):
    n = control.resolution
    low = np.floor((local - radius) * n / BLOCK_M).astype(int)
    high = np.floor((local + radius) * n / BLOCK_M).astype(int)
    if low.min() < 0 or high.max() >= n:
        return False
    return not any(ice[j, i] < .5 or (footprint >> int(j*n+i)) & 1
                   or production._coverage_road_masked(control, word, i, j)
                   or production._coverage_water_bank_masked(control, word, i, j)
                   for j in range(low[1], high[1]+1) for i in range(low[0], high[0]+1))


def plant_pockets(rocks, start, heights, control, word, ice, footprint, rng):
    """Trace through each fitted shelf along the prevailing wind to its lee edge."""
    stones = []
    for row in rocks:
        name = row["mesh"]
        tx, ty = row["forward"][:2]
        frame = np.array([[tx, -ty], [ty, tx]])
        xy = np.array(row["absolute_cm"][:2]) * [.01, -.01]
        axes = np.array({MESH[9]: (3.8, 1.5), MESH[10]: (2.65, 1.65),
                         MESH[4]: (.20, .15)}[name]) * row["scale"]
        stones.append((name, xy, frame, axes))
    wind = np.array([WIND_EAST, WIND_NORTH])
    plants, occupied = [], []
    for name, anchor, frame, axes in stones:
        if name != MESH[9]:
            continue
        # Leave a gap between pockets rather than planting a hedge.
        pocket = rng.uniform(-.48, .48)
        for species in (3, 8, 6, 8, 6, 8):
            size = rng.uniform(.82, 1.24)
            radius = snow.ADMISSION_RADII_CM[species]*size/100
            inside = np.array([np.clip(pocket+rng.uniform(-.49, .49), -.9, .9), 0.])
            direction = frame @ wind / axes
            a = direction @ direction
            b = inside @ direction
            exit_m = (math.sqrt(b*b + a*(1-inside @ inside))-b)/a
            xy = anchor + frame.T @ (inside*axes) + wind*(exit_m+radius+rng.uniform(.10, 2.1))
            if any(np.linalg.norm((basis @ (xy-centre))/(bounds+radius*.72)) < 1
                   for _, centre, basis, bounds in stones):
                continue
            if any(np.linalg.norm(xy-other) < .85*(radius+r) for other, r in occupied):
                continue
            if not open_footprint(xy-start, radius, control, word, ice, footprint):
                continue
            x, y = xy
            z = float(heights.sample(x, y))
            dx = float(heights.sample(x+radius, y)-heights.sample(x-radius, y))/(2*radius)
            dy = float(heights.sample(x, y+radius)-heights.sample(x, y-radius))/(2*radius)
            if math.hypot(dx, dy) > math.tan(math.radians(snow.SLOPE_DEGREES[species])):
                continue
            if any(abs(heights.sample(x+u, y+v)-(z+dx*u+dy*v)) >
                   snow.OPEN_GROUND_SUPPORT_TOLERANCE_DEFAULT_CM/100
                   for u, v in ((radius, 0), (-radius, 0), (0, radius), (0, -radius))):
                continue
            angle = math.atan2(frame[0, 1], frame[0, 0]) + rng.uniform(-.65, .65)
            tx, ty = math.cos(angle), math.sin(angle)
            plants.append(dict(mesh=PLANTS[species], absolute_cm=[x*100, -y*100, z*100],
                               forward=[tx, -ty, dx*tx+dy*ty], up=[-dx, dy, 1], scale=size))
            occupied.append((xy, radius))
    return plants


def contact_mask(rows, center, start, control, word, ice, footprint):
    """Rasterize accepted contacts, clipping the fringe against the placement exclusions."""
    side, span = 128, 32.0
    lower = center - span/2
    samples = (np.arange(side)+.5)*span/side
    east, north = np.meshgrid(lower[0]+samples, lower[1]+samples)
    value = np.zeros((side, side))
    # Half-axes include a broken skirt outside the rock silhouette. Gravel only
    # exposes small, intermittent pockets on the melt edge.
    lobes = {MESH[9]: (5.3, 2.55, .80), MESH[10]: (3.7, 2.20, .72),
             MESH[4]: (.65, .45, .46)}
    for piece in rows:
        x, y, _ = piece["absolute_cm"]
        dx, dy = east-x/100, north+y/100
        tx, ty, _ = piece["forward"]
        length, width, strength = lobes[piece["mesh"]]
        along = (dx*tx-dy*ty)/(length*piece["scale"])
        across = (dx*ty+dy*tx)/(width*piece["scale"])
        grain = .08*np.sin(dx*2.1+dy) + .07*np.sin(dy*2.8-dx*.6)
        edge = np.clip((1+grain-np.hypot(along, across))/.55, 0, 1)
        # Let ice show between bands of exposed rock at the melt edge.
        bands = np.sin(across*13 + 1.7*np.sin(along*4.5) + .6*np.sin(dy*3))
        broken = .80 + .20*bands
        value = np.maximum(value, strength*broken*edge**2*(3-2*edge))
    n = control.resolution
    # Leave a mask texel of clearance at each excluded cell's boundary
    # so bilinear filtering cannot bleed bedrock onto a road or a blocked cell.
    margin = span/side
    for oy in (-margin, margin):
        for ox in (-margin, margin):
            ix = np.floor((east+ox-start[0])*n/BLOCK_M).astype(int)
            iy = np.floor((north+oy-start[1])*n/BLOCK_M).astype(int)
            active = value > 0
            for j, i in np.unique(np.stack((iy[active], ix[active]), axis=1), axis=0):
                if (not (0 <= i < n and 0 <= j < n) or ice[j, i] < .5
                        or footprint >> int(j*n+i) & 1
                        or production._coverage_road_masked(control, word, i, j)
                        or production._coverage_water_bank_masked(control, word, i, j)):
                    value[(ix == i) & (iy == j)] = 0
    # Unreal imports the transient PNG as sRGB. Encode linear coverage here.
    encoded = np.where(value <= .0031308, 12.92*value, 1.055*value**(1/2.4)-.055)
    stream = io.BytesIO()
    Image.fromarray(np.uint8(np.rint(encoded*255))).convert("RGB").save(stream, format="PNG")
    return dict(origin_scale_cm=[lower[0]*100, -lower[1]*100, 1/(span*100), -1/(span*100)],
                png=base64.b64encode(stream.getvalue()).decode("ascii"))


def fit(assets, word):
    heights = Elevations(assets / "terrain_world.bin")
    control = read_terrain_control(assets / "terrain_control.bin")
    masks = scenery.read(assets / scenery.ARTIFACT_NAME, required_targets=(word,))
    result = fit_block(heights, control, masks, word)
    if result is None:
        raise ValueError(f"No supported outcrop on open snow or ice in {word:04X}")
    return result


def fit_block(heights, control, masks, word):
    n = control.resolution
    footprint = masks.fine_masks[n].get(word)
    if footprint is None:
        raise ValueError(f"Missing scenery footprint for {word:04X}")
    _, score, _ = block_preview(control, heights, word)
    marker = review_point(control, score, footprint, word)
    if marker is None:
        return None
    row, col = marker
    bx, by = divmod(word, 256)
    start = np.array([bx, by]) * BLOCK_M
    center = start + (np.array([col, row]) + .5) * BLOCK_M / n
    _, dx, dy = terrain_exposure(heights, *center)
    # On a nearly level summit the prevailing wind supplies a stable direction.
    downhill = -np.array([dx, dy]) if math.hypot(dx, dy) > .04 else np.array([WIND_EAST, WIND_NORTH])
    downhill /= np.linalg.norm(downhill)
    tangent = np.array([-downhill[1], downhill[0]])
    ice = frozen_weight(control, word)
    rows = []
    rng = random.Random((word << 16) + int(row*n + col))
    for species, along, across, size, wobble, burial in layout(rng):
        x, y = center + along*tangent + across*downhill
        z = float(heights.sample(x, y))
        radius = snow.RADII_CM[species] * size / 100
        dx = float(heights.sample(x + radius, y) - heights.sample(x - radius, y)) / (2*radius)
        dy = float(heights.sample(x, y + radius) - heights.sample(x, y - radius)) / (2*radius)
        if math.hypot(dx, dy) > math.tan(math.radians(snow.SLOPE_DEGREES[species])):
            continue
        local = np.array([x, y]) - start
        if not open_footprint(local, radius, control, word, ice, footprint):
            continue
        angle = math.atan2(tangent[1], tangent[0]) + wobble
        axis = np.array([math.cos(angle), math.sin(angle)])
        width = {9: 1.52, 10: 1.72, 4: .15}[species] * size
        side = np.array([-axis[1], axis[0]]) * width
        ends = axis * radius
        gap = max(abs(z + dx*u + dy*v - heights.sample(x+u, y+v))
                  for u, v in (ends, -ends, side, -side, ends+side, ends-side, -ends+side, -ends-side))
        if gap > {9: .45, 10: .32, 4: .035}[species]:
            continue
        rows.append(dict(mesh=MESH[species], absolute_cm=[x*100, -y*100, (z-burial)*100],
                         forward=[axis[0], -axis[1], dx*axis[0] + dy*axis[1]],
                         up=[-dx, dy, 1], scale=size))
    if not any(piece["mesh"] == MESH[9] for piece in rows):
        return None
    plants = plant_pockets(rows, start, heights, control, word, ice, footprint, rng)
    return dict(landblock=int(word), anchor_ac_m=(center-start).tolist(), pieces=rows+plants,
                ground=contact_mask(rows, center, start, control, word, ice, footprint))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("landblock", type=lambda value: int(value, 16))
    parser.add_argument("output", type=Path)
    parser.add_argument("--assets", type=Path, default=Path("ue/Content/AcAssets"))
    args = parser.parse_args()
    try:
        result = fit(args.assets, args.landblock)
    except ValueError as exc:
        parser.exit(1, f"{exc}\n")
    write_json_atomic(args.output, result, indent=2, encoding="ascii")
    print({name: sum(p["mesh"] == name for p in result["pieces"])
           for name in (*MESH.values(), *PLANTS.values())})
