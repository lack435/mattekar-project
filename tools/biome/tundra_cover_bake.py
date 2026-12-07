"""Bake clustered ground cover for the regional slate audition."""
from collections import Counter, defaultdict
from concurrent.futures import ProcessPoolExecutor
from functools import lru_cache
import io
import os

import numpy as np
from PIL import Image

from tools.biome import scenery_footprints_v1 as scenery
from tools.biome.canyon_drainage import Elevations
from tools.biome.production_source_v1 import read_terrain_control
from tools.biome.production_temperate_v1 import _coverage_water_bank_masked
from tools.biome.tundra_exposure_preview import BLOCK_M, terrain_exposure
from tools.biome.tundra_slate_bake import GRASS_TYPES, bake_area, paint_tile
from tools.map.p0_spike import TerrainControl, TerrainWorld
from ue.Tools.manifest_io import write_json_atomic


TRAILING_WILLOW = 6
TRAILING_RADIUS_M = 3.55  # Encloses the outermost fork in all three LODs.
SEDGE, COTTONGRASS = 7, 8


def contour_bearings(centres, bearings, heights):
    """Turn across the grade and keep the colony's own bearing on flats."""
    cx, cy = np.clip(centres.T, 5, 255*BLOCK_M-5.001)
    gx = heights.sample(cx+5, cy) - heights.sample(cx-5, cy)
    gy = heights.sample(cx, cy+5) - heights.sample(cx, cy-5)
    contour = np.arctan2(-gx, gy)
    contour += np.where(np.cos(bearings-contour) < 0, np.pi, 0) + .18*np.sin(bearings)
    return np.where(np.hypot(gx, gy) > .75, contour, bearings)


def sedge_strips(bx, by, heights):
    rng = np.random.default_rng([0x5ED6, bx, by])
    centres = (rng.random((180, 2)) + [bx, by])*BLOCK_M
    bearings = contour_bearings(centres, rng.uniform(-np.pi, np.pi, len(centres)), heights)
    parent = np.repeat(np.arange(len(centres)), rng.integers(4, 12, len(centres)))
    yaw = bearings[parent]
    along = rng.uniform(-1., 1., len(parent))*rng.uniform(2.4, 8., len(centres))[parent]
    across = rng.normal(0, .55, len(parent)) + .34*np.sin(along*.73)
    east = centres[parent, 0] + along*np.cos(yaw) - across*np.sin(yaw)
    north = centres[parent, 1] + along*np.sin(yaw) + across*np.cos(yaw)
    kinds = np.where(rng.random(len(parent)) < .20, COTTONGRASS, SEDGE)
    return np.column_stack((east, north, kinds, rng.random(len(centres))[parent],
                            yaw+rng.uniform(-.67, .67, len(parent)), rng.uniform(.72, 1.31, len(parent))))


def hollow_strength(heights, east, north, z, grade):
    # Departure below the surrounding plane picks a trough even on a hillside.
    # The two spans cover both narrow folds and shallower, broader hollows.
    depth = np.zeros_like(east)
    for span in (18., 36.):
        rim = (heights.sample(east+span, north) + heights.sample(east-span, north)
               + heights.sample(east, north+span) + heights.sample(east, north-span))*.25
        depth = np.maximum(depth, (rim-z)/span)
    return np.clip((depth-.006)/.068, 0, 1)*np.clip((.38-grade)/.22, 0, 1)


