"""Procedural temperate hillside buried-relief outcrop composition (#9829).

Places a 3-to-4-member buried-relief stone-and-turf ledge composition solely from
terrain geology (no coordinates, no landblock names): upper-mid even slopes where
SemiBarrenRock (14) emerges through temperate grass, clear of roads, water, buildings,
town/wilderness destinations and scenery, with every skirt vertex verified buried under
the exact ACBK ALIGN_SURFACE runtime transform.
"""

from __future__ import annotations

from functools import lru_cache
import math
import random
import struct

from tools.biome import contracts_v1 as contracts
from tools.biome import family_dressing_format_v1 as fmt
from tools.biome import family_v1 as family
from tools.biome import hillside_outcrop_mesh_v1 as mesh_gen
from tools.biome import production_v1 as production
from tools.biome import volcanic_wall_v1 as volcanic_wall

REVISION = 4
_LAYOUT_SEED_REVISION = 3
DOMAIN = "MattekarTemperateOutcropV1"

MEMBER_SPECIES = tuple(spec.species_key for spec in mesh_gen.MEMBERS)
SEAM_GRASS_SPECIES = "species/short-grass"
SPECIES = (*MEMBER_SPECIES, SEAM_GRASS_SPECIES)

# Grass-growing temperate terrain only: Grassland (1), LushGrass (3) carry the lush
# hillside turf; PatchyGrassland (9), SemiBarrenRock (14) and forestfloor (21) are
# admitted alongside them. Desert (10-12), BarrenRock (0), SedimentaryRock (13),
# Snow/Ice (2, 15, 27), Swamp (4, 23) and Volcanic (6, 25, 26) stay out.
_GRASS_TYPES = frozenset((1, 3))
_ROCK_TYPE = 14
_ALLOWED_TYPES = frozenset((1, 3, 9, 14, 21))
_VOLCANIC_TYPES = frozenset((6, 25, 26))

_MIN_BLOCK_HEIGHT_SPAN_M = 50.0
_MIN_GRASS_SHARE = 0.35
_MIN_ROCK_SHARE = 0.04
_MIN_ALLOWED_SHARE = 0.85

_SLOPE_MIN = 0.33
_SLOPE_MAX = 0.48
_MIN_REL_Z = 0.62
_MIN_ROCK9 = 0.55
_MAX_ROCK9 = 0.88
_MIN_GRASS9 = 0.12
_MAX_GVAR = 0.95

_MEMBER_SLOPE_MIN = 0.24
_MEMBER_SLOPE_MAX = 0.68
_MAX_SKIRT_GAP_CM = -1.5
_MAX_PRE_SINK_SKIRT_CM = 14.0
_MIN_PEAK_GAP_CM = 20.0
_MAX_PEAK_GAP_CM = 55.0
_MAX_SITES_PER_BLOCK = 1
_MIN_SITE_SPACING_CM = 5500.0
_MIN_MEMBER_SPACING_CM = 360.0
_BUILDING_CLEAR_CM = 600.0
_DESTINATION_CLEAR_CM = 1000.0
_MAX_SEAM_TUFTS_PER_MEMBER = 12
_MIN_SEAM_TUFT_SPACING_CM = 90.0

_NUDGE_OFFSETS = (
    (0, 0),
    (150, 0), (-150, 0), (0, 150), (0, -150),
    (300, 0), (-300, 0), (0, 300), (0, -300),
    (250, 250), (-250, 250), (250, -250), (-250, -250),
)


