"""How a LOD chain changes on screen at each swap: engine-free measurements over triangles.

A level is an (n, 3, 3) array of triangle corners in centimetres. Measurements per swap:

- surface move (lod_budget.surface_move, the dungeon rule's): how far a typical (p95)
  surface point moves, which an interior or relief change shows as;
- silhouette change: the pixels that flip when one level replaces the other, rasterized
  at the size the mesh has on a 4K screen at that swap distance, from a ring of view
  directions. This is what a thinning, reshuffled or collapsing level shows as, and what
  the surface move cannot see on thin geometry (a blade turning into a sliver stays close
  to the original surface);
- attribute drift (when UVs and/or normals are provided): for area-weighted sample points
  on the finer level, the UV and normal at the nearest point on the coarser level, giving
  p95 texture shift in centimetres (converted to 4K pixels at the swap distance via the
  triangle's local world-per-UV Jacobian) and p95 normal angle change in degrees.

Alpha-masked cards, material switches between levels and wind are not visible here; a
live capture is the check for those.
"""
import math
from pathlib import Path
import sys

import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'ue' / 'Tools'))
import lod_budget  # noqa: E402
import lod_surface_guard  # noqa: E402

BAD_SURFACE_HOLE_CM = lod_surface_guard.DEFAULT_PROBE_CM * 4.0

# Straight down, then a ring a little above the horizon: how foliage and buildings are seen.
VIEW_ELEVATIONS_DEGREES = (90.0,) + (15.0,) * 6
VIEW_AZIMUTHS_DEGREES = (0.0, 0.0, 60.0, 120.0, 180.0, 240.0, 300.0)
MAX_GRID = 768  # past this the mesh fills most of a 4K screen; counts are rescaled to 4K
SMALL_TRIANGLE_PX = 4  # triangles at most this many pixel centres across rasterize vectorized
AUDIT_SAMPLES = 800  # surface-move samples per direction for a broad audit
MEDIUM_FOLIAGE_SCALE = .5  # foliage.LODDistanceScale at Medium ([FoliageQuality@1] in DefaultScalability.ini)


def triangles(level):
    array = np.asarray(level, dtype=np.float64)
    if array.ndim != 3 or array.shape[1:] != (3, 3):
        raise ValueError('a level is an (n, 3, 3) array of triangle corners')
    return array


def area(level):
    level = triangles(level)
    if not len(level):
        return 0.0
    normals = np.cross(level[:, 1] - level[:, 0], level[:, 2] - level[:, 0])
    return float(np.linalg.norm(normals, axis=1).sum() / 2)


def view_directions():
    directions = []
    for elevation, azimuth in zip(VIEW_ELEVATIONS_DEGREES, VIEW_AZIMUTHS_DEGREES):
        e, a = math.radians(elevation), math.radians(azimuth)
        directions.append((math.cos(e) * math.cos(a), math.cos(e) * math.sin(a), -math.sin(e)))
    return directions


def _basis(direction):
    d = np.asarray(direction, dtype=np.float64)
    d /= np.linalg.norm(d)
    helper = np.array((0.0, 0.0, 1.0)) if abs(d[2]) < .9 else np.array((1.0, 0.0, 0.0))
    u = np.cross(helper, d)
    u /= np.linalg.norm(u)
    return u, np.cross(d, u)


