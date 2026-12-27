"""Clean single-sheet hillside outcrop meshes derived from volcanic-fracture-shelf.mesh.json (#9829).

Samples the upper envelope (top surface only) of volcanic-fracture-shelf.mesh.json
shaped by terrain_outcrops.buried_relief, cuts it into four natural angular pieces
(center hero terrace, left stepped block, right stepped block, and mirrored lower
stepped shelf), strips the bottom skin, thin slivers, and low-poly bevel rims, and
rebuilds each piece as a clean single-sheet heightfield:
  - Deep angular grassy/snowy top shelf with stepped corners and wrap-around ends
  - Steep 58-66 deg local (~75-85 deg world) downhill & wrap-around side faces so
    M_AcTerrainSplat (AcTerrainEnhancement.ush) projects crisp 3D triplanar rock
  - Gentle <= 18 deg local uphill merge back into the slope (zero uphill stone rim)
  - Deeply buried -16 cm outer perimeter (zero flat double edge or floating skirts)
"""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass
from functools import lru_cache
import json
import math
from pathlib import Path

from tools.biome import terrain_outcrops as fitting

SOURCE_MESH = Path(__file__).resolve().parents[2] / (
    "ue/SourceArt/Mattekar/Rendition/Biome/R3/VolcanicFractureRelief/"
    "volcanic-fracture-shelf.mesh.json"
)

SKIRT_DEPTH_CM = -16.0


@dataclass(frozen=True)
class PieceSpec:
    index: int
    asset_name: str
    species_key: str
    # Normalized X cut window [u_min, u_max] on the SM_TerrainOutcrop_A9B4 top surface
    u_min: float
    u_max: float
    source_member: int
    scale_xy: float
    peak_cm: float
    mirror_x: bool
    nx: int
    ny: int
    # Local grid padding around the cleaned angular silhouette (cm)
    pad_down_cm: float
    pad_up_cm: float
    pad_side_cm: float


# The four reusable natural pieces cut from SM_TerrainOutcrop_A9B4's own top surface:
# 0: Center hero angular shelf (deep terrace with stepped front corner & wrap-around ends)
# 1: Left angular stepped block (chunky offset shoulder)
# 2: Right angular stepped block (narrower stepped outcrop)
# 3: Mirrored lower stepped shelf (for offset foreground step without repeating Primary)
MEMBERS: tuple[PieceSpec, ...] = (
    PieceSpec(
        index=0,
        asset_name="SM_TerrainOutcropPrimary",
        species_key="species/terrain-outcrop-primary",
        u_min=-0.34,
        u_max=0.45,
        source_member=0,
        scale_xy=0.72,
        peak_cm=50.0,
        mirror_x=False,
        nx=58,
        ny=52,
        pad_down_cm=85.0,
        pad_up_cm=165.0,
        pad_side_cm=95.0,
    ),
    PieceSpec(
        index=1,
        asset_name="SM_TerrainOutcropFlankA",
        species_key="species/terrain-outcrop-flank-a",
        u_min=-1.02,
        u_max=-0.28,
        source_member=0,
        scale_xy=0.72,
        peak_cm=45.0,
        mirror_x=False,
        nx=50,
        ny=48,
        pad_down_cm=85.0,
        pad_up_cm=155.0,
        pad_side_cm=90.0,
    ),
    PieceSpec(
        index=2,
        asset_name="SM_TerrainOutcropFlankB",
        species_key="species/terrain-outcrop-flank-b",
        u_min=0.38,
        u_max=1.02,
        source_member=1,
        scale_xy=0.76,
        peak_cm=42.0,
        mirror_x=False,
        nx=46,
        ny=46,
        pad_down_cm=80.0,
        pad_up_cm=145.0,
        pad_side_cm=85.0,
    ),
    PieceSpec(
        index=3,
        asset_name="SM_TerrainOutcropStep",
        species_key="species/terrain-outcrop-step",
        u_min=-0.34,
        u_max=0.45,
        source_member=1,
        scale_xy=0.56,
        peak_cm=39.0,
        mirror_x=True,
        nx=50,
        ny=46,
        pad_down_cm=80.0,
        pad_up_cm=145.0,
        pad_side_cm=85.0,
    ),
)


def _smoothstep(edge0: float, edge1: float, x: float) -> float:
    t = max(0.0, min(1.0, (x - edge0) / max(edge1 - edge0, 1e-6)))
    return t * t * (3.0 - 2.0 * t)