def recipe_section() -> dict[str, object]:
    """Rule parameters bound into family_dressing_v1.recipe_hash()."""
    return {
        "revision": REVISION,
        "layout_seed_revision": _LAYOUT_SEED_REVISION,
        "domain": DOMAIN,
        "members": [
            {
                "asset_name": spec.asset_name,
                "species_key": spec.species_key,
                "u_min": spec.u_min,
                "u_max": spec.u_max,
                "source_member": spec.source_member,
                "scale_xy": spec.scale_xy,
                "peak_cm": spec.peak_cm,
                "mirror_x": spec.mirror_x,
                "nx": spec.nx,
                "ny": spec.ny,
                "pad_down_cm": spec.pad_down_cm,
                "pad_up_cm": spec.pad_up_cm,
                "pad_side_cm": spec.pad_side_cm,
            }
            for spec in mesh_gen.MEMBERS
        ],
        "skirt_depth_cm": mesh_gen.SKIRT_DEPTH_CM,
        "grass_types": sorted(_GRASS_TYPES),
        "rock_type": _ROCK_TYPE,
        "allowed_types": sorted(_ALLOWED_TYPES),
        "volcanic_types": sorted(_VOLCANIC_TYPES),
        "min_block_height_span_m": _MIN_BLOCK_HEIGHT_SPAN_M,
        "min_grass_share": _MIN_GRASS_SHARE,
        "min_rock_share": _MIN_ROCK_SHARE,
        "min_allowed_share": _MIN_ALLOWED_SHARE,
        "slope_range": [_SLOPE_MIN, _SLOPE_MAX],
        "min_rel_z": _MIN_REL_Z,
        "rock9_range": [_MIN_ROCK9, _MAX_ROCK9],
        "min_grass9": _MIN_GRASS9,
        "max_gvar": _MAX_GVAR,
        "member_slope_range": [_MEMBER_SLOPE_MIN, _MEMBER_SLOPE_MAX],
        "max_skirt_gap_cm": _MAX_SKIRT_GAP_CM,
        "max_pre_sink_skirt_cm": _MAX_PRE_SINK_SKIRT_CM,
        "peak_gap_range_cm": [_MIN_PEAK_GAP_CM, _MAX_PEAK_GAP_CM],
        "max_sites_per_block": _MAX_SITES_PER_BLOCK,
        "min_site_spacing_cm": _MIN_SITE_SPACING_CM,
        "min_member_spacing_cm": _MIN_MEMBER_SPACING_CM,
        "building_clear_cm": _BUILDING_CLEAR_CM,
        "destination_clear_cm": _DESTINATION_CLEAR_CM,
        "max_seam_tufts_per_member": _MAX_SEAM_TUFTS_PER_MEMBER,
        "min_seam_tuft_spacing_cm": _MIN_SEAM_TUFT_SPACING_CM,
        "nudge_offsets": [list(o) for o in _NUDGE_OFFSETS],
    }