def rasterize(points, size):
    """Cover the pixel centres of (n, 3, 2) pixel-space triangles on a size x size grid."""
    mask = np.zeros((size, size), dtype=bool)
    if not len(points):
        return mask
    low, high = points.min(axis=1), points.max(axis=1)
    x0 = np.clip(np.ceil(low[:, 0] - .5), 0, size).astype(np.int64)
    y0 = np.clip(np.ceil(low[:, 1] - .5), 0, size).astype(np.int64)
    x1 = np.clip(np.floor(high[:, 0] - .5), -1, size - 1).astype(np.int64)
    y1 = np.clip(np.floor(high[:, 1] - .5), -1, size - 1).astype(np.int64)
    a, b, c = points[:, 0], points[:, 1], points[:, 2]
    signed = (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0])
    live = (x1 >= x0) & (y1 >= y0) & (np.abs(signed) > 1e-12)
    small = live & (x1 - x0 < SMALL_TRIANGLE_PX) & (y1 - y0 < SMALL_TRIANGLE_PX)

    def inside(px, py, index):
        # Barycentric test against each triangle's own orientation.
        ax, ay, bx, by, cx, cy = (a[index, 0], a[index, 1], b[index, 0], b[index, 1], c[index, 0], c[index, 1])
        d = signed[index]
        l1 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / d
        l2 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / d
        return (l1 >= 0) & (l2 >= 0) & (l1 + l2 <= 1)

    index = np.nonzero(small)[0]
    if len(index):
        offsets = np.arange(SMALL_TRIANGLE_PX)
        ox, oy = np.meshgrid(offsets, offsets)
        ox, oy = ox.ravel(), oy.ravel()
        for chunk in np.array_split(index, max(1, len(index) // 50000 + 1)):
            px = x0[chunk, None] + ox[None, :]
            py = y0[chunk, None] + oy[None, :]
            within = (px <= x1[chunk, None]) & (py <= y1[chunk, None])
            hit = within & inside(px + .5, py + .5, chunk[:, None])
            mask[py[hit], px[hit]] = True
    for i in np.nonzero(live & ~small)[0]:
        xs, ys = np.meshgrid(np.arange(x0[i], x1[i] + 1), np.arange(y0[i], y1[i] + 1))
        hit = inside(xs + .5, ys + .5, i)
        mask[ys[hit], xs[hit]] = True
    return mask


def silhouettes(levels, centre, radius_cm, distance_cm):
    """Each level's coverage mask per view direction, at its 4K size at this distance.

    Returns (masks[level][view], pixel_area): pixel_area converts a count on these grids
    to 4K pixels (it exceeds 1 only when the grid was capped at MAX_GRID).
    """
    pixel_cm = max(distance_cm, 1.0) / lod_budget.focal_px()
    size = int(math.ceil(2 * radius_cm / pixel_cm)) + 2
    scale = 1.0
    if size > MAX_GRID:
        scale = size / MAX_GRID
        pixel_cm *= scale
        size = MAX_GRID
    masks = [[] for _ in levels]
    for direction in view_directions():
        u, v = _basis(direction)
        for index, level in enumerate(levels):
            relative = level - centre
            points = np.stack((relative @ u, relative @ v), axis=-1) / pixel_cm + size / 2
            masks[index].append(rasterize(points, size))
    return masks, scale * scale


def silhouette_change(fine, coarse, centre, radius_cm, distance_cm):
    """Pixels that flip at this swap (worst view) and the coarse level's coverage range.

    The coverage range spans the views where the fine level covers anything. A view where
    it covers nothing but the coarse level does has no ratio: it is counted in
    appears_from_nothing instead, since reading it as 100% would hide a fill-in. The
    projection is orthographic, so at or nearer than the bounds radius (near=True) the mesh is
    wider than the view's depth and perspective would change the count: read it as rough.
    """
    masks, pixel_area = silhouettes((fine, coarse), centre, radius_cm, distance_cm)
    changed, coverage, appears = [], [], 0
    for fine_mask, coarse_mask in zip(masks[0], masks[1]):
        changed.append(float(np.logical_xor(fine_mask, coarse_mask).sum()) * pixel_area)
        covered, coarse_covered = fine_mask.sum(), coarse_mask.sum()
        if covered:
            coverage.append(float(coarse_covered / covered))
        elif coarse_covered:
            appears += 1
    return dict(changed_px=round(max(changed), 1),
                coverage_min=round(min(coverage), 3) if coverage else None,
                coverage_max=round(max(coverage), 3) if coverage else None,
                appears_from_nothing=appears, near=distance_cm <= radius_cm)


def bounds(levels):
    """The engine's bounds sphere for these levels: box centre, farthest point from it."""
    points = np.concatenate([level.reshape(-1, 3) for level in levels])
    centre = (points.max(axis=0) + points.min(axis=0)) / 2
    return centre, float(np.linalg.norm(points - centre, axis=1).max())


def _closest_points_bary(point, a, b, c):
    """Ericson's closest point from one point (3,) to M triangles (M, 3), returning (dist_sq, u, v, w)."""
    ab, ac, ap = b - a, c - a, point - a
    d1 = np.einsum('ij,ij->i', ab, ap)
    d2 = np.einsum('ij,ij->i', ac, ap)
    bp = point - b
    d3 = np.einsum('ij,ij->i', ab, bp)
    d4 = np.einsum('ij,ij->i', ac, bp)
    cp = point - c
    d5 = np.einsum('ij,ij->i', ab, cp)
    d6 = np.einsum('ij,ij->i', ac, cp)
    vc = d1 * d4 - d3 * d2
    vb = d5 * d2 - d1 * d6
    va = d3 * d6 - d5 * d4

    denom = va + vb + vc
    safe = np.where(np.abs(denom) > 1e-18, denom, 1.0)
    v = np.where(np.abs(denom) > 1e-18, vb / safe, 0.0)
    w = np.where(np.abs(denom) > 1e-18, vc / safe, 0.0)
    u = 1.0 - v - w

    m_bc = (va <= 0) & ((d4 - d3) >= 0) & ((d5 - d6) >= 0)
    den_bc = (d4 - d3) + (d5 - d6)
    t_bc = np.where(np.abs(den_bc) > 1e-18, (d4 - d3) / np.where(np.abs(den_bc) > 1e-18, den_bc, 1.0), 0.0)
    u, v, w = np.where(m_bc, 0.0, u), np.where(m_bc, 1.0 - t_bc, v), np.where(m_bc, t_bc, w)

    m_ac = (vb <= 0) & (d2 >= 0) & (d6 <= 0)
    den_ac = d2 - d6
    t_ac = np.where(np.abs(den_ac) > 1e-18, d2 / np.where(np.abs(den_ac) > 1e-18, den_ac, 1.0), 0.0)
    u, v, w = np.where(m_ac, 1.0 - t_ac, u), np.where(m_ac, 0.0, v), np.where(m_ac, t_ac, w)

    m_c = (d6 >= 0) & (d5 <= d6)
    u, v, w = np.where(m_c, 0.0, u), np.where(m_c, 0.0, v), np.where(m_c, 1.0, w)

    m_ab = (vc <= 0) & (d1 >= 0) & (d3 <= 0)
    den_ab = d1 - d3
    t_ab = np.where(np.abs(den_ab) > 1e-18, d1 / np.where(np.abs(den_ab) > 1e-18, den_ab, 1.0), 0.0)
    u, v, w = np.where(m_ab, 1.0 - t_ab, u), np.where(m_ab, t_ab, v), np.where(m_ab, 0.0, w)

    m_b = (d3 >= 0) & (d4 <= d3)
    u, v, w = np.where(m_b, 0.0, u), np.where(m_b, 1.0, v), np.where(m_b, 0.0, w)

    m_a = (d1 <= 0) & (d2 <= 0)
    u, v, w = np.where(m_a, 1.0, u), np.where(m_a, 0.0, v), np.where(m_a, 0.0, w)

    closest = u[:, None] * a + v[:, None] * b + w[:, None] * c
    delta = closest - point[None, :]
    return np.einsum('ij,ij->i', delta, delta), u, v, w


def _grid_reach(point, centre, low, cell, size, shell):
    reach = math.inf
    for axis in range(3):
        first, last = centre[axis] - (shell - 1), centre[axis] + (shell - 1)
        if first > 0:
            reach = min(reach, float(point[axis] - (low[axis] + first * cell)))
        if last < size[axis] - 1:
            reach = min(reach, float(low[axis] + (last + 1) * cell - point[axis]))
    return reach


def attribute_drift(fine, coarse, fine_uvs=None, coarse_uvs=None, fine_normals=None, coarse_normals=None,
                    samples=AUDIT_SAMPLES, seed=3931, wrap_uv='auto', unsigned_normal=False):
    """P95 UV shift (in cm on the fine surface) and p95 normal angle (degrees) from fine to coarse.

    Samples area-weighted points on fine and compares against nearby triangles on coarse:
    - UV lookup allows a small seam tolerance (up to 2 cm) so slight geometric simplification near a
      multi-island atlas seam does not jump onto the neighbouring island, while genuine stretching
      across faces still reports full shift.
    - When wrap_uv is True, or 'auto' on tiling UVs (spanning outside [0, 1] or UV area > 1.15),
      whole-integer tiling repeats are ignored.
    - Per-triangle Jacobian scaling is clamped to 4x the mesh median so sliver UV triangles do not
      explode, and per-sample shift is capped at half the mesh extent.
    - Normal lookup uses a tighter distance band (up to 0.5 cm) so flipped/collapsed normals are
      not hidden by UV seam tie-breaking. When unsigned_normal is True, front/back flips are ignored.
    """
    has_uv = fine_uvs is not None and coarse_uvs is not None
    has_normal = fine_normals is not None and coarse_normals is not None
    if not has_uv and not has_normal:
        return dict(uv_move_cm=None, normal_deg=None, bad_surface_pct=None)
    fine = triangles(fine)
    coarse = triangles(coarse)
    if has_uv:
        fine_uvs = np.asarray(fine_uvs, dtype=np.float64)
        coarse_uvs = np.asarray(coarse_uvs, dtype=np.float64)
        if fine_uvs.shape != (len(fine), 3, 2) or coarse_uvs.shape != (len(coarse), 3, 2):
            raise ValueError('UV arrays must be (n, 3, 2) matching their triangles')
    if has_normal:
        fine_normals = np.asarray(fine_normals, dtype=np.float64)
        coarse_normals = np.asarray(coarse_normals, dtype=np.float64)
        if fine_normals.shape != (len(fine), 3, 3) or coarse_normals.shape != (len(coarse), 3, 3):
            raise ValueError('normal arrays must be (n, 3, 3) matching their triangles')

    e1, e2 = fine[:, 1] - fine[:, 0], fine[:, 2] - fine[:, 0]
    areas = 0.5 * np.linalg.norm(np.cross(e1, e2), axis=1)
    total = float(areas.sum())
    if total <= 0.0:
        return dict(uv_move_cm=0.0 if has_uv else None, normal_deg=0.0 if has_normal else None,
                    bad_surface_pct=0.0 if has_normal else None)

    cdf = np.cumsum(areas) / total
    rng = np.random.default_rng(seed)
    t_idx = np.clip(np.searchsorted(cdf, rng.random(samples)), 0, len(fine) - 1)
    r1, r2 = rng.random(samples), rng.random(samples)
    flip = (r1 + r2) > 1.0
    r1 = np.where(flip, 1.0 - r1, r1)
    r2 = np.where(flip, 1.0 - r2, r2)
    w0, w1, w2 = 1.0 - r1 - r2, r1, r2

    pts = w0[:, None] * fine[t_idx, 0] + w1[:, None] * fine[t_idx, 1] + w2[:, None] * fine[t_idx, 2]
    do_wrap = False
    if has_uv:
        uvs_f = w0[:, None] * fine_uvs[t_idx, 0] + w1[:, None] * fine_uvs[t_idx, 1] + w2[:, None] * fine_uvs[t_idx, 2]
        du1, du2 = fine_uvs[:, 1] - fine_uvs[:, 0], fine_uvs[:, 2] - fine_uvs[:, 0]
        det = du1[:, 0] * du2[:, 1] - du1[:, 1] * du2[:, 0]
        uv_areas = 0.5 * np.abs(det)
        sin_uv = np.abs(det) / np.maximum(np.linalg.norm(du1, axis=1) * np.linalg.norm(du2, axis=1), 1e-18)
        good_uv = (uv_areas > 1e-10) & (sin_uv >= 0.05) & (areas > 1e-10)
        if np.any(good_uv):
            med_scale = float(np.median(np.sqrt(areas[good_uv] / uv_areas[good_uv])))
        else:
            valid = (uv_areas > 1e-10) & (areas > 1e-10)
            med_scale = float(np.median(np.sqrt(areas[valid] / uv_areas[valid]))) if np.any(valid) else 0.0
        if wrap_uv == 'auto':
            do_wrap = bool(
                fine_uvs[..., 0].min() < -0.05 or fine_uvs[..., 0].max() > 1.05
                or fine_uvs[..., 1].min() < -0.05 or fine_uvs[..., 1].max() > 1.05
                or float(uv_areas.sum()) > 1.15
            )
        else:
            do_wrap = bool(wrap_uv)
    if has_normal:
        nf = w0[:, None] * fine_normals[t_idx, 0] + w1[:, None] * fine_normals[t_idx, 1] + w2[:, None] * fine_normals[t_idx, 2]
        nf_len = np.linalg.norm(nf, axis=1, keepdims=True)
        nf = np.where(nf_len > 1e-12, nf / np.maximum(nf_len, 1e-12), np.array([[0.0, 0.0, 1.0]]))

    ca, cb, cc = coarse[:, 0], coarse[:, 1], coarse[:, 2]
    bmin, bmax = coarse.min(axis=1), coarse.max(axis=1)
    low, high = bmin.min(axis=0), bmax.max(axis=0)
    extent = max(float((high - low).max()), 1.0)
    cell = max(extent / max(2.0, min(20.0, len(coarse) ** (1.0 / 3.0))), extent / 20.0, 1e-3)
    gsize = np.maximum(1, ((high - low) / cell).astype(np.int64) + 1)

    grid = {}
    c0 = np.clip(((bmin - low) / cell).astype(np.int64), 0, gsize - 1)
    c1 = np.clip(((bmax - low) / cell).astype(np.int64), 0, gsize - 1)
    for idx in range(len(coarse)):
        for gx in range(int(c0[idx, 0]), int(c1[idx, 0]) + 1):
            for gy in range(int(c0[idx, 1]), int(c1[idx, 1]) + 1):
                for gz in range(int(c0[idx, 2]), int(c1[idx, 2]) + 1):
                    grid.setdefault((gx, gy, gz), []).append(idx)
    grid = {key: np.asarray(val, dtype=np.int64) for key, val in grid.items()}

    uv_cm = np.zeros(samples, dtype=np.float64) if has_uv else None
    uv_unmeasurable = False
    n_deg = np.zeros(samples, dtype=np.float64) if has_normal else None
    bad_surface = 0
    max_shell = int(gsize.max())
    seam_pad = min(2.0, max(0.5, extent * 0.0075))
    norm_pad = min(0.5, max(0.2, extent * 0.0015))
    query_pad = seam_pad if has_uv else norm_pad
    max_shift_cm = extent * 0.5

    for s in range(samples):
        point = pts[s]
        centre = np.clip(((point - low) / cell).astype(np.int64), 0, gsize - 1)
        cx, cy, cz = int(centre[0]), int(centre[1]), int(centre[2])
        best_d2 = math.inf
        seen = set()
        cand_tris, cand_d2, cand_u, cand_v, cand_w = [], [], [], [], []

        for shell in range(max_shell + 1):
            if best_d2 < math.inf:
                need = math.sqrt(best_d2) + query_pad
                if shell > 1 and need <= (shell - 1) * cell:
                    break
                if shell:
                    reach = _grid_reach(point, (cx, cy, cz), low, cell, gsize, shell)
                    if reach > 0.0 and need <= reach:
                        break
            if shell == 0:
                idxs = grid.get((cx, cy, cz))
                if idxs is None:
                    continue
                seen.update(idxs.tolist())
            else:
                cand = []
                for gx in range(cx - shell, cx + shell + 1):
                    x_face = gx in (cx - shell, cx + shell)
                    for gy in range(cy - shell, cy + shell + 1):
                        if x_face or gy in (cy - shell, cy + shell):
                            zs = range(cz - shell, cz + shell + 1)
                        else:
                            zs = (cz - shell, cz + shell)
                        for gz in zs:
                            arr = grid.get((gx, gy, gz))
                            if arr is not None:
                                cand.append(arr)
                if not cand:
                    continue
                idxs = np.unique(np.concatenate(cand))
                if seen:
                    idxs = np.asarray([int(i) for i in idxs if int(i) not in seen], dtype=np.int64)
                    if not len(idxs):
                        continue
                seen.update(idxs.tolist())

            dx = np.maximum(0.0, np.maximum(bmin[idxs, 0] - point[0], point[0] - bmax[idxs, 0]))
            dy = np.maximum(0.0, np.maximum(bmin[idxs, 1] - point[1], point[1] - bmax[idxs, 1]))
            dz = np.maximum(0.0, np.maximum(bmin[idxs, 2] - point[2], point[2] - bmax[idxs, 2]))
            limit = (math.sqrt(best_d2) + query_pad) ** 2 if best_d2 < math.inf else math.inf
            keep = idxs[(dx * dx + dy * dy + dz * dz) <= limit]
            if not len(keep):
                continue
            d2, u, v, w = _closest_points_bary(point, ca[keep], cb[keep], cc[keep])
            min_d2 = float(d2.min())
            if min_d2 < best_d2:
                best_d2 = min_d2
            lim2 = (math.sqrt(best_d2) + query_pad) ** 2
            mask = d2 <= lim2
            if np.any(mask):
                cand_tris.append(keep[mask])
                cand_d2.append(d2[mask])
                cand_u.append(u[mask])
                cand_v.append(v[mask])
                cand_w.append(w[mask])

        if not cand_tris:
            if has_normal:
                n_deg[s] = 180.0
                bad_surface += 1
            continue
        tris = np.concatenate(cand_tris)
        d2 = np.concatenate(cand_d2)
        u = np.concatenate(cand_u)
        v = np.concatenate(cand_v)
        w = np.concatenate(cand_w)
        dmin = math.sqrt(max(0.0, float(d2.min())))

        if has_uv:
            um = d2 <= (dmin + seam_pad) ** 2
            ut = tris[um]
            c_uvs = u[um, None] * coarse_uvs[ut, 0] + v[um, None] * coarse_uvs[ut, 1] + w[um, None] * coarse_uvs[ut, 2]
            duv_all = c_uvs - uvs_f[s][None, :]
            if do_wrap:
                duv_all = duv_all - np.round(duv_all)
            k = int(np.argmin(np.einsum('ij,ij->i', duv_all, duv_all)))
            duv = duv_all[k]
            ti = t_idx[s]
            if good_uv[ti]:
                dp_du = (du2[ti, 1] * e1[ti] - du1[ti, 1] * e2[ti]) / det[ti]
                dp_dv = (-du2[ti, 0] * e1[ti] + du1[ti, 0] * e2[ti]) / det[ti]
                val = float(np.linalg.norm(duv[0] * dp_du + duv[1] * dp_dv))
                if med_scale > 0.0:
                    val = min(val, float(np.linalg.norm(duv)) * med_scale * 4.0)
            elif med_scale > 0.0:
                val = float(np.linalg.norm(duv)) * med_scale
            else:
                if float(np.linalg.norm(duv)) > 1e-9:
                    uv_unmeasurable = True
                val = 0.0
            uv_cm[s] = min(val, max_shift_cm)

        if has_normal:
            nm = d2 <= (dmin + norm_pad) ** 2
            nt = tris[nm]
            c_ns = (u[nm, None] * coarse_normals[nt, 0] + v[nm, None] * coarse_normals[nt, 1]
                    + w[nm, None] * coarse_normals[nt, 2])
            c_len = np.linalg.norm(c_ns, axis=1, keepdims=True)
            valid = c_len[:, 0] > 1e-12
            if np.any(valid):
                c_unit = c_ns[valid] / c_len[valid]
                dots = np.clip(c_unit @ nf[s], -1.0, 1.0)
                best_dot = float(np.max(np.abs(dots) if unsigned_normal else dots))
                deg = math.degrees(math.acos(best_dot))
                collapsed = False
            else:
                deg = 0.0
                collapsed = True
            n_deg[s] = deg
            if collapsed or dmin > BAD_SURFACE_HOLE_CM or deg >= lod_surface_guard.DEFAULT_MAX_ANGLE_DEG:
                bad_surface += 1

    p95 = min(samples - 1, int(samples * lod_budget.PERCENTILE))
    return dict(
        uv_move_cm=None if (not has_uv or uv_unmeasurable) else float(np.sort(uv_cm)[p95]),
        normal_deg=float(np.sort(n_deg)[p95]) if has_normal else None,
        bad_surface_pct=(100.0 * bad_surface / float(samples)) if has_normal else None)


def analyse_chain(levels, screen_sizes, radius_cm=None, floors=(), budget_px=lod_budget.BUDGET_PX,
                  samples=AUDIT_SAMPLES, uvs=None, normals=None):
    """What each swap of this chain does on screen now, and where the pixel budget puts it.

    levels: LOD0 first. screen_sizes: the engine thresholds, LOD0 first. radius_cm: the
    asset's bounds sphere radius, any bounds extension included (the levels' own when omitted).
    uvs, normals: optional per-level (n, 3, 2) UV0 and (n, 3, 3) normal arrays matching levels.

    Every copy swaps by that radius however it is drawn: a plain component does natively, and
    the plugin matches its instanced components to it (AcInstancedLod, #4285). medium_m is the
    swap at Medium's foliage.LODDistanceScale, which scales instanced copies only (Low halves it).
    """
    levels = [triangles(level) for level in levels]
    if any(not len(level) for level in levels):
        raise ValueError('a LOD level has no triangles')
    if len(screen_sizes) < len(levels):
        raise ValueError('need a screen size per level')
    centre, measured = bounds(levels)
    radius = radius_cm or measured
    as_lists = [level.tolist() for level in levels]
    moves = [lod_budget.surface_move(fine, coarse, samples=samples)
             for fine, coarse in zip(as_lists, as_lists[1:])]
    wanted = lod_budget.swap_distances(moves, floors, budget_px)
    first_area = area(levels[0])
    swaps = []
    for index, (move, target) in enumerate(zip(moves, wanted), start=1):
        now = lod_budget.distance_for_size(radius, screen_sizes[index])
        fine, coarse = levels[index - 1], levels[index]
        fine_uv = uvs[index - 1] if uvs and uvs[index - 1] is not None and uvs[index] is not None else None
        coarse_uv = uvs[index] if fine_uv is not None else None
        fine_n = normals[index - 1] if normals and normals[index - 1] is not None and normals[index] is not None else None
        coarse_n = normals[index] if fine_n is not None else None
        drift = attribute_drift(fine, coarse, fine_uv, coarse_uv, fine_n, coarse_n, samples=samples)
        uv_cm = drift['uv_move_cm']
        norm_deg = drift['normal_deg']
        bad_pct = drift['bad_surface_pct']
        swaps.append(dict(
            level=index, distance_m=round(now / 100, 2),
            medium_m=round(now * MEDIUM_FOLIAGE_SCALE / 100, 2),
            move_cm=round(move, 2), move_px=round(lod_budget.move_px(move, now), 2),
            uv_move_cm=round(uv_cm, 2) if uv_cm is not None else None,
            uv_px=round(lod_budget.move_px(uv_cm, now), 2) if uv_cm is not None else None,
            uv_budget_distance_m=round(lod_budget.distance_for_move(uv_cm, budget_px) / 100, 2) if uv_cm is not None else None,
            normal_deg=round(norm_deg, 1) if norm_deg is not None else None,
            bad_surface_pct=round(bad_pct, 2) if bad_pct is not None else None,
            budget_distance_m=round(target / 100, 2),
            silhouette_now=silhouette_change(fine, coarse, centre, measured, now),
            silhouette_at_budget=silhouette_change(fine, coarse, centre, measured, target)))
    return dict(radius_cm=round(radius, 1), budget_px=budget_px,
                triangles=[int(len(level)) for level in levels],
                area_ratio=[round(area(level) / first_area, 3) if first_area else None for level in levels],
                swaps=swaps)
