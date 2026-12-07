"""Terrain fitting and footprint admission for baked rock formations.

Inputs use absolute UE centimeters. Selection and regional art remain caller-owned;
this module knows no town coordinates and performs no runtime mesh generation.
"""
import math

from tools.biome.volcanic_outcrops import terrain_sample, shape_vertex


def with_source_water(blocks, masks):
    """Union source water cells into fine clearance before testing the footprint."""
    result = dict(masks)
    for word, mask in result.items():
        block = blocks.get(word)
        if block is None or block.flags:
            result[word] = (1 << 16384)-1
            continue
        for cell in range(64):
            if block.raw_water_mask & (1 << cell):
                x, y = (cell % 8)*16, (cell // 8)*16
                for fine_y in range(y, y+16):
                    mask |= 65535 << (fine_y*128+x)
        result[word] = mask
    return result


def buried_relief(point, bounds, member):
    """Retain broad fracture faces, with buried ends and two uneven soil seams."""
    shaped, old_gap = shape_vertex(point, bounds, member)
    xmin, xmax, ymin, ymax, _, _ = bounds
    u = (point[0]-(xmin+xmax)*.5)/((xmax-xmin)*.5)
    v = (point[1]-(ymin+ymax)*.5)/((ymax-ymin)*.5)
    edge = max(0., min(1., (1-abs(u))/.27, (1-abs(v))/.36))
    edge = edge*edge*(3-2*edge)
    seam_a = math.exp(-((u+.32+.16*v)/.12)**2)
    seam_b = math.exp(-((u-.43-.11*v)/.09)**2)
    breakup = max(0., 1-.95*seam_a-.85*seam_b)
    return shaped, -12 + max(0., old_gap+8)*1.65*edge*breakup


def fit_vertex(blocks, point, bounds, center, scale, yaw, member):
    shaped, gap = buried_relief(point, bounds, member)
    angle = math.radians(yaw)
    dx, dy = shaped[0]*scale, shaped[1]*scale
    x = center[0]+dx*math.cos(angle)-dy*math.sin(angle)
    y = center[1]+dx*math.sin(angle)+dy*math.cos(angle)
    height, normal_z = terrain_sample(blocks, x, y)
    return (x, y, height+gap/normal_z), gap


def footprint_admitted(control, masks, x, y, radius, terrain_types=(1, 3, 9, 14)):
    """Check all touched 150 cm clearance cells, including landblock boundaries."""
    from tools.biome import production_v1 as p
    y = -y
    for cy in range(math.floor((y-radius)/150), math.floor((y+radius)/150)+1):
        for cx in range(math.floor((x-radius)/150), math.floor((x+radius)/150)+1):
            near_x = max(cx*150, min(x, (cx+1)*150))
            near_y = max(cy*150, min(y, (cy+1)*150))
            if math.hypot(near_x-x, near_y-y) > radius:
                continue
            bx, by = cx//128, cy//128
            word = (bx << 8) | by
            mx, my = cx % 128, cy % 128
            mask = masks.get(word)
            if mask is None or mask & (1 << (my*128+mx)):
                return False
            a, b, blend, road = p._temperate_control_sample(control, word, mx, my)
            support = ((1-blend/255) if a in terrain_types else 0) + (
                blend/255 if b in terrain_types else 0)
            if road > 5 or support < .80:
                return False
    return True


def check_envelope(control, masks, points):
    """Conservatively test the entire projected rectangle, not just mesh vertices.

    This also covers spaces between disconnected stones. Rejecting a formation
    beside a protected feature is preferable to baking an overhanging triangle.
    """
    xmin, xmax = min(p[0] for p in points)-45, max(p[0] for p in points)+45
    ymin, ymax = min(p[1] for p in points)-45, max(p[1] for p in points)+45
    for ix in range(math.floor(xmin/150), math.floor(xmax/150)+1):
        for iy in range(math.floor(ymin/150), math.floor(ymax/150)+1):
            if not footprint_admitted(control, masks, ix*150+75, iy*150+75, 0):
                return False
    return True


def subdivision_points(vertices, triangles):
    """Stable samples matching the two inserted edge vertices of the UE bake."""
    points = set()
    for triangle in triangles:
        a, b, c = (vertices[i] for i in triangle)
        for i in range(4):
            for j in range(4-i):
                points.add(tuple(round((a[k]*i+b[k]*j+c[k]*(3-i-j))/3, 5)
                                 for k in range(3)))
    return sorted(points)
