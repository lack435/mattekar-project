"""Conservative per-texel admission for the offline town wear producer."""

import math

from tools.biome import town_paths as paths
from tools.biome.town_wear_v2 import SIDE, TEXEL_CM, PIXELS


def clip_square(polygon, x, y, side=TEXEL_CM):
    """Clip a triangle against a texel square; coordinates are centimetres."""
    for axis, bound, sign in ((0, x, 1), (0, x + side, -1), (1, y, 1), (1, y + side, -1)):
        if not polygon:
            break
        output = []
        previous = polygon[-1]
        prev_d = (previous[axis] - bound) * sign
        for point in polygon:
            distance = (point[axis] - bound) * sign
            if (distance >= 0) != (prev_d >= 0):
                t = prev_d / (prev_d - distance)
                output.append(tuple(previous[k] + t * (point[k] - previous[k]) for k in (0, 1)))
            if distance >= 0:
                output.append(point)
            previous, prev_d = point, distance
        polygon = output
    return polygon


def area(polygon):
    return abs(sum(a[0] * b[1] - a[1] * b[0] for a, b in zip(
        polygon, polygon[1:] + polygon[:1]))) / 2


def intersects_square(triangle, x, y):
    """Separating-axis test including boundary contact (needed for steep faces)."""
    square = ((x, y), (x + TEXEL_CM, y), (x + TEXEL_CM, y + TEXEL_CM), (x, y + TEXEL_CM))
    axes = [(1, 0), (0, 1)] + [(b[1] - a[1], a[0] - b[0])
                             for a, b in zip(triangle, triangle[1:] + triangle[:1])]
    for nx, ny in axes:
        a = [px * nx + py * ny for px, py in triangle]
        b = [px * nx + py * ny for px, py in square]
        if max(a) < min(b) or max(b) < min(a):
            return False
    return True


def _bounds(triangle):
    xs, ys = zip(*triangle)
    return (max(0, math.ceil(min(xs) / TEXEL_CM) - 1),
            min(SIDE - 1, math.floor(max(xs) / TEXEL_CM)),
            max(0, math.ceil(min(ys) / TEXEL_CM) - 1),
            min(SIDE - 1, math.floor(max(ys) / TEXEL_CM)))


def floor_coverage(triangles):
    """Entire square must be covered by ACTX's non-overlapping clipped triangulation."""
    covered = [0.0] * PIXELS
    for row in triangles:
        triangle = [(row[k] * 100, row[k + 1] * 100) for k in (0, 2, 4)]
        if any(not math.isfinite(v) for point in triangle for v in point):
            raise ValueError('non-finite ACTX triangle')
        lx, hx, ly, hy = _bounds(triangle)
        for ty in range(ly, hy + 1):
            for tx in range(lx, hx + 1):
                covered[ty * SIDE + tx] += area(clip_square(triangle, tx * TEXEL_CM, ty * TEXEL_CM))
    return bytearray(abs(value - TEXEL_CM**2) <= 1e-6 for value in covered)


def steep_mask(block):
    from tools.biome.production_geometry_v1 import _terrain_split
    result = bytearray(PIXELS)
    for cy in range(8):
        for cx in range(8):
            a, b = (cx * 2400, cy * 2400), ((cx + 1) * 2400, cy * 2400)
            c, d = (cx * 2400, (cy + 1) * 2400), ((cx + 1) * 2400, (cy + 1) * 2400)
            h00, h10 = block.heights_cm[cx * 9 + cy], block.heights_cm[(cx + 1) * 9 + cy]
            h01, h11 = block.heights_cm[cx * 9 + cy + 1], block.heights_cm[(cx + 1) * 9 + cy + 1]
            if _terrain_split(block.word, cx, cy):
                faces = (([a, b, c], h10 - h00, h01 - h00), ([b, d, c], h11 - h01, h11 - h10))
            else:
                faces = (([a, b, d], h10 - h00, h11 - h10), ([a, d, c], h11 - h01, h01 - h00))
            for triangle, gx, gy in faces:
                if math.hypot(gx, gy) <= 2400 * paths.MAX_SLOPE:
                    continue
                lx, hx, ly, hy = _bounds(triangle)
                for ty in range(ly, hy + 1):
                    for tx in range(lx, hx + 1):
                        if intersects_square(triangle, tx * TEXEL_CM, ty * TEXEL_CM):
                            result[ty * SIDE + tx] = 1
    return result