@lru_cache(maxsize=64)
def candidates(bx, by, heights):
    """Anchor colonies anywhere, including across a landblock edge."""
    rng = np.random.default_rng([0x1C4E, bx, by])
    count = 680
    centres = rng.uniform(0, BLOCK_M, (count, 2)) + np.array([bx, by]) * BLOCK_M
    willow = rng.random(count) < .23
    members = np.where(willow, rng.integers(2, 5, count), rng.integers(4, 11, count))
    parent = np.repeat(np.arange(count), members)
    willow = willow[parent]
    bearings = rng.uniform(0, 2*np.pi, count)
    contour = contour_bearings(centres, bearings, heights)
    angle = np.where(willow, bearings[parent], contour[parent])
    along = np.clip(rng.normal(size=len(parent)), -2, 2) * np.where(willow, 2.0, 1.5)
    along *= np.where(willow, 1., 1.3)
    across = rng.uniform(-1, 1, len(parent))
    # A colony can fork into parallel runs separated by a bare seam of slate.
    across = np.where(willow, across, .55*across + np.where(across > .30, 1.35, -.30))
    x = centres[parent, 0] + along*np.cos(angle) - across*np.sin(angle)
    y = centres[parent, 1] + along*np.sin(angle) + across*np.cos(angle)
    mesh = np.where(willow, 3 + (rng.random(len(x)) < .24), rng.integers(0, 3, len(x)))
    roll = rng.random(count)[parent]
    yaw = rng.uniform(-np.pi, np.pi, len(x))
    scale = rng.uniform(.8, 1.55, len(x))
    # One sweep of pale forks with moss at its margins. Leave spaces for the slate.
    mesh[~willow & (rng.random(len(x)) < .16 + .16*np.abs(across))] = 5
    yaw = np.where(willow, yaw, angle + .22*yaw)
    scale *= np.where(willow, 1., 1.30)
    keep = willow | (rng.random(len(x)) < .85)
    offset = ((x-centres[parent, 0])*np.cos(contour[parent])
              + (y-centres[parent, 1])*np.sin(contour[parent]))
    wide_yaw = contour[parent] + np.where(offset < 0, np.pi, 0.)
    pocket = ((bx*256+by) << 16) + parent
    main = np.column_stack((x, y, mesh, roll, yaw, scale, wide_yaw, pocket, np.abs(offset)))[keep]
    # Small offshoots carry the same habitat roll and pass their own fit checks.
    runners = (~willow) & (rng.random(len(x)) < .39)
    reach = rng.uniform(2.6, 5.2, count)[parent]
    side = rng.uniform(-2.6, 2.6, count)[parent]
    x += reach*np.cos(angle) - side*np.sin(angle)
    y += reach*np.sin(angle) + side*np.cos(angle)
    shoots = np.column_stack((x, y, mesh, roll, yaw, scale*.66))[runners]
    # Independently seeded fragments bridge the ground between mature colonies.
    grid = 44
    fx, fy = np.meshgrid(np.arange(grid), np.arange(grid))
    origin = np.array([bx, by])*BLOCK_M
    points = origin + (np.column_stack((fx.ravel(), fy.ravel())) + rng.random((grid*grid, 2)))*BLOCK_M/grid
    spins = contour_bearings(points, rng.uniform(-np.pi, np.pi, len(points)), heights)
    spins += rng.uniform(-.50, .50, len(points))
    kinds = rng.choice([0, 1, 2, 5], len(points), p=[.28, .21, .35, .16])
    fragments = np.column_stack((points, kinds, rng.random(len(points))*.63,
                                 spins, rng.uniform(.50, 1.15, len(points))))
    ground = np.concatenate((shoots, fragments, sedge_strips(bx, by, heights)))
    return np.concatenate((main, np.pad(ground, ((0, 0), (0, 3)))))


def clear_footprint(east, north, radius, resolution, blocked):
    texels = resolution / BLOCK_M
    left, right = int(np.floor((east-radius)*texels)), int(np.floor((east+radius)*texels))
    bottom, top = int(np.floor((north-radius)*texels)), int(np.floor((north+radius)*texels))
    return not any(blocked(x, y) for y in range(bottom, top+1) for x in range(left, right+1))


def trailing_fits(x, y, z, dx, dy, angle, scale, heights, resolution, blocked):
    if not clear_footprint(x, y, TRAILING_RADIUS_M*scale, resolution, blocked):
        return False
    # On a fold in the hillside, keep the original plant if a low arm would
    # bridge air or bury itself. Probe both flanks of its trailing envelope.
    along = np.array([.6, 1.4, 2.2, 3.2])[:, None]*scale
    across = np.array([-.52, 0., .52])*scale
    ex = along*np.cos(angle) - across*np.sin(angle)
    ny = along*np.sin(angle) + across*np.cos(angle)
    error = heights.sample(x+ex, y+ny) - (z+dx*ex+dy*ny)
    return np.max(np.abs(error)) < .065


