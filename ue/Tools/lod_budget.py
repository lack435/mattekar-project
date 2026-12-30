"""The LOD swap rule: pure maths and surface measurement, no engine dependency.

A swap may move a typical surface point by at most a pixel budget at 4K (BUDGET_PX,
2 px, is the working value from the dungeon pass, #3931). A shared screen fraction
cannot promise that: it swaps a small piece far sooner than a large one, and resolution
plays no part in it. So each mesh's swap distances come from how far its own levels
actually differ, and thresholds are derived from those distances and its radius.

Each class of art chooses its own floors (the nearest distance a level may leave at);
the dungeon registry is dungeon_lod_budget.py. The editor runs this module too, so it
stays plain Python.
"""
from bisect import bisect_left
import math
import random

CAMERA_FOV_DEGREES = 105.0  # the default of ac.CameraFOV (AcCameraDomain.cpp)
REFERENCE_WIDTH_PX = 3840
REFERENCE_ASPECT = 16 / 9
BUDGET_PX = 2.0
SAMPLES = 1500
FIT_SAMPLES = 6000  # small relief sits right at the percentile, where fewer points miss it
PERCENTILE = .95
MINIMUM_STEP = 1.25  # each swap sits at least this much farther out than the last


def focal_px():
    return REFERENCE_WIDTH_PX / 2 / math.tan(math.radians(CAMERA_FOV_DEGREES) / 2)


def screen_multiple():
    """The engine's ComputeBoundsScreenSize multiple for the reference camera."""
    horizontal = 1 / math.tan(math.radians(CAMERA_FOV_DEGREES) / 2)
    return max(.5 * horizontal, .5 * horizontal * REFERENCE_ASPECT)


def distance_for_move(move_cm, budget_px=BUDGET_PX):
    """How far away a surface move of this size falls within the pixel budget."""
    return move_cm * focal_px() / budget_px


def move_px(move_cm, distance_cm):
    return move_cm / max(distance_cm, 1.0) * focal_px()


def swap_distances(moves_cm, floors, budget_px=BUDGET_PX):
    """Swap distance per level after LOD0, given the surface move at each swap."""
    distances = []
    for level, move in enumerate(moves_cm):
        floor = floors[min(level, len(floors) - 1)] if floors else 0.0
        distance = max(distance_for_move(move, budget_px), floor)
        if distances:
            distance = max(distance, distances[-1] * MINIMUM_STEP)
        distances.append(distance)
    return distances


def screen_sizes(radius_cm, distances_cm):
    """The engine thresholds, LOD0 first, that swap this mesh at those distances.

    radius_cm is the asset's bounds sphere, bounds extension included: a plain component swaps by
    it, and the plugin matches every instanced component it creates to it (AcInstancedLod, #4285).
    """
    sizes = [2 * screen_multiple() * radius_cm / distance for distance in distances_cm]
    # LOD0's value only has to stay above LOD1's; a very large mesh can exceed 1.
    return [max(1.0, sizes[0] * 1.01) if sizes else 1.0] + sizes


def distance_for_size(radius_cm, size):
    return 2 * screen_multiple() * radius_cm / size


def fitted_screen_sizes(levels, radius_cm, sizes, budget_px=BUDGET_PX):
    """A mesh's screen sizes with each swap moved out to the budget, never nearer than it is now.

    levels are its triangles per level (surface_move's shape), sizes its current thresholds, LOD0 first.
    """
    moves = [surface_move(fine, coarse, FIT_SAMPLES) for fine, coarse in zip(levels, levels[1:])]
    now = [distance_for_size(radius_cm, size) for size in sizes[1:]]
    if all(distance_for_move(move, budget_px) <= distance for move, distance in zip(moves, now)):
        return list(sizes)
    return screen_sizes(radius_cm, swap_distances(moves, now, budget_px))


