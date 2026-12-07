"""Bake a preview of cold bedrock along connected retail ice and snow fields."""
import numpy as np
from PIL import Image

from tools.map.p0_spike import TerrainControl, TerrainWorld
from ue.Tools.manifest_io import write_json_atomic


# Four-way connectivity on the 24 m retail vertex grid. A single ice fleck or
# diagonal chain cannot start a field. World-wide discovery requires a broad
# tundra sheet so small alpine snow caps on steep mountains stay with Barren
# Mountains instead of claiming surrounding mountain slopes as tundra.
MIN_FROZEN_VERTICES = 12
WORLD_MIN_FROZEN_VERTICES = 600
ROCK_REACH = 9  # 216 m along connected BarrenRock.
GRASS_REACH = 6  # 144 m of connected grassy ground beyond the painted rock.
HALO_BLOCKS = (ROCK_REACH + GRASS_REACH + MIN_FROZEN_VERTICES + 7) // 8
GRASS_TYPES = (1, 3, 9, 14)  # Grassland, LushGrass, PatchyGrassland, SemiBarrenRock.
VOLCANIC_TYPES = (6, 25, 26)  # Obsidian, Lava, Ash (caldera snow is not tundra).
VOLCANIC_BUFFER_VERTICES = 3  # 72 m collar around volcanic terrain.


def spread_strengths(reach):
    # Hold the incoming strength for half the distance, then smoothstep to
    # the outer vertex's 35%. Terrain interpolation feathers to zero beyond it.
    distance = np.arange(1, reach + 1) / reach
    t = np.maximum(2 * distance - 1, 0)
    return 1 - .65 * t**2 * (3 - 2*t)


def adjacent(mask):
    result = np.zeros_like(mask)
    result[1:] |= mask[:-1]
    result[:-1] |= mask[1:]
    result[:, 1:] |= mask[:, :-1]
    result[:, :-1] |= mask[:, 1:]
    return result


def volcanic_mask(terrain):
    mask = np.isin(terrain, VOLCANIC_TYPES)
    for _ in range(VOLCANIC_BUFFER_VERTICES):
        mask = mask | adjacent(mask)
    return mask


def frozen_field(terrain, volcanic=None, min_vertices=MIN_FROZEN_VERTICES):
    if volcanic is None:
        volcanic = volcanic_mask(terrain)
    frozen = np.isin(terrain, (2, 15)) & ~volcanic
    visited = np.zeros_like(frozen)
    field = np.zeros_like(frozen)
    height, width = terrain.shape
    for row, col in zip(*np.nonzero(frozen)):
        if visited[row, col]:
            continue
        component = [(row, col)]
        visited[row, col] = True
        # Appended neighbors are visited later by the same list iterator.
        for y, x in component:
            for ny, nx in ((y-1, x), (y+1, x), (y, x-1), (y, x+1)):
                if (0 <= ny < height and 0 <= nx < width and frozen[ny, nx]
                        and not visited[ny, nx]):
                    visited[ny, nx] = True
                    component.append((ny, nx))
        if len(component) >= min_vertices:
            ys, xs = zip(*component)
            field[ys, xs] = True
    return field


def slate_weights(terrain, field=None, volcanic=None):
    if volcanic is None:
        volcanic = volcanic_mask(terrain)
    if field is None:
        field = frozen_field(terrain, volcanic)

    rock = (terrain == 0) & ~volcanic
    rock_edge = rock & adjacent(field)
    frozen_edge = field & adjacent(rock_edge)
    # Limit the frozen side too. Large uninterrupted ice fields keep their own interior.
    weights = np.zeros(terrain.shape, np.float32)
    weights[field & adjacent(frozen_edge)] = 0.35
    weights[frozen_edge] = 1.0
    # Only advance through rock, keeping the shortest connected route to the field.
    ring = rock_edge
    for strength in spread_strengths(ROCK_REACH):
        weights[ring] = strength
        ring = rock & adjacent(ring) & (weights == 0)
    return weights


def grass_weights(terrain, slate, volcanic=None):
    # Carry each rock contact's strength into the grass, then taper with travel
    # distance. A stronger source can still reach a point by a longer route.
    if volcanic is None:
        volcanic = volcanic_mask(terrain)
    source = np.where(terrain == 0, slate, 0)
    paint = source.copy()
    grass = np.isin(terrain, GRASS_TYPES) & ~volcanic
    for strength in spread_strengths(GRASS_REACH):
        padded = np.pad(source, 1)
        strongest = np.maximum.reduce((padded[:-2, 1:-1], padded[2:, 1:-1],
                                       padded[1:-1, :-2], padded[1:-1, 2:]))
        source = np.where(grass, strongest, 0)
        np.maximum(paint, source * strength, out=paint)
    return paint


