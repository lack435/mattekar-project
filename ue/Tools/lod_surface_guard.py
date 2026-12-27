"""Pure-Python exterior-surface normal/hole guard for reduced static-mesh LODs (#9871).

UE's quadric reducer drops front/top faces of disconnected 3D boxes, masonry
blocks, shingles and timber beams once triangles per island fall too low,
exposing backfaces or leaving sawtooth holes (90-180 deg shading flips).
This module holds the geometry math and level-retention decisions without
importing unreal so tools/harness/ can unit-test them directly.
"""
import bisect
import math
import random

from lod_chain import MAX_SHARE

DEFAULT_SAMPLE_COUNT = 400
DEFAULT_SEED = 9871
DEFAULT_PROBE_CM = 2.0
DEFAULT_MAX_ANGLE_DEG = 60.0
DEFAULT_MAX_P95_DEG = 35.0
DEFAULT_MAX_BAD_SHARE = 0.04


def triangle_normals_and_areas(vertices, triangles):
    """Return unit geometric face normals and triangle areas for indexed triangles."""
    normals = []
    areas = []
    for a, b, c in triangles:
        if a < 0 or b < 0 or c < 0:
            normals.append((0.0, 0.0, 1.0))
            areas.append(0.0)
            continue
        ax, ay, az = vertices[a]
        bx, by, bz = vertices[b]
        cx, cy, cz = vertices[c]
        ux, uy, uz = bx - ax, by - ay, bz - az
        vx, vy, vz = cx - ax, cy - ay, cz - az
        nx = uy * vz - uz * vy
        ny = uz * vx - ux * vz
        nz = ux * vy - uy * vx
        length = math.sqrt(nx * nx + ny * ny + nz * nz)
        if length < 1e-10:
            normals.append((0.0, 0.0, 1.0))
            areas.append(0.0)
        else:
            normals.append((nx / length, ny / length, nz / length))
            areas.append(0.5 * length)
    return normals, areas


def sample_surface_points(vertices, triangles, normals, areas, count=DEFAULT_SAMPLE_COUNT, seed=DEFAULT_SEED):
    """Deterministically sample area-weighted (point, normal) pairs on triangles."""
    total = sum(areas)
    if total <= 1e-10 or count <= 0:
        return []
    cdf = []
    acc = 0.0
    for area in areas:
        acc += area
        cdf.append(acc / total)
    rng = random.Random(seed)
    samples = []
    last = len(triangles) - 1
    for _ in range(count):
        ti = min(bisect.bisect_left(cdf, rng.random()), last)
        a, b, c = triangles[ti]
        if a < 0 or b < 0 or c < 0 or areas[ti] <= 1e-10:
            continue
        r1, r2 = rng.random(), rng.random()
        if r1 + r2 > 1.0:
            r1, r2 = 1.0 - r1, 1.0 - r2
        w0 = 1.0 - r1 - r2
        pa, pb, pc = vertices[a], vertices[b], vertices[c]
        point = (
            w0 * pa[0] + r1 * pb[0] + r2 * pc[0],
            w0 * pa[1] + r1 * pb[1] + r2 * pc[1],
            w0 * pa[2] + r1 * pb[2] + r2 * pc[2],
        )
        samples.append((point, normals[ti]))
    return samples


def damaged_share(cosines_or_none, max_angle_deg=DEFAULT_MAX_ANGLE_DEG):
    """Compute (p95_deg, bad_share) from exterior-ray hit normal cosines (None = missed/hole)."""
    if not cosines_or_none:
        raise ValueError('damaged_share requires at least one surface probe sample')
    angles = []
    bad = 0
    for dot in cosines_or_none:
        if dot is None:
            deg = 180.0
        else:
            clamped = max(-1.0, min(1.0, float(dot)))
            deg = math.degrees(math.acos(clamped))
        angles.append(deg)
        if deg >= max_angle_deg:
            bad += 1
    angles.sort()
    p95 = angles[int(0.95 * (len(angles) - 1))]
    return p95, bad / float(len(angles))


def is_clean(p95_deg, bad_share, max_p95_deg=DEFAULT_MAX_P95_DEG, max_bad_share=DEFAULT_MAX_BAD_SHARE):
    """True when a reduced LOD preserves exterior surface orientation without holes or flips."""
    return p95_deg <= max_p95_deg and bad_share <= max_bad_share


def level_ceiling(requested_fraction, prev_kept_fraction, max_share=MAX_SHARE):
    """Highest fraction a raised level may take before it becomes a weak level and should drop.

    An explicitly requested fraction (e.g. 0.65 on a small mesh) is allowed to pass as-is;
    any raised fraction is capped by prev_kept_fraction * max_share.
    """
    return min(prev_kept_fraction, max(requested_fraction, prev_kept_fraction * max_share))