def _sub_tris(v0, v1, v2):
    def p(i: int, j: int):
        k = 3 - i - j
        return (
            (v0[0] * i + v1[0] * j + v2[0] * k) / 3.0,
            (v0[1] * i + v1[1] * j + v2[1] * k) / 3.0,
            (v0[2] * i + v1[2] * j + v2[2] * k) / 3.0,
        )

    out = []
    for i in range(3):
        for j in range(3 - i):
            out.append((p(i, j), p(i + 1, j), p(i, j + 1)))
            if i + j < 2:
                out.append((p(i + 1, j), p(i + 1, j + 1), p(i, j + 1)))
    return out


@lru_cache(maxsize=2)
def _source_surface_grid(source_member: int):
    """Rasterize the exact upper envelope of buried_relief(SM_VolcanicWallShelf, source_member)."""
    raw = json.loads(SOURCE_MESH.read_text(encoding="ascii"))
    verts = [(x * 400.0, -y * 320.0, z * 85.0) for x, y, z in raw["vertices"]]
    bounds = tuple(
        v for axis in range(3) for v in (
            min(pt[axis] for pt in verts),
            max(pt[axis] for pt in verts),
        )
    )
    tris = []
    for a, b, c in raw["triangles"]:
        for t0, t1, t2 in _sub_tris(verts[a], verts[b], verts[c]):
            s0, g0 = fitting.buried_relief(t0, bounds, source_member)
            s1, g1 = fitting.buried_relief(t1, bounds, source_member)
            s2, g2 = fitting.buried_relief(t2, bounds, source_member)
            tris.append(((s0[0], s0[1], g0), (s1[0], s1[1], g1), (s2[0], s2[1], g2)))

    minx = min(pt[0] for tr in tris for pt in tr)
    maxx = max(pt[0] for tr in tris for pt in tr)
    miny = min(pt[1] for tr in tris for pt in tr)
    maxy = max(pt[1] for tr in tris for pt in tr)
    w, h = 240, 140
    grid = [[-12.0] * w for _ in range(h)]
    for p0, p1, p2 in tris:
        if max(p0[2], p1[2], p2[2]) <= -11.5:
            continue
        ix0 = max(0, int((min(p0[0], p1[0], p2[0]) - minx) / (maxx - minx) * (w - 1)))
        ix1 = min(w - 1, int((max(p0[0], p1[0], p2[0]) - minx) / (maxx - minx) * (w - 1)) + 1)
        iy0 = max(0, int((min(p0[1], p1[1], p2[1]) - miny) / (maxy - miny) * (h - 1)))
        iy1 = min(h - 1, int((max(p0[1], p1[1], p2[1]) - miny) / (maxy - miny) * (h - 1)) + 1)
        den = (p1[1] - p2[1]) * (p0[0] - p2[0]) + (p2[0] - p1[0]) * (p0[1] - p2[1])
        if abs(den) < 1e-6:
            continue
        for iy in range(iy0, iy1 + 1):
            py = miny + iy / (h - 1) * (maxy - miny)
            for ix in range(ix0, ix1 + 1):
                px = minx + ix / (w - 1) * (maxx - minx)
                w0 = ((p1[1] - p2[1]) * (px - p2[0]) + (p2[0] - p1[0]) * (py - p2[1])) / den
                w1 = ((p2[1] - p0[1]) * (px - p2[0]) + (p0[0] - p2[0]) * (py - p2[1])) / den
                w2 = 1.0 - w0 - w1
                if w0 >= -1e-4 and w1 >= -1e-4 and w2 >= -1e-4:
                    z = w0 * p0[2] + w1 * p1[2] + w2 * p2[2]
                    if z > grid[iy][ix]:
                        grid[iy][ix] = z
    return grid, minx, maxx, miny, maxy, w, h


def _morph_erode(mask: list[list[bool]], radius: int) -> list[list[bool]]:
    h, w = len(mask), len(mask[0])
    out = [[False] * w for _ in range(h)]
    r2 = radius * radius
    offsets = [(dx, dy) for dy in range(-radius, radius + 1) for dx in range(-radius, radius + 1) if dx * dx + dy * dy <= r2]
    for y in range(h):
        for x in range(w):
            if not mask[y][x]:
                continue
            ok = True
            for dx, dy in offsets:
                nx, ny = x + dx, y + dy
                if not (0 <= nx < w and 0 <= ny < h) or not mask[ny][nx]:
                    ok = False
                    break
            out[y][x] = ok
    return out


