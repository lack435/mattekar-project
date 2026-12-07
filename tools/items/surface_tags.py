"""Which retail surface each triangle of a Remastered item stands in for (numpy only; the Blender scripts run it).

The payload records it per triangle (mattekar-authored-item-4), so the game knows which generated parts are the
crystal, the glowing stone or the steel: it draws a translucent retail surface's parts with the Remastered crystal
material, glows a luminous one's, and recolours each part only from its own retail surface. A gem the fit added
keeps the surface of the crystal it replaces; every other triangle takes the retail surface nearest its centre, the
rule the fit's brightness and metallic passes use (blender_bake._retail_parts), leaving out the surfaces gems
replaced so a setting round a gem is never mistaken for the crystal.
"""
import numpy as np

_CHUNK = 64


def _closest_distances(points, a, b, c):
    """Squared distance from each point (P, 3) to each triangle (T, 3) as a (P, T) array (Ericson's closest point
    on a triangle, region by region)."""
    p = points[:, None, :]
    ab, ac, ap = b - a, c - a, p - a
    d1, d2 = np.einsum('tk,ptk->pt', ab, ap), np.einsum('tk,ptk->pt', ac, ap)
    bp = p - b
    d3, d4 = np.einsum('tk,ptk->pt', ab, bp), np.einsum('tk,ptk->pt', ac, bp)
    cp = p - c
    d5, d6 = np.einsum('tk,ptk->pt', ab, cp), np.einsum('tk,ptk->pt', ac, cp)
    va = d3 * d6 - d5 * d4
    vb = d5 * d2 - d1 * d6
    vc = d1 * d4 - d3 * d2
    with np.errstate(divide='ignore', invalid='ignore'):
        denom = va + vb + vc
        v = np.where(denom != 0, vb / denom, 0.0)
        w = np.where(denom != 0, vc / denom, 0.0)
        closest = a + ab * v[..., None] + ac * w[..., None]
        on_ab = a + ab * np.where(d1 - d3 != 0, d1 / (d1 - d3), 0.0)[..., None]
        on_ac = a + ac * np.where(d2 - d6 != 0, d2 / (d2 - d6), 0.0)[..., None]
        bc = c - b
        on_bc = b + bc * np.where((d4 - d3) + (d5 - d6) != 0, (d4 - d3) / ((d4 - d3) + (d5 - d6)), 0.0)[..., None]
    # Ericson's tests in his order; the first that holds wins, so they are applied last to first.
    regions = [
        (d1 <= 0) & (d2 <= 0), (d3 >= 0) & (d4 <= d3), (vc <= 0) & (d1 >= 0) & (d3 <= 0),
        (d6 >= 0) & (d5 <= d6), (vb <= 0) & (d2 >= 0) & (d6 <= 0),
        (va <= 0) & ((d4 - d3) >= 0) & ((d5 - d6) >= 0),
    ]
    choices = [np.broadcast_to(a, closest.shape), np.broadcast_to(b, closest.shape), on_ab,
               np.broadcast_to(c, closest.shape), on_ac, on_bc]
    for region, choice in reversed(list(zip(regions, choices))):
        closest = np.where(region[..., None], choice, closest)
    return ((closest - p) ** 2).sum(-1)


def nearest_surfaces(points, triangles, surfaces):
    """The surface of the triangle nearest each point. points (P, 3); triangles (T, 3, 3); surfaces (T,)."""
    points = np.asarray(points, dtype=np.float64).reshape(-1, 3)
    triangles = np.asarray(triangles, dtype=np.float64).reshape(-1, 3, 3)
    surfaces = np.asarray(surfaces)
    out = np.zeros(len(points), dtype=np.int64)
    a, b, c = triangles[:, 0], triangles[:, 1], triangles[:, 2]
    for start in range(0, len(points), _CHUNK):
        distances = _closest_distances(points[start:start + _CHUNK], a, b, c)
        out[start:start + _CHUNK] = surfaces[distances.argmin(axis=1)]
    return out


def tag(centres, retail_triangles, retail_surfaces, gems=None):
    """Each triangle's retail surface: its gem's surface where gems (per triangle, 0 for none) names one, else the
    surface nearest its centre among the retail surfaces no gem replaced (all of them if gems replaced every one).
    centres (N, 3) and retail_triangles (T, 3, 3) are in one frame; retail_surfaces (T,) are surface ids."""
    centres = np.asarray(centres, dtype=np.float64).reshape(-1, 3)
    retail_surfaces = np.asarray(retail_surfaces, dtype=np.int64)
    gems = np.zeros(len(centres), dtype=np.int64) if gems is None else np.asarray(gems, dtype=np.int64)
    if len(gems) != len(centres):
        raise ValueError(f'{len(gems)} gem tags for {len(centres)} triangles')
    if not len(retail_surfaces):
        raise ValueError('the retail Setup has no triangles to tag against')
    replaced = set(gems.tolist()) - {0}
    unknown = replaced - set(retail_surfaces.tolist())
    if unknown:
        raise ValueError(f'gems name surfaces the retail Setup does not draw: {sorted(hex(s) for s in unknown)}')
    keep = ~np.isin(retail_surfaces, list(replaced))
    if not keep.any():
        keep[:] = True
    out = gems.copy()
    plain = gems == 0
    if plain.any():
        out[plain] = nearest_surfaces(centres[plain], np.asarray(retail_triangles)[keep], retail_surfaces[keep])
    return out


def payload_centres(lod):
    """The centre of each triangle of a payload LOD ({'vertices', 'indices'}), in the payload's UE frame."""
    vertices = np.asarray(lod['vertices'], dtype=np.float64)[:, :3]
    corners = vertices[np.asarray(lod['indices'], dtype=np.int64).reshape(-1, 3)]
    return corners.mean(axis=1)


def payload_gems(lod):
    """An item-3 LOD's gem surface per triangle (0 elsewhere); all zero for a LOD without gems."""
    out = np.zeros(len(lod['indices']) // 3, dtype=np.int64)
    for gem in lod.get('gems', []):
        out[np.asarray(gem['triangles'], dtype=np.int64)] = int(gem['surface'], 16)
    return out
