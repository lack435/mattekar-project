"""The approved Holtburg cluster, using the reusable terrain-outcrop fitter."""
import json
import math
from pathlib import Path
import random
import struct

from tools.biome import terrain_outcrops as fitting

WORD = 0xA9B4
# The fitted outcrop mesh, then the short grass that binds its seams to the ground.
SPECIES = ('species/terrain-outcrop-a9b4', 'species/short-grass')
MESH_NAME = 'SM_TerrainOutcrop_A9B4'
ANCHOR = (6500, 7200)
MEMBERS = ((6500, 7200, .65, 12), (7300, 6900, .44, -8), (6000, 6850, .34, 23))
SOURCE = Path(__file__).resolve().parents[2] / (
    'ue/SourceArt/Mattekar/Rendition/Biome/R3/VolcanicFractureRelief/'
    'volcanic-fracture-shelf.mesh.json')


class FormationRejected(ValueError):
    """A selected site is unsuitable; omit its whole formation and seam planting."""


def source_points():
    mesh = json.loads(SOURCE.read_text(encoding='ascii'))
    vertices = [(x*400, -y*320, z*85) for x, y, z in mesh['vertices']]
    bounds = tuple(v for axis in range(3) for v in (
        min(p[axis] for p in vertices), max(p[axis] for p in vertices)))
    return fitting.subdivision_points(vertices, mesh['triangles']), bounds


def anchor(blocks):
    x, y = (WORD >> 8)*19200+ANCHOR[0], -((WORD & 255)*19200+ANCHOR[1])
    height, _ = fitting.terrain_sample(blocks, x, y)
    return x, y, round(height)


def layout(source, control, masks):
    """Validate whole member footprints and return seam grass for normal ACBD rows."""
    from tools.biome import production_v1 as p
    masks = fitting.with_source_water(source.blocks, masks)
    points, bounds = source_points()
    grass = []
    for index, (x, y, scale, yaw) in enumerate(MEMBERS):
        center = ((WORD >> 8)*19200+x, -((WORD & 255)*19200+y))
        fitted = [fitting.fit_vertex(source.blocks, point, bounds, center, scale, yaw, index)
                  for point in points]
        if not fitting.check_envelope(control, masks, [point for point, _ in fitted]):
            raise FormationRejected('Holtburg outcrop crosses protected terrain: member %d' % index)
        candidates = [point for point, gap in fitted if -3 < gap < 5]
        rng = random.Random(904180+index)
        rng.shuffle(candidates)
        chosen = []
        for wx, wy, height in candidates:
            if any(math.hypot(wx-px, wy-py) < 90 for px, py in chosen):
                continue
            if not fitting.footprint_admitted(control, masks, wx, wy, 85):
                continue
            lx, ly = round(wx)-(WORD >> 8)*19200, round(-wy)-(WORD & 255)*19200
            gx, gy = p._terrain_gradient(source.blocks[WORD], lx, ly)
            pitch, roll = p._surface_orientation(gx, gy)
            turn, size = rng.uniform(-180, 180), rng.uniform(.35, .55)
            grass.append(dict(position=(round(wx), round(wy), round(height-2)),
                              scale=size, yaw=turn, pitch=pitch, roll=roll))
            chosen.append((wx, wy))
            if len(chosen) == 12:
                break
    return grass


def build_rows(source, cells, control, mask, keys):
    from tools.biome import production_v1 as p, contracts_v1 as c
    try:
        grass = layout(source, control, {WORD: mask})
    except FormationRejected:
        return []
    samples = [dict(position=anchor(source.blocks), scale=1, yaw=0, pitch=0, roll=0,
                    species=SPECIES[0])] + grass
    result = []
    for ordinal, row in enumerate(samples):
        wx, wy, z = row['position']
        x, y = wx-(WORD >> 8)*19200, -wy-(WORD & 255)*19200
        cell = cells[(WORD, x//2400, y//2400)]
        if cell.exclusion_bits & ~((1 << c.MaskClass.ROAD) | (1 << c.MaskClass.STATIC) |
                                   (1 << c.MaskClass.SEMANTIC)):
            return []
        species = row.get('species', SPECIES[1])
        scale, yaw = c._q16_16(row['scale']), c._turn_i16(-row['yaw']/360)
        pitch, roll = row['pitch'], row['roll']
        salt = int.from_bytes(c._domain_hash('MattekarTerrainOutcropV1', p.EXPECTED_SOURCE,
                              struct.pack('<II', WORD, ordinal))[:8], 'little')
        key = c._placement_key(c._placement_preimage(p.EXPECTED_SOURCE, cell.zone_id,
            WORD, c.Layer.MICRO, x//2400, y//2400, ordinal, salt, cell.profile.encode('ascii'),
            species.encode('ascii'), x, y, z, scale, yaw, pitch, roll,
            p.PROFILE_REVISION, 1, 1, p.PRODUCER_REVISION, 3))
        result.append([p.EXPECTED_SOURCE, cell.zone_id, WORD, c.Layer.MICRO, x//2400, y//2400,
            ordinal, 0, salt, keys[cell.profile], keys[species], x, y, z, scale, yaw, pitch, roll, 0,
            p.PROFILE_REVISION, 1, 1, p.PRODUCER_REVISION, 3, key, c._quality_rank(key),
            c.ResponseClass.MICRO_AGGREGATE,
            c.PLACEMENT_FLAG_FINE_TOWN_CLEARANCE | p.PLACEMENT_FLAG_REMASTERED_ONLY])
    return result