def erode(mask, radius=2, gutter=True):
    """Keep filter support wholly inside admission. With `gutter` the block edge is a zero
    border; without it the block continues past its edge as its edge texels, so wear may run
    across the edge (a trail into the next block, whose clamp-sampled texture meets it)."""
    result = bytearray(PIXELS)
    low, high = (radius, SIDE - radius) if gutter else (0, SIDE)
    # Separable box minimum makes this independent of a large per-pixel cross product.
    horizontal = bytearray(PIXELS)
    for y in range(SIDE):
        for x in range(low, high):
            row = y * SIDE
            horizontal[row + x] = all(mask[row + max(0, x - radius):row + min(SIDE, x + radius + 1)])
    for y in range(low, high):
        for x in range(low, high):
            result[y * SIDE + x] = all(horizontal[yy * SIDE + x]
                                      for yy in range(max(0, y - radius), min(SIDE, y + radius + 1)))
    return result


def admission_masks(block, control, fine_mask, cut_triangles, coarse_bits, *, road_threshold_q8):
    """Return physical clearance for routing and final wear admission, including roads.

    Both include the consumer's filter support. Roads remain traversable for routing; floors
    and static footprints only steer routing, the rest is shared so a path can avoid ground
    its wear cannot occupy.
    """
    from tools.biome import production_v1 as p
    from tools.biome.holtburg_grass_study import road_coverage
    from tools.biome.contracts_v1 import MaskClass
    if len(coarse_bits) != 64 or fine_mask < 0 or fine_mask.bit_length() > 128**2:
        raise ValueError('invalid exclusion masks')
    # Semantic clearances are gameplay destinations, not physical surfaces.
    # Like town planting, refine them only with the complete fine evidence below.
    refinable = ((1 << int(MaskClass.ROAD)) | (1 << int(MaskClass.STATIC))
                 | (1 << int(MaskClass.SEMANTIC)))
    terrain = floor_coverage(cut_triangles) if cut_triangles is not None else bytearray([1]) * PIXELS
    mask = bytearray([1]) * PIXELS
    steep = steep_mask(block)
    water = {}
    for ty in range(-1, 129):
        for tx in range(-1, 129):
            water[tx, ty] = (p._temperate_terrain_type_coverage(
                p._temperate_control_sample(control, block.word, tx, ty), 0x10) >= paths.WATER_COVERAGE
                or p._coverage_water_bank_masked(control, block.word, tx, ty))
    dry = [False] * 128**2
    for ty in range(128):
        for tx in range(128):
            dry[ty * 128 + tx] = not any(water[tx + dx, ty + dy] for dx in (-1, 0, 1)
                                         for dy in (-1, 0, 1))
    # Routing keeps clear of building floors and static footprints, but the wear may run under
    # them: the terrain is cut away under a floor and a static covers its own ground, while a
    # 1.5 m footprint cell reaches past a wall onto visible ground. Excluding them left a grass
    # strip at every door and closed a gateway's 3-4 m opening (Shoushi's courtyard gates).
    # Steep ground and water keep the full erosion.
    covered = bytearray(PIXELS)
    for ty in range(SIDE):
        for tx in range(SIDE):
            index = ty * SIDE + tx
            node = (ty // 2) * 128 + tx // 2
            coarse = (ty // 32) * 8 + tx // 32
            covered[index] = not terrain[index] or (fine_mask >> node) & 1
            mask[index] = bool(not steep[index] and dry[node]
                               and not (coarse_bits[coarse] & ~refinable))
    # No block-edge gutter: a town is routed across its block edges (town_wear RING).
    clearance = erode(bytearray(m and not c for m, c in zip(mask, covered)), gutter=False)
    # The four-tap road field is bilinear within each 75 cm square; corner maxima are exact.
    road = [[road_coverage(control, x * TEXEL_CM, y * TEXEL_CM, block.word)
             for x in range(SIDE + 1)] for y in range(SIDE + 1)]
    # The road body stays out of the wear, but the wear is not eroded away from it either, so a
    # trail meets the road's shoulder instead of turning back to grass 1.5 m short of it.
    off_road = bytearray(PIXELS)
    for ty in range(SIDE):
        for tx in range(SIDE):
            off_road[ty * SIDE + tx] = max(road[ty][tx], road[ty][tx + 1], road[ty + 1][tx],
                                           road[ty + 1][tx + 1]) < road_threshold_q8 / 255
    return clearance, bytearray(m and r for m, r in zip(erode(mask, gutter=False), off_road))