def _subtract(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _squared_distance_to_triangle(p, a, b, c):
    """Ericson's closest point on a triangle, as a squared distance."""
    ab, ac, ap = _subtract(b, a), _subtract(c, a), _subtract(p, a)
    d1, d2 = _dot(ab, ap), _dot(ac, ap)
    if d1 <= 0 and d2 <= 0:
        return _dot(ap, ap)
    bp = _subtract(p, b)
    d3, d4 = _dot(ab, bp), _dot(ac, bp)
    if d3 >= 0 and d4 <= d3:
        return _dot(bp, bp)
    vc = d1 * d4 - d3 * d2
    if vc <= 0 and d1 >= 0 and d3 <= 0:
        f = d1 / (d1 - d3) if d1 != d3 else 0
        q = _subtract(ap, (ab[0] * f, ab[1] * f, ab[2] * f))
        return _dot(q, q)
    cp = _subtract(p, c)
    d5, d6 = _dot(ab, cp), _dot(ac, cp)
    if d6 >= 0 and d5 <= d6:
        return _dot(cp, cp)
    vb = d5 * d2 - d1 * d6
    if vb <= 0 and d2 >= 0 and d6 <= 0:
        f = d2 / (d2 - d6) if d2 != d6 else 0
        q = _subtract(ap, (ac[0] * f, ac[1] * f, ac[2] * f))
        return _dot(q, q)
    va = d3 * d6 - d5 * d4
    if va <= 0 and d4 - d3 >= 0 and d5 - d6 >= 0:
        denominator = (d4 - d3) + (d5 - d6)
        f = (d4 - d3) / denominator if denominator else 0
        q = _subtract(bp, ((c[0] - b[0]) * f, (c[1] - b[1]) * f, (c[2] - b[2]) * f))
        return _dot(q, q)
    normal = _cross(ab, ac)
    squared = _dot(normal, normal)
    if not squared:
        return _dot(ap, ap)
    height = _dot(ap, normal)
    return height * height / squared


class _Surface:
    """Triangles in a uniform grid, for nearest-surface queries.

    The search is exact: it prunes only triangles that provably cannot be nearer than the
    best one found, so its answers match testing every triangle (#4303: the wide Olthoi
    room export spent most of its time here).
    """

    def __init__(self, triangles):
        self.triangles = triangles
        # Each triangle's bounds: the nearest it can possibly be to a point.
        self.boxes = [(min(a[0], b[0], c[0]), min(a[1], b[1], c[1]), min(a[2], b[2], c[2]),
                       max(a[0], b[0], c[0]), max(a[1], b[1], c[1]), max(a[2], b[2], c[2]))
                      for a, b, c in triangles]
        points = [p for triangle in triangles for p in triangle]
        self.low = [min(p[k] for p in points) for k in range(3)]
        high = [max(p[k] for p in points) for k in range(3)]
        extent = max(high[k] - self.low[k] for k in range(3)) or 1.0
        # Rounding in a squared distance grows with the coordinates' scale. Pruning keeps a
        # triangle unless its bound beats the best by this much more, so rounding never drops
        # a triangle that tests nearer: a little extra work, never a different answer.
        self.rounding = 1e-12 * (extent + max(abs(p[k]) for p in points for k in range(3))) ** 2
        self.cell = max(extent / max(2.0, len(triangles) ** (1 / 3)), extent / 128, 1e-3)
        self.size = [int((high[k] - self.low[k]) / self.cell) + 1 for k in range(3)]
        self.cells = {}
        for index, triangle in enumerate(triangles):
            begin = [self._index(min(p[k] for p in triangle), k) for k in range(3)]
            end = [self._index(max(p[k] for p in triangle), k) for k in range(3)]
            for x in range(begin[0], end[0] + 1):
                for y in range(begin[1], end[1] + 1):
                    for z in range(begin[2], end[2] + 1):
                        self.cells.setdefault((x, y, z), []).append(index)

    def _index(self, value, axis):
        return max(0, min(self.size[axis] - 1, int((value - self.low[axis]) / self.cell)))

    def _reach(self, point, centre, shell):
        """How far the point is from leaving the block of cells within shell - 1 of its own.

        A triangle not met in those cells lies wholly outside the block, so at least this far
        away. A block face on the grid's edge has no cells beyond it and bounds nothing.
        """
        reach = math.inf
        for k in range(3):
            first, last = centre[k] - (shell - 1), centre[k] + (shell - 1)
            if first > 0:
                reach = min(reach, point[k] - (self.low[k] + first * self.cell))
            if last < self.size[k] - 1:
                reach = min(reach, self.low[k] + (last + 1) * self.cell - point[k])
        return reach

    def distance(self, point):
        px, py, pz = point
        centre = [self._index(point[k], k) for k in range(3)]
        cx, cy, cz = centre
        limit = max(self.size)
        best = math.inf
        # The point's own scale adds to the rounding (a sample can lie well outside the grid).
        rounding = self.rounding + 1e-12 * max(abs(px), abs(py), abs(pz)) ** 2
        slack = math.inf
        seen = set()
        cells, boxes, triangles = self.cells, self.boxes, self.triangles
        for shell in range(limit + 1):
            # A triangle in a farther shell is at least this far from the point's cell.
            if shell > 1 and best <= ((shell - 1) * self.cell) ** 2:
                break
            if shell:
                # A point outside the grid has no positive reach; the bound above holds it.
                reach = self._reach(point, centre, shell)
                if reach > 0 and best + slack <= reach * reach:
                    break
            # Only the shell's outer layer: its inside was searched by the smaller shells.
            for x in range(cx - shell, cx + shell + 1):
                x_face = x in (cx - shell, cx + shell)
                for y in range(cy - shell, cy + shell + 1):
                    if x_face or y in (cy - shell, cy + shell):
                        depths = range(cz - shell, cz + shell + 1)
                    else:
                        depths = (cz - shell, cz + shell) if shell else (cz,)
                    for z in depths:
                        for index in cells.get((x, y, z), ()):
                            if index in seen:
                                continue
                            seen.add(index)
                            x0, y0, z0, x1, y1, z1 = boxes[index]
                            dx = x0 - px if px < x0 else px - x1 if px > x1 else 0.0
                            dy = y0 - py if py < y0 else py - y1 if py > y1 else 0.0
                            dz = z0 - pz if pz < z0 else pz - z1 if pz > z1 else 0.0
                            if dx * dx + dy * dy + dz * dz > best + slack:
                                continue
                            squared = _squared_distance_to_triangle(point, *triangles[index])
                            if squared < best:
                                best = squared
                                slack = 1e-12 * best + rounding
        return math.sqrt(best)


def _sample(triangles, count, rng):
    """Area-weighted points on a surface, so a dense region does not outvote a broad one."""
    running = []
    total = 0.0
    for a, b, c in triangles:
        normal = _cross(_subtract(b, a), _subtract(c, a))
        total += math.sqrt(_dot(normal, normal)) * .5
        running.append(total)
    if not total:
        return []
    points = []
    for _ in range(count):
        a, b, c = triangles[min(bisect_left(running, rng.random() * total), len(triangles) - 1)]
        u, v = rng.random(), rng.random()
        if u + v > 1:
            u, v = 1 - u, 1 - v
        points.append(tuple(a[k] + (b[k] - a[k]) * u + (c[k] - a[k]) * v for k in range(3)))
    return points


def surface_distances(fine, coarse, samples=SAMPLES, seed=3931):
    """Each sampled point's distance to the other surface: (from fine to coarse, from coarse to fine).

    Each level is a list of triangles, each three (x, y, z) points in centimetres.
    An empty level would make the mesh vanish at the swap, so it is an error.
    """
    if not fine or not coarse:
        raise ValueError('A LOD level has no triangles')
    rng = random.Random(seed)
    coarse_surface = _Surface(coarse)
    forward = [coarse_surface.distance(p) for p in _sample(fine, samples, rng)]
    fine_surface = _Surface(fine)
    return forward, [fine_surface.distance(p) for p in _sample(coarse, samples, rng)]


def typical_move(distances):
    """The p95 distance of surface_distances' two lists, the larger one."""
    return max(_percentile(one_way) for one_way in distances)


def strayed_shares(distances, limit_cm):
    """(share of the fine surface the coarse one lost, share of the coarse one the fine one never had)."""
    return tuple(sum(distance > limit_cm for distance in one_way) / max(1, len(one_way)) for one_way in distances)


def surface_move(fine, coarse, samples=SAMPLES, seed=3931):
    """The typical (p95) distance between two levels' surfaces, measured both ways."""
    return typical_move(surface_distances(fine, coarse, samples, seed))


def _percentile(values):
    if not values:
        return 0.0
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(len(ordered) * PERCENTILE))]
