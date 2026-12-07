"""Select native four-connected marshes and their adjoining freshwater banks."""

from collections import defaultdict
from functools import lru_cache
import math

import numpy as np

from tools.biome.wetland_fields import smooth


class MarshRegion:
    def __init__(self, world, seed=None, grass_windows=()):
        self.world = world
        self.height = world.height
        self.weights = world.weights
        self.grass_windows = tuple((tuple(center), float(span)) for center, span in grass_windows)

        if seed is None:
            owned_grid, native_grid = self._discover_world(world)
            ys, xs = np.nonzero(owned_grid)
            if len(xs) == 0:
                raise ValueError("No native marsh vertices were found in terrain_world.bin")
            self.west, self.south = int(xs.min()) - 4, int(ys.min()) - 4
            east, north = int(xs.max()) + 4, int(ys.max()) + 4
            shape = (north - self.south + 1, east - self.west + 1)
            self.owned = np.zeros(shape, dtype=bool)
            self.native = np.zeros(shape, dtype=bool)
            x0, x1 = max(0, self.west), min(2040, east + 1)
            y0, y1 = max(0, self.south), min(2040, north + 1)
            self.owned[y0 - self.south : y1 - self.south, x0 - self.west : x1 - self.west] = owned_grid[
                y0:y1, x0:x1
            ]
            self.native[y0 - self.south : y1 - self.south, x0 - self.west : x1 - self.west] = native_grid[
                y0:y1, x0:x1
            ]
        else:
            @lru_cache(maxsize=16)
            def native_block(x, y):
                return world.terrain.record((x << 8) | y)

            def is_marsh(x, y):
                if not (0 <= x < 2040 and 0 <= y < 2040):
                    return False
                block = native_block(x // 8, y // 8)
                return block is not None and ((int(block[1][y % 8, x % 8]) >> 2) & 31) in (4, 5)

            if not is_marsh(*seed):
                raise ValueError(f"Wetland seed {seed} is outside marsh and mud")
            vertices = [tuple(seed)]
            visited = set(vertices)
            for x, y in vertices:
                for point in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
                    if point not in visited:
                        visited.add(point)
                        if is_marsh(*point):
                            vertices.append(point)

            xs, ys = np.asarray(vertices).T
            self.west, self.south = int(xs.min()) - 4, int(ys.min()) - 4
            east, north = int(xs.max()) + 4, int(ys.max()) + 4
            shape = (north - self.south + 1, east - self.west + 1)
            self.owned = np.zeros(shape, dtype=bool)
            self.owned[ys - self.south, xs - self.west] = True
            self.native = np.array(
                [[is_marsh(x, y) for x in range(self.west, east + 1)] for y in range(self.south, north + 1)]
            )

        # A one-vertex collar admits patchy grass on the other side of the
        # soil transition. Its own freshwater-distance field ends at 12 m.
        padded = np.pad(self.owned, 1)
        self.fringe = np.logical_or.reduce(
            [padded[j : j + shape[0], i : i + shape[1]] for j in range(3) for i in range(3)]
        )
        # Every landblock within a 3-vertex halo of any owned marsh/mud vertex.
        halo_pad = np.pad(self.owned, 3)
        halo = np.logical_or.reduce(
            [halo_pad[j : j + shape[0], i : i + shape[1]] for j in range(7) for i in range(7)]
        )
        hy, hx = np.nonzero(halo)
        gx = hx + self.west
        gy = hy + self.south
        valid = (gx >= 0) & (gx < 2040) & (gy >= 0) & (gy < 2040)
        self.words = sorted({int(((int(x) // 8) << 8) | (int(y) // 8)) for x, y in zip(gx[valid], gy[valid])})

        center = ((self.west + east) * 1200, -(self.south + north) * 1200)
        span_m = 24 * max(east - self.west, north - self.south)
        trees_by_block = defaultdict(list)
        for large, tx, ty in world.canopy_trees(center, span_m):
            trees_by_block[(int(tx // 19200), int(-ty // 19200))].append((large, tx, ty))
        self.trees_by_block = dict(trees_by_block)

    @classmethod
    def from_state(cls, world, state):
        """Reconstruct a worker-side MarshRegion bound to a fresh WetlandWorld."""
        region = cls.__new__(cls)
        region.world = world
        region.height = world.height
        region.weights = world.weights
        (
            region.west,
            region.south,
            region.owned,
            region.native,
            region.fringe,
            region.words,
            region.trees_by_block,
            region.grass_windows,
        ) = state
        return region

    def state(self):
        """Return picklable state for worker processes."""
        return (
            self.west,
            self.south,
            self.owned,
            self.native,
            self.fringe,
            self.words,
            self.trees_by_block,
            self.grass_windows,
        )

    @staticmethod
    def _discover_world(world):
        """Seed 4-connected marsh/mud components from all native MarshSparseSwamp (type 4) vertices."""
        terrain = np.zeros((2040, 2040), dtype=np.uint8)
        for bx in range(255):
            for by in range(255):
                rec = world.terrain.record((bx << 8) | by)
                if rec is None:
                    continue
                types = (rec[1][:8, :8].astype(np.int32) >> 2) & 31
                terrain[by * 8 : (by + 1) * 8, bx * 8 : (bx + 1) * 8] = np.where(
                    types == 4, 2, np.where(types == 5, 1, 0)
                )
        owned = np.zeros((2040, 2040), dtype=bool)
        ys, xs = np.nonzero(terrain == 2)
        for y0, x0 in zip(ys.tolist(), xs.tolist()):
            if owned[y0, x0]:
                continue
            owned[y0, x0] = True
            stack = [(x0, y0)]
            while stack:
                x, y = stack.pop()
                if x > 0 and not owned[y, x - 1] and terrain[y, x - 1] > 0:
                    owned[y, x - 1] = True
                    stack.append((x - 1, y))
                if x + 1 < 2040 and not owned[y, x + 1] and terrain[y, x + 1] > 0:
                    owned[y, x + 1] = True
                    stack.append((x + 1, y))
                if y > 0 and not owned[y - 1, x] and terrain[y - 1, x] > 0:
                    owned[y - 1, x] = True
                    stack.append((x, y - 1))
                if y + 1 < 2040 and not owned[y + 1, x] and terrain[y + 1, x] > 0:
                    owned[y + 1, x] = True
                    stack.append((x, y + 1))
        return owned, terrain > 0

    def canopy_trees(self, center, span):
        radius = span * 50 + 1200
        cx, cy = center
        bx0 = math.floor((cx - radius) / 19200)
        bx1 = math.floor((cx + radius) / 19200)
        by0 = math.floor((-cy - radius) / 19200)
        by1 = math.floor((-cy + radius) / 19200)
        for bx in range(bx0, bx1 + 1):
            for by in range(by0, by1 + 1):
                for large, x, y in self.trees_by_block.get((bx, by), ()):
                    if abs(x - cx) < radius and abs(y - cy) < radius:
                        yield large, x, y

    def coverage(self, x, y, grass=False):
        """Interpolate ownership on the native 24 m lattice. y increases south."""
        gx, gy = x / 24 - self.west, -y / 24 - self.south
        ix, iy = np.floor(gx).astype(int), np.floor(gy).astype(int)
        fx, fy = gx - ix, gy - iy
        max_x = self.owned.shape[1] - 2
        max_y = self.owned.shape[0] - 2
        in_bounds = (ix >= 0) & (ix <= max_x) & (iy >= 0) & (iy <= max_y)
        ix_c = ix.clip(0, max_x)
        iy_c = iy.clip(0, max_y)
        owned = np.zeros_like(x, dtype=float)
        native = np.zeros_like(owned)
        field = self.fringe if grass else self.owned
        for dx, dy, weight in (
            (0, 0, (1 - fx) * (1 - fy)),
            (1, 0, fx * (1 - fy)),
            (0, 1, (1 - fx) * fy),
            (1, 1, fx * fy),
        ):
            owned += field[iy_c + dy, ix_c + dx] * weight
            if not grass:
                native += self.native[iy_c + dy, ix_c + dx] * weight
        owned = np.where(in_bounds, owned, 0.0)
        if grass:
            for (wcx, wcy), wspan in self.grass_windows:
                half = wspan / 2
                wx, wy = wcx / 100, wcy / 100
                edge = np.minimum.reduce((x - (wx - half), (wx + half) - x, y - (wy - half), (wy + half) - y))
                owned = np.maximum(owned, smooth(1.5, 9, edge))
            return owned
        native = np.where(in_bounds, native, 0.0)
        # The native terrain material already applies the actual marsh blend.
        # Only divide its share between this connected patch and detached mud.
        return np.divide(owned, native, out=owned, where=native > 0)
