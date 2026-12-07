"""Thin the canyon shoulder on low shores using wet samples across tile edges."""
import math
import zlib
from functools import lru_cache

import numpy as np

from tools.biome.canyon_region import block_weights


def shoreline_sampler(control):
    @lru_cache(maxsize=512)
    def wet(x, y):
        return block_weights(control, x * 256 + y)[0][::-1]

    def distance(word):
        x, y = divmod(word, 256)
        # One block of context exceeds the longest (55 m) shoulder.
        tiles = [[wet(x + dx, y + dy) for dx in (-1, 0, 1)] for dy in (1, 0, -1)]
        if not any(field.any() for row in tiles for field in row):
            return None
        side = control.resolution
        reach = math.ceil(55 / 1.5)
        extent = slice(side - reach, 2 * side + reach)
        water = np.block(tiles)[extent, extent]
        if not water.any():
            return None
        result = np.where(water, 0., 60.).astype('f4')
        for _ in range(reach):
            padded = np.pad(result, 1, mode='edge')
            for j, i in ((0,1),(1,0),(1,2),(2,1),(0,0),(0,2),(2,0),(2,2)):
                other = padded[j:j+result.shape[0], i:i+result.shape[1]]
                np.minimum(result, other + 1.5 * math.hypot(i-1, j-1), out=result)
        return result[reach:-reach, reach:-reach]
    return distance


def thin_shore_scenery(word, scenery, inland):
    def keep(rows, kind, exponent):
        kept = []
        for row in rows:
            i, j = int(row[0] / 1.5), int(row[1] / 1.5)
            # Match persisted JSON numbers when the bake has NumPy scalars.
            numbers = [v.item() if isinstance(v, np.generic) else v for v in row]
            chance = zlib.crc32(f'{word}/{kind}/{numbers}'.encode()) / 2**32
            if chance < inland[j, i] ** exponent:
                kept.append(row)
        return kept

    for kind, rows in scenery['canyon_plants'].items():
        exponent = 1.8 if kind in ('olive','gold','rust','sage','rosette') else .7
        scenery['canyon_plants'][kind] = keep(rows, kind, exponent)
    for key, exponent in [('plates', 1.3), ('grass', 1.), ('chip_patches', .35)]:
        scenery[key] = keep(scenery[key], key, exponent)
    wash = scenery['wash_gravel']
    wash['grass'] = keep(wash['grass'], 'wash_grass', 1.)
