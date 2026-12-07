"""Route Northern Direlands catchments on retail elevations before cutting bake tiles.

World coordinates are AC metres, east and north. A tile has no independent
outlet, random seed, or border fade. All consumers sample the same polylines.
"""
import heapq
import math

import numpy as np

from tools.biome.canyon_region import region
from tools.map.p0_spike import TerrainWorld
from tools.terrain_conformance.terrain_model import ac_split_dir


class Elevations:
    def __init__(self, path):
        world = TerrainWorld(path)
        self.step = world.cell_size
        self.grid = np.full((2041, 2041), np.nan, np.float32)
        for word in world.offsets:
            x, y = (word >> 8) * 8, (word & 255) * 8
            heights, _ = world.record(word)
            self.grid[y:y + 9, x:x + 9] = world.height_table[heights]

    def sample(self, east, north):
        """Interpolate the actual two retail triangles, including their diagonal."""
        u, v = east / self.step, north / self.step
        x, y = np.floor(u).astype(np.int64), np.floor(v).astype(np.int64)
        a, b = u - x, v - y
        ll, lr = self.grid[y, x], self.grid[y, x + 1]
        tl, tr = self.grid[y + 1, x], self.grid[y + 1, x + 1]
        # ac_split_dir also accepts arrays of global cell coordinates.
        split = ac_split_dir(0, 0, x, y)
        bend = np.where(split, np.maximum(a + b - 1., 0.), np.minimum(a, b))
        return ll + a * (lr - ll) + b * (tl - ll) + bend * (ll + tr - tl - lr)


NEIGHBORS = [(dy, dx, math.hypot(dy, dx)) for dy in (-1, 0, 1)
             for dx in (-1, 0, 1) if dx or dy]


def flow_network(z, step, origin, minimum_area=54000.):
    """Return continuous channels split at confluences, expressed in world metres."""
    h, w = z.shape
    if not np.isfinite(z).all():
        raise ValueError("Missing retail height inside drainage solve")
    # Priority flood assigns a spill outlet to closed depressions and a
    # consistent, sub-millimetre gradient to retail flats.
    filled = z.astype(float)
    seen = np.zeros(z.shape, bool)
    seen[[0, -1], :] = True
    seen[:, [0, -1]] = True
    queue = [(filled[j, i], j, i) for j, i in zip(*np.nonzero(seen))]
    heapq.heapify(queue)
    while queue:
        level, j, i = heapq.heappop(queue)
        for dy, dx, length in NEIGHBORS:
            y, x = j + dy, i + dx
            if 0 <= y < h and 0 <= x < w and not seen[y, x]:
                seen[y, x] = True
                high = max(filled[y, x], level + length * .0001)
                filled[y, x] = high
                heapq.heappush(queue, (high, y, x))
    core = filled[1:-1, 1:-1]
    slopes = [(core - filled[1+dy:h-1+dy, 1+dx:w-1+dx]) / length
              for dy, dx, length in NEIGHBORS]
    shifts = np.array([dy * w + dx for dy, dx, _ in NEIGHBORS])
    receiver = np.full(z.shape, -1, dtype=np.int32)
    receiver[1:-1, 1:-1] = (np.arange(z.size).reshape(z.shape)[1:-1, 1:-1]
                             + shifts[np.argmax(slopes, axis=0)])
    receiver = receiver.ravel()
    area = np.full(z.size, step * step, float)
    downhill_order = np.argsort(filled, axis=None)[::-1]
    for i in downhill_order:
        if receiver[i] >= 0:
            area[receiver[i]] += area[i]
    active = (area >= minimum_area) & (receiver >= 0)
    # Only initiate a wash in terrain with measurable relief. Continue the
    # channel across flats if it was fed by a real upstream valley.
    zpad = np.pad(z, 3, mode='edge')
    relief = np.maximum.reduce([zpad[3+dy:3+dy+h, 3+dx:3+dx+w] - z
                                for dy, dx in ((3,0),(-3,0),(0,3),(0,-3))])
    fed = (relief.ravel() > 2.) & active
    for i in downhill_order:
        if fed[i] and active[i]:
            fed[receiver[i]] = True
    active &= fed
    children = np.bincount(receiver[active], minlength=z.size)
    routes = []
    for start in np.flatnonzero(active & (children != 1)):
        path = [start]
        while True:
            target = receiver[path[-1]]
            path.append(target)
            if not active[target] or children[target] != 1:
                break
        y, x = np.divmod(path, w)
        points = np.column_stack((origin[0] + x * step, origin[1] + y * step,
                                  np.clip(3.8 + 2.8 * np.log10(area[path] / minimum_area), 3., 9.)))
        # Corner cutting preserves shared endpoints and the radius at junctions.
        for _ in range(2):
            inner = np.stack((.75*points[:-1]+.25*points[1:],
                              .25*points[:-1]+.75*points[1:]), axis=1)
            points = np.vstack((points[0], inner.reshape(-1, 3), points[-1]))
        routes.append(points)
    return routes


def regional_routes(elevations):
    vertices, _ = region()
    # Solve beyond the art boundary so border feathers do not become outlets.
    step = elevations.step
    lo = np.maximum(0, np.floor(vertices.min(axis=0) / step).astype(int) - 96)
    hi = np.minimum(np.array(elevations.grid.shape[::-1])-1,
                    np.ceil(vertices.max(axis=0) / step).astype(int) + 96)
    z = elevations.grid[lo[1]:hi[1]+1, lo[0]:hi[0]+1]
    return flow_network(z, step, lo * step)