def world_fields(world):
    """Discover all non-volcanic tundra outcrop and slate-paint landblocks across the world."""
    terrain = np.full((255*8 + 1, 255*8 + 1), 255, np.uint8)
    for by in range(255):
        for bx in range(255):
            rec = world.record((bx << 8) | by)
            if rec is None:
                continue
            i, j = by * 8, bx * 8
            terrain[i:i+9, j:j+9] = (rec[1] >> 2) & 31
    volcanic = volcanic_mask(terrain)
    field = frozen_field(terrain, volcanic, min_vertices=WORLD_MIN_FROZEN_VERTICES)
    weights = slate_weights(terrain, field=field, volcanic=volcanic)
    grass = grass_weights(terrain, weights, volcanic=volcanic)
    outcrop_words = []
    paint_words = []
    for bx in range(255):
        j = bx * 8
        for by in range(255):
            i = by * 8
            word = (bx << 8) | by
            if field[i:i+9, j:j+9].any():
                outcrop_words.append(word)
            if weights[i:i+9, j:j+9].any() or grass[i:i+9, j:j+9].any():
                paint_words.append(word)
    return outcrop_words, paint_words, weights, grass


def interpolate_weights(corners, n):
    samples = (np.arange(n) + 0.5) * 8 / n
    i = samples.astype(int)
    f = samples - i
    along_x = corners[:, i] * (1-f) + corners[:, i+1] * f
    return along_x[i] * (1-f[:, None]) + along_x[i+1] * f[:, None]


def paint_tile(corners, grass_corners, indices, weights):
    n = indices.shape[0]
    paint = interpolate_weights(corners, n)
    grass_paint = interpolate_weights(grass_corners, n)
    blend, road = weights[:, :, 0], weights[:, :, 1]
    grass = np.isin(indices, GRASS_TYPES)
    secondary = blend / 255
    grass_share = grass[:, :, 0] * (1-secondary) + grass[:, :, 1] * secondary
    paint = paint * (1-grass_share) + grass_paint * grass_share
    allowed = grass | np.isin(indices, (0, 2, 15))
    admitted = ((blend == 255) | allowed[:, :, 0]) & ((blend == 0) | allowed[:, :, 1])
    return np.rint(255 * paint * admitted * (road == 0)).astype(np.uint8)


def bake_area(world, control, first, last):
    x0, y0 = divmod(first, 256)
    x1, y1 = divmod(last, 256)
    if not (0 <= x0 <= x1 <= 254 and 0 <= y0 <= y1 <= 254):
        raise ValueError("Expected southwest and northeast landblock words")
    west, south = max(0, x0-HALO_BLOCKS), max(0, y0-HALO_BLOCKS)
    east, north = min(254, x1+HALO_BLOCKS), min(254, y1+HALO_BLOCKS)
    terrain = np.full(((north-south+1)*8+1, (east-west+1)*8+1), 255, np.uint8)
    for y in range(south, north+1):
        for x in range(west, east+1):
            _, values = world.record((x << 8) | y)
            i, j = (y-south)*8, (x-west)*8
            terrain[i:i+9, j:j+9] = (values >> 2) & 31
    weights = slate_weights(terrain)
    grass = grass_weights(terrain, weights)
    res = control.resolution
    atlas = np.zeros(((y1-y0+1)*res, (x1-x0+1)*res), np.uint8)
    for y in range(y0, y1+1):
        for x in range(x0, x1+1):
            i, j = (y-south)*8, (x-west)*8
            tile = paint_tile(weights[i:i+9, j:j+9], grass[i:i+9, j:j+9],
                              *control.decode((x << 8) | y))
            row, col = (y-y0)*res, (x-x0)*res
            atlas[row:row+res, col:col+res] = tile
    return atlas


def write_preview(assets, first, last, output):
    """Write the sRGB audition texture and list its nonempty blocks; row zero is south."""
    if output.suffix.lower() != ".png":
        raise ValueError("The slate preview output must be a PNG")
    control = TerrainControl(assets / "terrain_control.bin")
    atlas = bake_area(TerrainWorld(assets / "terrain_world.bin"), control, first, last)
    output.parent.mkdir(parents=True, exist_ok=True)
    linear = atlas.astype(np.float32) / 255
    srgb = np.where(linear <= .0031308, linear*12.92, 1.055*linear**(1/2.4)-.055)
    Image.fromarray(np.rint(srgb*255).astype(np.uint8)).convert("RGB").save(output)
    res = control.resolution
    x0, y0 = divmod(first, 256)
    blocks = [(x0 + col//res)*256 + y0 + row//res
              for row in range(0, atlas.shape[0], res) for col in range(0, atlas.shape[1], res)
              if atlas[row:row+res, col:col+res].any()]
    write_json_atomic(output.with_suffix(".json"), dict(bounds=[first, last], mask=output.name,
                                                        blocks=blocks), encoding="ascii")
    print(f"{np.count_nonzero(atlas) / atlas.size:.1%} coverage in {first:04X}-{last:04X}")