def _morph_dilate(mask: list[list[bool]], radius: int) -> list[list[bool]]:
    h, w = len(mask), len(mask[0])
    out = [[False] * w for _ in range(h)]
    r2 = radius * radius
    offsets = [(dx, dy) for dy in range(-radius, radius + 1) for dx in range(-radius, radius + 1) if dx * dx + dy * dy <= r2]
    for y in range(h):
        for x in range(w):
            if not mask[y][x]:
                continue
            for dx, dy in offsets:
                nx, ny = x + dx, y + dy
                if 0 <= nx < w and 0 <= ny < h:
                    out[ny][nx] = True
    return out


def _largest_component(mask: list[list[bool]]) -> list[list[bool]]:
    h, w = len(mask), len(mask[0])
    vis = [[False] * w for _ in range(h)]
    best: list[tuple[int, int]] = []
    for y in range(h):
        for x in range(w):
            if not mask[y][x] or vis[y][x]:
                continue
            q = deque([(x, y)])
            vis[y][x] = True
            comp = []
            while q:
                cx, cy = q.popleft()
                comp.append((cx, cy))
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = cx + dx, cy + dy
                    if 0 <= nx < w and 0 <= ny < h and mask[ny][nx] and not vis[ny][nx]:
                        vis[ny][nx] = True
                        q.append((nx, ny))
            if len(comp) > len(best):
                best = comp
    out = [[False] * w for _ in range(h)]
    for x, y in best:
        out[y][x] = True
    return out