@lru_cache(maxsize=1)
def _member_shapes():
    """Precompute local tangent-space vertices, skirt indices and seam indices for M0..M3."""
    shapes = []
    for spec in mesh_gen.MEMBERS:
        pts, _ = mesh_gen.build_member_mesh(spec.index)
        skirts = []
        seams = []
        peak_idx = 0
        peak_z = -1e6
        for idx, (_vx, _vy, vz) in enumerate(pts):
            if vz > peak_z:
                peak_z = vz
                peak_idx = idx
            if vz <= mesh_gen.SKIRT_DEPTH_CM + 1.5:
                skirts.append(idx)
            elif -3.0 < vz < 5.0:
                seams.append(idx)
        sk_fast = skirts[::max(1, len(skirts) // 160)]
        body_fast = sorted(set(range(0, len(pts), max(1, len(pts) // 180))) | {peak_idx})
        shapes.append((pts, tuple(skirts), tuple(sk_fast), tuple(body_fast), tuple(seams)))
    return tuple(shapes)


def _exact_acbk_frame(blocks, word: int, lx: int, ly: int):
    block = blocks.get(word)
    if block is None:
        return None
    rx, ry = production._terrain_gradient(block, lx, ly)
    pitch_i16, roll_i16 = production._surface_orientation(rx, ry)
    pitch = math.radians(pitch_i16 * (360.0 / 32768.0))
    roll = math.radians(roll_i16 * (360.0 / 32768.0))
    sl = math.hypot(rx, ry) / 2400.0
    inv_cos = math.sqrt(1.0 + sl * sl)
    z0 = production._position_height(block, lx, ly)
    return z0, pitch, roll, inv_cos, sl


def _fit_member(blocks, word: int, lx: int, ly: int, member: int, scale_mul: float, yaw_deg: float, point_ok):
    if not (700 <= lx < 18500 and 700 <= ly < 18500):
        return None
    frame = _exact_acbk_frame(blocks, word, lx, ly)
    if frame is None:
        return None
    z0, pitch, roll, inv_cos, sl = frame
    if not (_MEMBER_SLOPE_MIN <= sl <= _MEMBER_SLOPE_MAX):
        return None
    yaw_i16 = contracts._turn_i16(-yaw_deg / 360.0)
    yaw_rad = math.radians(-yaw_i16 * (360.0 / 32768.0))
    scale_code = max(1, min(0xFFFF, round(scale_mul * fmt.SCALE_UNIT)))
    scale_q = scale_code / fmt.SCALE_UNIT
    pts, skirts_all, skirts_fast, body_fast, seams = _member_shapes()[member]

    # Fast skirt reject
    sk_max = -1e6
    for i in skirts_fast:
        vx, vy, vz = pts[i]
        dx, dy, dz = volcanic_wall.rotate((vx * scale_q, vy * scale_q, vz * scale_q), pitch, roll, yaw_rad)
        tz = production._wrapped_position_height(blocks, word, round(lx + dx), round(ly - dy))
        if tz is None:
            return None
        gap = (z0 + dz - tz) / inv_cos
        if gap > sk_max:
            sk_max = gap
    if sk_max > _MAX_PRE_SINK_SKIRT_CM:
        return None

    # Exact full-skirt pass over all skirt vertices so zero skirt vertices can protrude
    for i in skirts_all:
        vx, vy, vz = pts[i]
        dx, dy, dz = volcanic_wall.rotate((vx * scale_q, vy * scale_q, vz * scale_q), pitch, roll, yaw_rad)
        tz = production._wrapped_position_height(blocks, word, round(lx + dx), round(ly - dy))
        if tz is None:
            return None
        gap = (z0 + dz - tz) / inv_cos
        if gap > sk_max:
            sk_max = gap
    if sk_max > _MAX_PRE_SINK_SKIRT_CM:
        return None

    extra_sink = max(0.0, sk_max - (-2.0))
    oz = -round(extra_sink * inv_cos)
    z_final = round(z0 + oz)

    # Full skirt + body envelope check
    sk_after = -1e6
    for i in skirts_all:
        vx, vy, vz = pts[i]
        dx, dy, dz = volcanic_wall.rotate((vx * scale_q, vy * scale_q, vz * scale_q), pitch, roll, yaw_rad)
        tz = production._wrapped_position_height(blocks, word, round(lx + dx), round(ly - dy))
        if tz is None:
            return None
        gap = (z_final + dz - tz) / inv_cos
        if gap > sk_after:
            sk_after = gap
    if sk_after > _MAX_SKIRT_GAP_CM:
        return None

    max_gap = -1e6
    for i in body_fast:
        vx, vy, vz = pts[i]
        dx, dy, dz = volcanic_wall.rotate((vx * scale_q, vy * scale_q, vz * scale_q), pitch, roll, yaw_rad)
        px, py_ac = round(lx + dx), round(ly - dy)
        tz = production._wrapped_position_height(blocks, word, px, py_ac)
        if tz is None:
            return None
        gap = (z_final + dz - tz) / inv_cos
        if gap > max_gap:
            max_gap = gap
        if gap > 1.5 and not point_ok(px, py_ac):
            return None
    if not (_MIN_PEAK_GAP_CM <= max_gap <= _MAX_PEAK_GAP_CM):
        return None

    return {
        "member": member,
        "lx": lx,
        "ly": ly,
        "z": z_final,
        "yaw_i16": yaw_i16,
        "yaw_rad": yaw_rad,
        "scale_code": scale_code,
        "scale_q": scale_q,
        "pitch": pitch,
        "roll": roll,
        "inv_cos": inv_cos,
        "max_gap": max_gap,
        "skirt_max": sk_after,
        "seams": seams,
    }


def _block_prefilter(block, control) -> bool:
    if block.flags or family.is_volcanic_study_landblock(block.word):
        return False
    zmin = min(block.heights_cm)
    zmax = max(block.heights_cm)
    if (zmax - zmin) / 100.0 < _MIN_BLOCK_HEIGHT_SPAN_M:
        return False
    vtypes = [((t >> 2) & 0x1F) for t in block.terrain]
    if any(v in _VOLCANIC_TYPES for v in vtypes):
        return False
    if sum(1 for v in vtypes if v == _ROCK_TYPE) < 3 or sum(1 for v in vtypes if v in _GRASS_TYPES) < 20:
        return False
    ent = control.entries.get(block.word)
    if ent is None or ent.kind == 0:
        return False
    indices, _ = control.decode(block.word)
    n = len(indices)
    if n <= 0:
        return False
    g_cnt = sum(1 for v in indices if v in _GRASS_TYPES)
    r_cnt = sum(1 for v in indices if v == _ROCK_TYPE)
    a_cnt = sum(1 for v in indices if v in _ALLOWED_TYPES)
    v_cnt = sum(1 for v in indices if v in _VOLCANIC_TYPES)
    return (
        v_cnt == 0
        and (g_cnt / n) >= _MIN_GRASS_SHARE
        and (r_cnt / n) >= _MIN_ROCK_SHARE
        and (a_cnt / n) >= _MIN_ALLOWED_SHARE
    )


def plan_block_sites(
    block, neighbours, parent_admitted, scenery_mask: int, control,
    destinations: tuple[tuple[int, int], ...] = (),
) -> list[dict]:
    """Return geology-selected hillside outcrop sites for a single landblock (no coordinates)."""
    if not _block_prefilter(block, control):
        return []
    word = block.word
    blocks = dict(neighbours)
    blocks[word] = block
    res = control.resolution
    zmin = min(block.heights_cm)
    zmax = max(block.heights_cm)
    hspan_cm = max(zmax - zmin, 1)
    clear_r2 = _DESTINATION_CLEAR_CM * _DESTINATION_CLEAR_CM
    origin_x = (word >> 8) * fmt.BLOCK_CM
    origin_y = (word & 0xFF) * fmt.BLOCK_CM
    buildings = getattr(parent_admitted, "_buildings", ()) if parent_admitted is not None else ()

    def building_clear(lx: int, ly: int) -> bool:
        if not buildings:
            return True
        ax = origin_x + lx
        ay = origin_y + ly
        for left, bottom, right, top in buildings:
            dx_b = max(left - ax, 0, ax - right)
            dy_b = max(bottom - ay, 0, ay - top)
            if dx_b * dx_b + dy_b * dy_b < _BUILDING_CLEAR_CM * _BUILDING_CLEAR_CM:
                return False
        return True

    def rock_grass_share(lx: int, ly: int):
        tx, ty = lx * res // 19200, ly * res // 19200
        a, bt, bl, rd = production._temperate_control_sample(control, word, tx, ty)
        if rd > 5 or production._coverage_road_masked(control, word, tx, ty):
            return -1.0, -1.0
        if not ((bl == 255 or a in _ALLOWED_TYPES) and (bl == 0 or bt in _ALLOWED_TYPES)):
            return -1.0, -1.0
        if (a == _ROCK_TYPE and bl < 255) or (bt == _ROCK_TYPE and bl > 0):
            if family.volcanic_texel_context(control, word, tx, ty):
                return -1.0, -1.0
        r = (1.0 - bl / 255.0 if a == _ROCK_TYPE else 0.0) + (bl / 255.0 if bt == _ROCK_TYPE else 0.0)
        g = (1.0 - bl / 255.0 if a in _GRASS_TYPES else 0.0) + (bl / 255.0 if bt in _GRASS_TYPES else 0.0)
        return r, g

    def point_ok(lx: int, ly: int) -> bool:
        if not (400 <= lx < 18800 and 400 <= ly < 18800):
            return False
        cell_idx = (ly // 2400) * 8 + (lx // 2400)
        if block.raw_water_mask & (1 << cell_idx):
            return False
        if parent_admitted is not None and not parent_admitted[cell_idx]:
            return False
        if not building_clear(lx, ly):
            return False
        for dx_d, dy_d in destinations:
            ddx, ddy = lx - dx_d, ly - dy_d
            if ddx * ddx + ddy * ddy < clear_r2:
                return False
        sx, sy = lx // 150, ly // 150
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                nx, ny = sx + dx, sy + dy
                if 0 <= nx < 128 and 0 <= ny < 128 and ((scenery_mask >> (ny * 128 + nx)) & 1):
                    return False
        tx, ty = lx * res // 19200, ly * res // 19200
        a, bt, bl, rd = production._temperate_control_sample(control, word, tx, ty)
        if rd > 5 or production._coverage_road_masked(control, word, tx, ty):
            return False
        if not ((bl == 255 or a in _ALLOWED_TYPES) and (bl == 0 or bt in _ALLOWED_TYPES)):
            return False
        if (a == _ROCK_TYPE and bl < 255) or (bt == _ROCK_TYPE and bl > 0):
            if family.volcanic_texel_context(control, word, tx, ty):
                return False
        return True

    candidates = []
    for ly in range(1600, 17600, 400):
        for lx in range(1600, 17600, 400):
            cell_idx = (ly // 2400) * 8 + (lx // 2400)
            if block.raw_water_mask & (1 << cell_idx):
                continue
            if parent_admitted is not None and not parent_admitted[cell_idx]:
                continue
            if not building_clear(lx, ly):
                continue
            if any((lx - dx_d) ** 2 + (ly - dy_d) ** 2 < clear_r2 for dx_d, dy_d in destinations):
                continue
            r0, _ = rock_grass_share(lx, ly)
            if r0 < _MIN_ROCK9:
                continue
            rx, ry = production._terrain_gradient(block, lx, ly)
            sl = math.hypot(rx, ry) / 2400.0
            if not (_SLOPE_MIN <= sl <= _SLOPE_MAX):
                continue
            z = production._position_height(block, lx, ly)
            rel_z = (z - zmin) / hspan_cm
            if rel_z < _MIN_REL_Z:
                continue
            sx0, sy0 = lx // 150, ly // 150
            if any(
                0 <= sx0 + dx < 128 and 0 <= sy0 + dy < 128
                and ((scenery_mask >> ((sy0 + dy) * 128 + (sx0 + dx))) & 1)
                for dy in range(-3, 4) for dx in range(-3, 4)
            ):
                continue
            r_sum = 0.0
            g_sum = 0.0
            open_n = 0
            gvar = 0.0
            bad = False
            for oy in (-600, 0, 600):
                for ox in (-600, 0, 600):
                    rr, gg = rock_grass_share(lx + ox, ly + oy)
                    if rr < 0.0:
                        bad = True
                        break
                    r_sum += rr
                    g_sum += gg
                    rx2, ry2 = production._terrain_gradient(block, lx + ox, ly + oy)
                    sl2 = math.hypot(rx2, ry2) / 2400.0
                    if 0.28 <= sl2 <= 0.62:
                        open_n += 1
                    gvar += math.hypot(rx2 - rx, ry2 - ry) / 2400.0
                if bad:
                    break
            r9 = r_sum / 9.0
            g9 = g_sum / 9.0
            if bad or open_n < 7 or not (_MIN_ROCK9 <= r9 <= _MAX_ROCK9) or g9 < _MIN_GRASS9 or gvar > _MAX_GVAR:
                continue
            edge_fit = 1.0 - abs(r9 - 0.75) / 0.25
            score = edge_fit * 2.5 + rel_z * 3.8 - gvar * 1.1 - abs(sl - 0.38) * 4.5 + open_n * 0.20
            gl = math.hypot(rx, ry)
            candidates.append((score, lx, ly, rx / gl, ry / gl, z / 100.0, sl, r9, gvar))

    if not candidates:
        return []
    candidates.sort(reverse=True)
    seed_bytes = contracts._domain_hash(
        DOMAIN, production.EXPECTED_SOURCE, struct.pack("<II", word, _LAYOUT_SEED_REVISION),
    )
    rng = random.Random(int.from_bytes(seed_bytes[:8], "little"))

    sites = []
    for _score, cx, cy, gx, gy, zm, sl, r9, gvar in candidates[:12]:
        if any(math.hypot(cx - s["cx"], cy - s["cy"]) < _MIN_SITE_SPACING_CM for s in sites):
            continue
        tx, ty = -gy, gx
        contour_yaw_deg = math.degrees(math.atan2(-ty, tx))
        first_hand = 1.0 if rng.random() < 0.5 else -1.0
        placed = []
        for hand in (first_hand, -first_hand):
            # 4-piece broken stepped composition: Primary hero terrace at center, lower
            # stepped shelf offset downhill & laterally, FlankA uphill-right block, FlankB
            # uphill-left block -- staggered in both contour and elevation so pieces never
            # line up into a single stripe.
            flank_order = [1, 2, 3]
            if rng.random() < 0.45:
                flank_order[1], flank_order[2] = flank_order[2], flank_order[1]
            plan = (
                (0, 0.0, 0.0, rng.uniform(0.95, 1.06), contour_yaw_deg + rng.uniform(-12.0, 18.0)),
                (flank_order[2], hand * rng.uniform(230.0, 350.0), -rng.uniform(270.0, 380.0),
                 rng.uniform(0.90, 1.08), contour_yaw_deg + rng.uniform(-18.0, 14.0)),
                (flank_order[0], hand * rng.uniform(540.0, 720.0), rng.uniform(320.0, 520.0),
                 rng.uniform(0.90, 1.08), contour_yaw_deg + rng.uniform(-14.0, 16.0)),
                (flank_order[1], -hand * rng.uniform(460.0, 640.0), rng.uniform(180.0, 380.0),
                 rng.uniform(0.88, 1.08), contour_yaw_deg + rng.uniform(-16.0, 18.0)),
            )
            trial = []
            for mem, along_c, up_c, sc_m, yaw_d in plan:
                bx0 = round(cx + tx * along_c + gx * up_c)
                by0 = round(cy + ty * along_c + gy * up_c)
                hit = None
                for da, du in _NUDGE_OFFSETS:
                    cand_x = round(bx0 + tx * da + gx * du)
                    cand_y = round(by0 + ty * da + gy * du)
                    if any(
                        math.hypot(cand_x - prev["lx"], cand_y - prev["ly"]) < _MIN_MEMBER_SPACING_CM
                        for prev in trial
                    ):
                        continue
                    cand_m = _fit_member(
                        blocks, word, cand_x, cand_y, mem, sc_m, yaw_d, point_ok,
                    )
                    if cand_m is not None:
                        hit = cand_m
                        break
                if hit is not None:
                    trial.append(hit)
                elif mem == 0:
                    break
            if len(trial) > len(placed):
                placed = trial
            if len(placed) == 4:
                break
        if len(placed) >= 3:
            sites.append({
                "cx": cx,
                "cy": cy,
                "z": zm,
                "sl": sl,
                "r9": r9,
                "gvar": gvar,
                "members": placed,
                "point_ok": point_ok,
            })
            if len(sites) >= _MAX_SITES_PER_BLOCK:
                break
    return sites


def block_rows(
    block, neighbours, parent_admitted, scenery_mask: int, control,
    kit_index: int, species_indices: dict[str, int],
    destinations: tuple[tuple[int, int], ...] = (),
) -> tuple[list[tuple], int]:
    """Build ACBK rows for temperate hillside outcrops and their seam grass tufts."""
    sites = plan_block_sites(
        block, neighbours, parent_admitted, scenery_mask, control, destinations=destinations,
    )
    if not sites:
        return [], 0
    word = block.word
    blocks = dict(neighbours)
    blocks[word] = block
    rows: list[tuple] = []
    seam_species_idx = species_indices[SEAM_GRASS_SPECIES]
    shapes = _member_shapes()

    for site_idx, site in enumerate(sites):
        point_ok = site["point_ok"]
        for mem in site["members"]:
            m_idx = mem["member"]
            rows.append((
                kit_index,
                species_indices[MEMBER_SPECIES[m_idx]],
                mem["lx"],
                mem["ly"],
                mem["z"],
                mem["yaw_i16"],
                mem["scale_code"],
            ))
            # Seam tufts along -3 < gap < 5 cm to blend the ledge perimeter into the slope.
            pts = shapes[m_idx][0]
            seam_verts = list(mem["seams"])
            tuft_seed = contracts._domain_hash(
                DOMAIN + "Seam", production.EXPECTED_SOURCE,
                struct.pack("<III", word, site_idx, m_idx),
            )
            tuft_rng = random.Random(int.from_bytes(tuft_seed[:8], "little"))
            tuft_rng.shuffle(seam_verts)
            chosen: list[tuple[int, int]] = []
            sc_q = mem["scale_q"]
            pitch = mem["pitch"]
            roll = mem["roll"]
            yaw_rad = mem["yaw_rad"]
            for vi in seam_verts:
                vx, vy, vz = pts[vi]
                dx, dy, dz = volcanic_wall.rotate((vx * sc_q, vy * sc_q, vz * sc_q), pitch, roll, yaw_rad)
                px = round(mem["lx"] + dx)
                py = round(mem["ly"] - dy)
                if not (400 <= px < 18800 and 400 <= py < 18800):
                    continue
                if any(math.hypot(px - cx0, py - cy0) < _MIN_SEAM_TUFT_SPACING_CM for cx0, cy0 in chosen):
                    continue
                if not point_ok(px, py):
                    continue
                tz = production._wrapped_position_height(blocks, word, px, py)
                if tz is None:
                    continue
                gap = (mem["z"] + dz - tz) / mem["inv_cos"]
                if not (-3.5 < gap < 5.5):
                    continue
                turn = tuft_rng.uniform(-180.0, 180.0)
                size = tuft_rng.uniform(0.35, 0.55)
                tuft_yaw = contracts._turn_i16(-turn / 360.0)
                tuft_scale = max(1, min(0xFFFF, round(size * fmt.SCALE_UNIT)))
                rows.append((
                    kit_index,
                    seam_species_idx,
                    px,
                    py,
                    round(mem["z"] + dz - 2.0),
                    tuft_yaw,
                    tuft_scale,
                ))
                chosen.append((px, py))
                if len(chosen) >= _MAX_SEAM_TUFTS_PER_MEMBER:
                    break
    return rows, len(sites)