def bake_block(bx, by, paint, control, heights, blocked, pockets, willow_only=False):
    n = control.resolution
    word = bx*256 + by
    rows = []
    for y in range(max(by-1, 0), min(by+1, 254)+1):
        for x in range(max(bx-1, 0), min(bx+1, 254)+1):
            near = candidates(x, y, heights)
            owned = (near[:, 0]//BLOCK_M == bx) & (near[:, 1]//BLOCK_M == by)
            rows.append(near[owned])
    owned = np.concatenate(rows)
    # Exposure samples 48 m on either side. Outside the world there is no support.
    supported = np.all((owned[:, :2] >= 48) & (owned[:, :2] < 255*BLOCK_M-48), axis=1)
    if willow_only:
        supported &= np.isin(owned[:, 2], (3, 4))
    east, north, mesh, roll, angle, scale, wide_yaw, pocket, edge = owned[supported].T
    col = ((east % BLOCK_M)*n/BLOCK_M).astype(int)
    row = ((north % BLOCK_M)*n/BLOCK_M).astype(int)
    indices, weights = control.decode(word)
    dominant = np.where(weights[:, :, 0] >= 128, indices[:, :, 1], indices[:, :, 0])[row, col]
    exposure, _, _ = terrain_exposure(heights, east, north)
    willow = (mesh == 3) | (mesh == 4)
    # The colony shares its roll. Local eligibility can break up its perimeter.
    lichen = (.24 + .67*exposure) * np.where(dominant == 0, 1., .66)
    shelter = np.clip(1.0 - 1.45*exposure, 0., 1.)
    shrubs = (.05 + .61*shelter) * np.where(np.isin(dominant, GRASS_TYPES), 1., .70)
    z = heights.sample(east, north)
    dx = heights.sample(east+.5, north) - heights.sample(east-.5, north)
    dy = heights.sample(east, north+.5) - heights.sample(east, north-.5)
    grade = np.hypot(dx, dy)
    habitat = np.where(willow, shrubs, lichen)
    sedge = (mesh == SEDGE) | (mesh == COTTONGRASS)
    habitat[sedge] = hollow_strength(heights, east[sedge], north[sedge], z[sedge], grade[sedge])
    keep = (roll < paint[row, col]/255 * habitat) & (grade < np.where(willow, .55, .8))
    groups = defaultdict(list)
    for k in np.flatnonzero(keep):
        # A larger thicket must clear the exclusions across its whole spread.
        radius = scale[k] * (1.22 if mesh[k] == 4 else (.55 if willow[k] else .71))
        if not clear_footprint(east[k], north[k], radius, n, blocked):
            continue
        kind = int(mesh[k])
        row = [round(float(v), 4) for v in (east[k], north[k], z[k], dx[k], dy[k], angle[k], scale[k])]
        groups[kind].append(row)
        if willow[k]:
            pid = int(pocket[k])
            best = pockets.setdefault(pid, None)
            rank = (kind == 4, edge[k], east[k], north[k])
            if (best is None or rank > best[0]) and trailing_fits(
                    east[k], north[k], z[k], dx[k], dy[k], wide_yaw[k], scale[k], heights, n, blocked):
                pockets[pid] = (rank, tuple(row[:2]), round(float(wide_yaw[k]), 4))
    return groups


def place_trailing(blocks, pockets):
    # Draw from complete, occupied source pockets. A chosen pocket gets one
    # outward-facing shrub; a pocket with no clear site retains its original art.
    by_home = defaultdict(list)
    for pid in pockets:
        by_home[pid >> 16].append(pid)
    swaps = {}
    for home, ids in by_home.items():
        rng = np.random.default_rng([0x73A1, home])
        want = int(len(ids)*.2 + rng.random())
        fits = sorted(pid for pid in ids if pockets[pid] is not None)
        for pid in rng.permutation(fits)[:want]:
            _, site, yaw = pockets[pid]
            swaps[site] = yaw
    for groups in blocks.values():
        for kind in (3, 4):
            original = []
            for row in groups.get(kind, ()):
                yaw = swaps.get(tuple(row[:2]))
                if yaw is None:
                    original.append(row)
                else:
                    row[5] = yaw
                    groups.setdefault(TRAILING_WILLOW, []).append(row)
            if original:
                groups[kind] = original
            else:
                groups.pop(kind, None)


def bake_cover(assets, first, last):
    world_path = assets / "terrain_world.bin"
    control_path = assets / "terrain_control.bin"
    control = TerrainControl(control_path)
    heights = Elevations(world_path)
    banks_control = read_terrain_control(control_path)
    x0, y0 = divmod(first, 256)
    x1, y1 = divmod(last, 256)
    if not (0 <= x0 <= x1 <= 254 and 0 <= y0 <= y1 <= 254):
        raise ValueError("Expected southwest and northeast landblock words")
    # A site can spill one block from its source; its siblings can spill the
    # other way. Complete both rings before choosing variants at a preview edge.
    west, east = max(x0-2, 0), min(x1+2, 254)
    south, north = max(y0-2, 0), min(y1+2, 254)
    atlas = bake_area(TerrainWorld(world_path), control, west*256+south, east*256+north)
    words = tuple(x*256+y for x in range(max(west-1, 0), min(east+1, 254)+1)
                  for y in range(max(south-1, 0), min(north+1, 254)+1))
    n = control.resolution
    footprints = scenery.read(assets / scenery.ARTIFACT_NAME, required_targets=words).fine_masks[n]

    @lru_cache(maxsize=16)
    def roads(word):
        return control.decode(word)[1][:, :, 1]

    @lru_cache(maxsize=32768)
    def blocked(x, y):
        bx, col = divmod(int(x), n)
        by, row = divmod(int(y), n)
        word = bx*256 + by
        bits = footprints.get(word)
        return (bits is None or (bits >> (row*n+col)) & 1 or roads(word)[row, col]
                or _coverage_water_bank_masked(banks_control, word, col, row))

    blocks, pockets = {}, {}
    for bx in range(west, east+1):
        for by in range(south, north+1):
            col, row = (bx-west)*n, (by-south)*n
            tile = atlas[row:row+n, col:col+n]
            if tile.any() and bx*256+by in footprints:
                wanted = x0 <= bx <= x1 and y0 <= by <= y1
                groups = bake_block(bx, by, tile, control, heights, blocked, pockets, willow_only=not wanted)
                if groups and wanted:
                    blocks[f"{bx:02X}{by:02X}"] = groups
    place_trailing(blocks, pockets)
    return blocks, atlas[(y0-south)*n:(y1-south+1)*n, (x0-west)*n:(x1-west+1)*n]


_COVER_WORKER = {}


def _linear_to_srgb_u8(tile):
    linear = tile.astype(np.float32) / 255
    srgb = np.where(linear <= .0031308, linear * 12.92, 1.055 * linear ** (1 / 2.4) - .055)
    return np.rint(srgb * 255).astype(np.uint8)


def _tile_for_block(bx, by, weights, grass, control):
    i, j = by * 8, bx * 8
    w_slice = weights[i : i + 9, j : j + 9]
    g_slice = grass[i : i + 9, j : j + 9]
    if not (w_slice.any() or g_slice.any()):
        return None
    return paint_tile(w_slice, g_slice, *control.decode((bx << 8) | by))


def _padded_tile_png(bx, by, tile, weights, grass, control):
    n = tile.shape[0]
    center = _linear_to_srgb_u8(tile)
    padded = np.pad(center, 1, mode="edge")

    def in_bounds_srgb(nx, ny):
        nt = _tile_for_block(nx, ny, weights, grass, control)
        return _linear_to_srgb_u8(nt) if nt is not None else None

    for dy, dst_y, src_y in ((-1, 0, n - 1), (1, n + 1, 0)):
        ny = by + dy
        if 0 <= ny <= 254:
            nt = in_bounds_srgb(bx, ny)
            padded[dst_y, 1 : n + 1] = nt[src_y, :] if nt is not None else 0
    for dx, dst_x, src_x in ((-1, 0, n - 1), (1, n + 1, 0)):
        nx = bx + dx
        if 0 <= nx <= 254:
            nt = in_bounds_srgb(nx, by)
            padded[1 : n + 1, dst_x] = nt[:, src_x] if nt is not None else 0
    for dy, dst_y, src_y in ((-1, 0, n - 1), (1, n + 1, 0)):
        for dx, dst_x, src_x in ((-1, 0, n - 1), (1, n + 1, 0)):
            nx, ny = bx + dx, by + dy
            if 0 <= nx <= 254 and 0 <= ny <= 254:
                nt = in_bounds_srgb(nx, ny)
                padded[dst_y, dst_x] = nt[src_y, src_x] if nt is not None else 0
            elif 0 <= ny <= 254:
                padded[dst_y, dst_x] = padded[dst_y, 1 if dx < 0 else n]
            elif 0 <= nx <= 254:
                padded[dst_y, dst_x] = padded[1 if dy < 0 else n, dst_x]
    png = io.BytesIO()
    Image.fromarray(padded).convert("RGB").save(png, format="PNG")
    return png.getvalue()


def _init_cover_worker(assets, weights, grass, footprints):
    for var in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMEXPR_NUM_THREADS"):
        os.environ.setdefault(var, "1")
    world_path = assets / "terrain_world.bin"
    control_path = assets / "terrain_control.bin"
    control = TerrainControl(control_path)
    heights = Elevations(world_path)
    banks_control = read_terrain_control(control_path)
    n = control.resolution

    @lru_cache(maxsize=16)
    def roads(word):
        return control.decode(word)[1][:, :, 1]

    @lru_cache(maxsize=32768)
    def blocked(x, y):
        bx, col = divmod(int(x), n)
        by, row = divmod(int(y), n)
        word = bx * 256 + by
        bits = footprints.get(word)
        return (bits is None or (bits >> (row * n + col)) & 1 or roads(word)[row, col]
                or _coverage_water_bank_masked(banks_control, word, col, row))

    _COVER_WORKER.update(
        weights=weights,
        grass=grass,
        control=control,
        heights=heights,
        blocked=blocked,
        footprints=footprints,
    )


def _bake_cover_word(word):
    bx, by = divmod(word, 256)
    weights = _COVER_WORKER["weights"]
    grass = _COVER_WORKER["grass"]
    control = _COVER_WORKER["control"]
    tile = _tile_for_block(bx, by, weights, grass, control)
    if tile is None or not tile.any():
        return None
    pockets = {}
    groups = {}
    if word in _COVER_WORKER["footprints"]:
        groups = dict(
            bake_block(
                bx,
                by,
                tile,
                control,
                _COVER_WORKER["heights"],
                _COVER_WORKER["blocked"],
                pockets,
                willow_only=False,
            )
        )
    png_bytes = _padded_tile_png(bx, by, tile, weights, grass, control)
    return word, groups, pockets, png_bytes


def bake_world_cover(assets, paint_words, weights, grass, workers=None):
    """Bake ground cover and seam-padded sRGB paint tiles for discovered tundra landblocks."""
    paint_words = sorted(paint_words)
    if not paint_words:
        return {}, {}
    control = TerrainControl(assets / "terrain_control.bin")
    n = control.resolution
    footprint_words = sorted(
        {
            ((bx + dx) << 8) | (by + dy)
            for word in paint_words
            for bx, by in (divmod(word, 256),)
            for dx in (-1, 0, 1)
            for dy in (-1, 0, 1)
            if 0 <= bx + dx <= 254 and 0 <= by + dy <= 254
        }
    )
    footprints = scenery.read(assets / scenery.ARTIFACT_NAME, required_targets=tuple(footprint_words)).fine_masks[n]
    max_workers = workers if workers is not None else min(os.cpu_count() or 1, 12)
    results = []
    if max_workers > 1 and len(paint_words) > 4:
        for var in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMEXPR_NUM_THREADS"):
            os.environ.setdefault(var, "1")
        with ProcessPoolExecutor(
            max_workers=max_workers,
            initializer=_init_cover_worker,
            initargs=(assets, weights, grass, footprints),
        ) as pool:
            for item in pool.map(_bake_cover_word, paint_words, chunksize=8):
                if item is not None:
                    results.append(item)
    else:
        _init_cover_worker(assets, weights, grass, footprints)
        for word in paint_words:
            item = _bake_cover_word(word)
            if item is not None:
                results.append(item)
        _COVER_WORKER.clear()

    blocks = {}
    pockets = {}
    pngs = {}
    for word, groups, block_pockets, png_bytes in results:
        pngs[word] = png_bytes
        if groups:
            blocks[f"{word:04X}"] = groups
        for pid, entry in block_pockets.items():
            best = pockets.setdefault(pid, None)
            if entry is not None and (best is None or entry[0] > best[0]):
                pockets[pid] = entry
    place_trailing(blocks, pockets)
    return blocks, pngs


def write_preview(assets, first, last, output):
    if output.suffix.lower() != ".json":
        raise ValueError("The ground cover preview output must be JSON")
    blocks, _ = bake_cover(assets, first, last)
    counts = Counter()
    for groups in blocks.values():
        counts.update({mesh: len(rows) for mesh, rows in groups.items()})
    output.parent.mkdir(parents=True, exist_ok=True)
    write_json_atomic(output, dict(bounds=[first, last], blocks=blocks), allow_nan=False)
    print(f"{len(blocks)} populated blocks, {sum(counts[i] for i in range(3))} lichen, "
          f"{counts[5]} moss, {counts[3]+counts[4]+counts[TRAILING_WILLOW]} willow; "
          f"{counts[TRAILING_WILLOW]} trailing, {counts[SEDGE]} sedge, {counts[COTTONGRASS]} flowering")