@lru_cache(maxsize=8)
def _build_piece_field(member_index: int):
    """Extract, clean, and shape one natural piece from SM_TerrainOutcrop_A9B4's top surface."""
    spec = MEMBERS[member_index]
    src_grid, minx, maxx, miny, maxy, sw, sh = _source_surface_grid(spec.source_member)
    cx_src = 0.5 * (minx + maxx)
    hx_src = 0.5 * (maxx - minx)
    cell_x_cm = (maxx - minx) / (sw - 1) * spec.scale_xy
    cell_y_cm = (maxy - miny) / (sh - 1) * spec.scale_xy

    # Cut the piece's u-window with an organic angled cut line (not a straight vertical knife edge!)
    # and build the solid shelf mask (z > 10 cm drops thin slivers & bevel rims).
    raw_mask = [[False] * sw for _ in range(sh)]
    for iy in range(sh):
        vy_frac = iy / float(sh - 1)
        # Gentle organic diagonal angle at cut boundaries so pieces have natural faceted corners
        cut_shift_l = 0.14 * (vy_frac - 0.35) + 0.04 * math.sin(vy_frac * 9.0 + spec.index * 1.3)
        cut_shift_r = -0.14 * (vy_frac - 0.35) + 0.04 * math.cos(vy_frac * 8.0 + spec.index * 2.1)
        u_lo = spec.u_min + (cut_shift_l if spec.u_min > -0.95 else 0.0)
        u_hi = spec.u_max + (cut_shift_r if spec.u_max < 0.95 else 0.0)
        for ix in range(sw):
            px = minx + ix / (sw - 1) * (maxx - minx)
            u = (px - cx_src) / hx_src
            if u_lo <= u <= u_hi and src_grid[iy][ix] > 10.0:
                raw_mask[iy][ix] = True

    # Morphological opening (radius ~34 cm) removes bent-twig projections & narrow bevel slivers
    erode_r = max(3, round(34.0 / max(cell_x_cm, cell_y_cm)))
    opened = _morph_dilate(_morph_erode(raw_mask, erode_r), erode_r)
    clean_mask = _largest_component(opened)

    # Bounding box of cleaned solid angular shelf in scaled cm
    xs_cm = []
    ys_cm = []
    raw_max_z = 1.0
    for iy in range(sh):
        py_cm = (miny + iy / (sh - 1) * (maxy - miny)) * spec.scale_xy
        for ix in range(sw):
            if clean_mask[iy][ix]:
                px_cm = (minx + ix / (sw - 1) * (maxx - minx)) * spec.scale_xy
                xs_cm.append(px_cm)
                ys_cm.append(py_cm)
                raw_max_z = max(raw_max_z, src_grid[iy][ix])
    if not xs_cm:
        raise RuntimeError(f"Piece {spec.asset_name} produced empty cleaned mask")

    mid_x = 0.5 * (min(xs_cm) + max(xs_cm))
    mid_y = 0.5 * (min(ys_cm) + max(ys_cm))
    shelf_min_x = min(xs_cm) - mid_x
    shelf_max_x = max(xs_cm) - mid_x
    shelf_min_y = min(ys_cm) - mid_y
    shelf_max_y = max(ys_cm) - mid_y

    grid_min_x = shelf_min_x - spec.pad_side_cm
    grid_max_x = shelf_max_x + spec.pad_side_cm
    grid_min_y = shelf_min_y - spec.pad_down_cm
    grid_max_y = shelf_max_y + spec.pad_up_cm

    # Collect boundary points of clean_mask in centered local cm (optionally mirrored in X)
    # plus their unit outward normal so we know downhill/wrap-around vs uphill-back edges!
    boundary_pts: list[tuple[float, float, float, float, float]] = []
    # Also compute a smooth interior shelf height grid from the real source top surface
    interior_pts: list[tuple[float, float, float]] = []
    for iy in range(1, sh - 1):
        py = (miny + iy / (sh - 1) * (maxy - miny)) * spec.scale_xy - mid_y
        for ix in range(1, sw - 1):
            if not clean_mask[iy][ix]:
                continue
            px = (minx + ix / (sw - 1) * (maxx - minx)) * spec.scale_xy - mid_x
            if spec.mirror_x:
                px = -px
            # Scaled top height from today's source mesh
            z_src = src_grid[iy][ix] * (spec.peak_cm / raw_max_z)
            interior_pts.append((px, py, z_src))
            # Check if 4-neighbor is outside -> boundary cell
            if not (clean_mask[iy - 1][ix] and clean_mask[iy + 1][ix] and clean_mask[iy][ix - 1] and clean_mask[iy][ix + 1]):
                # Estimate smooth outward normal from 5x5 neighborhood
                onx, ony = 0.0, 0.0
                for dy in range(-2, 3):
                    for dx in range(-2, 3):
                        nx0, ny0 = ix + dx, iy + dy
                        if not (0 <= nx0 < sw and 0 <= ny0 < sh) or not clean_mask[ny0][nx0]:
                            onx += dx * (-1.0 if spec.mirror_x else 1.0)
                            ony += dy
                ol = max(math.hypot(onx, ony), 1e-4)
                boundary_pts.append((px, py, onx / ol, ony / ol, z_src))

    # Build the clean single-sheet output grid (nx x ny)
    nx, ny = spec.nx, spec.ny
    z_grid = [[SKIRT_DEPTH_CM] * nx for _ in range(ny)]

    def sample_clean_and_height(lx: float, ly: float) -> tuple[bool, float]:
        sx = (-lx if spec.mirror_x else lx) + mid_x
        sy = ly + mid_y
        fx = (sx / spec.scale_xy - minx) / (maxx - minx) * (sw - 1)
        fy = (sy / spec.scale_xy - miny) / (maxy - miny) * (sh - 1)
        ix0 = int(math.floor(fx))
        iy0 = int(math.floor(fy))
        if not (0 <= ix0 < sw - 1 and 0 <= iy0 < sh - 1):
            return False, SKIRT_DEPTH_CM
        inside = clean_mask[round(fy)][round(fx)]
        tx = fx - ix0
        ty = fy - iy0
        z00 = src_grid[iy0][ix0]
        z10 = src_grid[iy0][ix0 + 1]
        z01 = src_grid[iy0 + 1][ix0]
        z11 = src_grid[iy0 + 1][ix0 + 1]
        zb = (z00 * (1.0 - tx) + z10 * tx) * (1.0 - ty) + (z01 * (1.0 - tx) + z11 * tx) * ty
        return inside, zb * (spec.peak_cm / raw_max_z)

    # Pre-check height range along Y for gentle shelf terrace leveling
    shelf_span_y = max(shelf_max_y - shelf_min_y, 100.0)

    for iy in range(ny):
        ly = grid_min_y + iy / float(ny - 1) * (grid_max_y - grid_min_y)
        for ix in range(nx):
            lx = grid_min_x + ix / float(nx - 1) * (grid_max_x - grid_min_x)
            if ix == 0 or ix == nx - 1 or iy == 0 or iy == ny - 1:
                z_grid[iy][ix] = SKIRT_DEPTH_CM
                continue

            inside, z_src = sample_clean_and_height(lx, ly)
            # Nearest boundary point gives signed distance; inverse-distance weighted average
            # over nearby boundary cells gives a C-smooth outward normal (zero Voronoi kinks!).
            best_d2 = 1e12
            b_z = spec.peak_cm * 0.75
            w_sum = 0.0
            wnx = 0.0
            wny = 0.0
            for bx, by, onx, ony, bz in boundary_pts:
                d2 = (lx - bx) * (lx - bx) + (ly - by) * (ly - by)
                if d2 < best_d2:
                    best_d2 = d2
                    b_z = bz
                if d2 < 2500.0:
                    w = 1.0 / (d2 + 120.0)
                    w_sum += w
                    wnx += w * onx
                    wny += w * ony
            if w_sum > 1e-6:
                ol = max(math.hypot(wnx, wny), 1e-4)
                b_nx, b_ny = wnx / ol, wny / ol
            else:
                b_nx, b_ny = 0.0, -1.0
            dist = math.sqrt(best_d2)
            sdist = dist if inside else -dist

            # Uphill factor: 0 on downhill & front-corner wrap-around faces, 1 on rear flanks & uphill back.
            # Side-facing edges (b_ny >= -0.25) start softening earlier in y_up_frac so wrap-around rock
            # faces turn cleanly around the front corners and taper into grass/snow instead of running
            # uphill as vertical side walls or horns!
            y_up_frac = max(0.0, min(1.0, (ly - shelf_min_y) / shelf_span_y))
            side_fade = _smoothstep(-0.25, 0.25, b_ny) * _smoothstep(0.22, 0.58, y_up_frac)
            uphill_w = max(
                _smoothstep(0.08, 0.52, b_ny),
                _smoothstep(0.42, 0.80, y_up_frac),
                side_fade,
            )

            # Broad terrace height: starts from today's exact source top surface height along the
            # angular downhill lip & front corners, then tilts gently like a near-horizontal terrace
            # whose height above the ~18 deg hillside naturally tapers right to 0 at the uphill back!
            base_shelf_z = max(z_src if inside else b_z, spec.peak_cm * 0.58)
            uphill_taper = 1.0 - _smoothstep(0.24, 0.92, y_up_frac)
            terrace_z = base_shelf_z * (0.02 + 1.00 * uphill_taper)
            crag = (
                2.2
                * uphill_taper
                * math.sin(lx * 0.029 + ly * 0.021 + spec.index * 1.7)
                * math.cos(lx * 0.047 - ly * 0.033)
            )
            terrace_z = min(spec.peak_cm + 1.0, terrace_z + crag)

            # Continuous face run:
            # - Downhill & front-corner wrap-around (uphill_w = 0): crisp 30 cm run -> 62-68 deg local
            #   (~82 deg world) so M_AcTerrainSplat projects 100% crisp 3D triplanar rock to -16 cm!
            # - Rear flanks & uphill back (uphill_w -> 1): wide gentle ramp -> <= 15 deg local,
            #   where terrace_z is already tapering to 0 -> invisible grass/snow merge, zero horns!
            lip_in = 10.0 + 20.0 * uphill_w
            face_run = 30.0 + 115.0 * (uphill_w * uphill_w)
            t = (lip_in - sdist) / (lip_in + face_run)
            if t <= 0.0:
                z = terrace_z
            elif t >= 1.08:
                z = SKIRT_DEPTH_CM
            else:
                drop = _smoothstep(0.0, 1.0, t)
                strata = (
                    2.0 * (1.0 - uphill_w) * uphill_taper
                    * math.sin(t * 7.0 + lx * 0.022)
                    * math.sin(min(1.0, t) * math.pi)
                )
                skirt_blend = _smoothstep(0.48, 1.08, t) * (1.0 - uphill_w) + drop * uphill_w
                z = terrace_z * (1.0 - drop) + SKIRT_DEPTH_CM * skirt_blend + strata

            # Guarantee outer perimeter ring sits strictly at SKIRT_DEPTH_CM
            ex = min(ix / float(nx - 1), (nx - 1 - ix) / float(nx - 1))
            ey = min(iy / float(ny - 1), (ny - 1 - iy) / float(ny - 1))
            env = _smoothstep(0.0, 0.06, min(ex, ey))
            z_grid[iy][ix] = max(SKIRT_DEPTH_CM, min(spec.peak_cm + 2.0, SKIRT_DEPTH_CM + (z - SKIRT_DEPTH_CM) * env))

    # Eliminate any steep uphill-facing interior creases ONLY inside the interior shelf (never on
    # outside skirt cells, so the left/right boundaries can never be dragged uphill into horns!).
    dx_cm = (grid_max_x - grid_min_x) / (nx - 1)
    dy_cm = (grid_max_y - grid_min_y) / (ny - 1)
    max_up_drop = 0.28 * dy_cm
    for ix in range(1, nx - 1):
        for iy in range(1, ny - 2):
            if z_grid[iy][ix] > 1.0 and z_grid[iy - 1][ix] > 4.0 and z_grid[iy][ix] < z_grid[iy - 1][ix] - max_up_drop:
                top_margin = (ny - 1 - iy) / float(ny - 1)
                if top_margin > 0.14:
                    z_grid[iy][ix] = z_grid[iy - 1][ix] - max_up_drop

    # One gentle smoothing pass ONLY on interior grassy top shelf cells (leaves steep rock faces crisp!)
    smoothed = [row[:] for row in z_grid]
    for iy in range(2, ny - 2):
        for ix in range(2, nx - 2):
            zx = (z_grid[iy][ix + 1] - z_grid[iy][ix - 1]) / (2.0 * dx_cm)
            zy = (z_grid[iy + 1][ix] - z_grid[iy - 1][ix]) / (2.0 * dy_cm)
            if math.hypot(zx, zy) < 0.45 and z_grid[iy][ix] > 4.0:
                avg = (
                    z_grid[iy][ix] * 4.0
                    + z_grid[iy][ix - 1] + z_grid[iy][ix + 1]
                    + z_grid[iy - 1][ix] + z_grid[iy + 1][ix]
                ) / 8.0
                smoothed[iy][ix] = avg

    return smoothed, grid_min_x, grid_max_x, grid_min_y, grid_max_y, nx, ny


