"""Retail terrain and scenery inputs for the two wetland pilot windows."""

from functools import lru_cache

import numpy as np

from tools.lighting.prefab_light_inventory import placement_records
from tools.map.p0_spike import TerrainControl, TerrainWorld
from tools.terrain_conformance.terrain_model import ac_split_dir


class WetlandWorld:
    def __init__(self, assets):
        self.assets = assets
        self.terrain = TerrainWorld(assets / "terrain_world.bin")
        self.record = lru_cache(maxsize=64)(self.terrain.record)
        self.decode = lru_cache(maxsize=64)(TerrainControl(assets / "terrain_control.bin").decode)

    def height(self, east_cm, south_cm):
        east, north = east_cm / 2400, -south_cm / 2400
        i, j = int(east), int(north)
        u, v = east - i, north - j
        word = (i // 8) * 256 + j // 8
        heights = self.record(word)[0]
        sw, se, nw, ne = (
            self.terrain.height_table[heights[j % 8 : j % 8 + 2, i % 8 : i % 8 + 2]].astype(float).flat
        )
        bend = max(0.0, u + v - 1.0) if ac_split_dir(0, 0, i, j) else min(u, v)
        return 100 * (sw + u * (se - sw) + v * (nw - sw) + bend * (sw + ne - se - nw))

    def weights(self, x, y, groups):
        """Blend identity weights, including samples in neighbouring landblocks."""
        gx, gy = x / 1.5 - 0.5, -y / 1.5 - 0.5
        ix, iy = np.floor(gx).astype(int), np.floor(gy).astype(int)
        fx, fy = gx - ix, gy - iy
        result = np.zeros((len(groups) + 1, *x.shape))
        for i, j, f in (
            (0, 0, (1 - fx) * (1 - fy)),
            (1, 0, fx * (1 - fy)),
            (0, 1, (1 - fx) * fy),
            (1, 1, fx * fy),
        ):
            tx, ty = ix + i, iy + j
            blocks = tx // 128 * 256 + ty // 128
            for word in np.unique(blocks):
                ids, weights = self.decode(int(word))
                use = blocks == word
                base, over = ids[ty[use] % 128, tx[use] % 128].T
                mix, road = weights[ty[use] % 128, tx[use] % 128].T / 255.0
                for channel, types in enumerate(groups):
                    result[channel, use] += f[use] * (
                        (1 - mix) * np.isin(base, types) + mix * np.isin(over, types)
                    )
                result[-1, use] += f[use] * road
        return result

    def canopy_trees(self, center, span):
        # Native setup identities for the broadleaf canopy in the pilot marsh.
        trees = {
            0x020003EE,
            0x02000246,
            0x020012FD,
            0x020002F2,
            0x02000240,
            0x020002F5,
            0x0200062B,
            0x020004BE,
            0x020002D7,
            0x02000251,
            0x0200062C,
            0x020003EA,
        }
        radius = span * 50 + 1200
        for source in ("landblock_scenery.bin", "landblock_objects.bin"):
            for word, _, model, pos, _ in placement_records(self.assets / source):
                if model not in trees:
                    continue
                x = ((word >> 8) * 192 + pos[0]) * 100
                y = -((word & 255) * 192 + pos[1]) * 100
                if abs(x - center[0]) < radius and abs(y - center[1]) < radius:
                    yield model == 0x020003EE, x, y