def piece_bounds(member_index: int) -> tuple[float, float, float, float]:
    _, min_x, max_x, min_y, max_y, _, _ = _build_piece_field(member_index)
    return min_x, max_x, min_y, max_y


def height_at(spec: PieceSpec, x: float, y: float) -> float:
    """Bilinear sample of the cleaned single-sheet piece height Z (cm) at local (x, y) cm."""
    z_grid, min_x, max_x, min_y, max_y, nx, ny = _build_piece_field(spec.index)
    if x < min_x or x > max_x or y < min_y or y > max_y:
        return SKIRT_DEPTH_CM
    fx = (x - min_x) / max(max_x - min_x, 1e-6) * (nx - 1)
    fy = (y - min_y) / max(max_y - min_y, 1e-6) * (ny - 1)
    ix0 = min(nx - 2, max(0, int(math.floor(fx))))
    iy0 = min(ny - 2, max(0, int(math.floor(fy))))
    tx = fx - ix0
    ty = fy - iy0
    z00 = z_grid[iy0][ix0]
    z10 = z_grid[iy0][ix0 + 1]
    z01 = z_grid[iy0 + 1][ix0]
    z11 = z_grid[iy0 + 1][ix0 + 1]
    return (z00 * (1.0 - tx) + z10 * tx) * (1.0 - ty) + (z01 * (1.0 - tx) + z11 * tx) * ty


@lru_cache(maxsize=8)
def build_member_mesh(member_index: int) -> tuple[tuple[tuple[float, float, float], ...], tuple[tuple[int, int, int], ...]]:
    """Build single-sheet (vertices, triangles) for member_index in local tangent space (cm)."""
    z_grid, min_x, max_x, min_y, max_y, nx, ny = _build_piece_field(member_index)
    verts: list[tuple[float, float, float]] = []
    for iy in range(ny):
        y = min_y + iy / float(ny - 1) * (max_y - min_y)
        for ix in range(nx):
            x = min_x + ix / float(nx - 1) * (max_x - min_x)
            verts.append((x, y, z_grid[iy][ix]))

    tris: list[tuple[int, int, int]] = []
    for iy in range(ny - 1):
        row0 = iy * nx
        row1 = (iy + 1) * nx
        for ix in range(nx - 1):
            a = row0 + ix
            b = row0 + ix + 1
            c = row1 + ix
            d = row1 + ix + 1
            if (ix + iy) & 1:
                tris.append((a, c, b))
                tris.append((b, c, d))
            else:
                tris.append((a, c, d))
                tris.append((a, d, b))
    return tuple(verts), tuple(tris)
