"""Recognize and fit the hive's timber-bridge hall in the install-local export."""

import math
import runpy
import zlib

from tools.world_art import audition_olthoi_room, olthoi_patch_fit as fit, olthoi_room_kit as kit
from tools.world_art import olthoi_spine_fit as spine, survey_olthoi_room as survey
from tools.world_art import olthoi_bridge_floor
from ue.Tools import dungeon_lod_budget as budget

SOURCE = kit.SOURCE / "IncunabulaBridge"
SIDE = 0x080004C8
# Authored spans in metres from the closed pier, viewed in the hall's deck plane.
# B is a timber crossing, S an open-sided basin, A open air, L a solid landing.
DECK = {
    (0, 0): "L",
    (0, 10): "B",
    (0, 20): "L",
    (0, 30): "S",
    (10, 0): "B",
    (10, 20): "L",
    (10, 30): "S",
    (20, 0): "L",
    (20, 20): "B",
    (20, 30): "A",
    (20, 40): "S",
    (30, 0): "B",
    (30, 20): "L",
    (30, 30): "B",
    (30, 40): "L",
    (40, 0): "L",
    (40, 10): "L",
}
FORKS = (
    ((0, 0), ((10, 0), (0, 10)), ((20, 0), (0, 20)), True),
    ((30, 20), ((30, 30), (20, 20)), ((30, 40), (10, 20)), False),
    ((40, 0), ((30, 0), (40, 10)), (None, (40, 10)), True),
)
MATERIALS = {
    "floor": kit.WIDE + "M_floor",
    "platform_chitin": kit.WIDE + "M_chitin",
    "platform_stripe": kit.WIDE + "M_floor_light",
    "wall": kit.WIDE + "M_wall",
    "spine_ramp_wall_scutes": kit.WIDE + "M_wall",
    "spine_ramp_underlip": kit.WIDE + "M_chitin",
    "spine_ramp_return": kit.WIDE + "M_chitin",
    "spine_junction_feeder": kit.WIDE + "M_canopy_spine",
    "spine_hall_spine": kit.WIDE + "M_canopy_spine",
    "spine_hall_rim": kit.WIDE + "M_chitin",
    "spine_ramp_mantle": kit.ROOT + "OlthoiAcidBasin/M_chitin",
    "spine_ramp_hood": kit.ROOT + "IncunabulaBridge/M_GillBack",
    "spine_ramp_lamella": kit.ROOT + "IncunabulaBridge/M_GillFace",
    "spine_crown": kit.WIDE + "M_canopy_spine",
}


def connected(data, seed):
    blocks, bindings, boxes, patches, portals = data
    block = blocks[seed >> 16]
    room = [seed]
    seen = {seed}

    def wide(cell, polygon):
        bounds = boxes[bindings[cell][0]].get(polygon)
        return bounds and max(bounds[1][i] - bounds[0][i] for i in (0, 1)) >= 9.5

    for cell in room:
        for polygon, other in portals.get(cell, ()):
            if other in seen or other not in block or not wide(cell, polygon):
                continue
            if not any(back == cell and wide(other, p) for p, back in portals.get(other, ())):
                continue
            shape, slots = bindings[other]
            if any(slots[p[0]] not in (fit.WALL, fit.GROUND, fit.ROOF, SIDE) for p in patches[shape]):
                continue
            seen.add(other)
            room.append(other)
    return room


def match(data, room, seed, axes):
    blocks, bindings, _, patches, _ = data
    block = blocks[seed >> 16]
    origin = block[seed]["position"]
    grid = {}
    for cell in room:
        position = block[cell]["position"]
        dx, dy, dz = (v - b for v, b in zip(position, origin))
        relative = (dx * axes[0][0] - dy * axes[0][1], dx * axes[1][0] - dy * axes[1][1], dz)
        x, y, h = key = tuple(round(v) for v in relative)
        role = DECK.get((x, y))
        if not role or key in grid or math.dist(relative, key) > 0.025:
            return None
        if h == 6:
            expected = {fit.ROOF}
        elif h == -6 and role != "L":
            expected = {fit.GROUND} if role == "A" else {fit.GROUND, fit.WALL}
        elif h == 0:
            expected = {"A": set(), "S": {SIDE}, "B": {SIDE}, "L": {fit.GROUND, fit.WALL}}[role]
        else:
            return None
        shape, slots = bindings[cell]
        if {slots[p[0]] for p in patches[shape]} != expected:
            return None
        if bool(block[cell].get("timber_bridge")) != (h == 0 and role == "B"):
            return None
        grid[key] = cell
    required = sum(2 if role == "L" else 3 for role in DECK.values())
    return grid if len(grid) == required else None


def halls(data):
    for block in data[0].values():
        timber = {c for c, r in block.items() if r.get("timber_bridge")}
        if len(timber) < 5:
            continue
        seeds = {n for c in timber for _, n in data[4].get(c, ()) if n in block}
        seen = set()
        for seed in sorted(seeds):
            if seed in seen or sum(n in timber for _, n in data[4].get(seed, ())) != 2:
                continue
            room = connected(data, seed)
            for x, y in ((1, 0), (0, 1), (-1, 0), (0, -1)):
                axes = ((x, y), (-y, x))
                grid = match(data, room, seed, axes)
                if grid:
                    seen.update(room)
                    yield room, grid, axes
                    break


def owners_for(data, room, grid, axes, shapes, hall):
    rows = {}
    for row in survey.measured_rows(data, set(room), set(room)):
        finishes = {face[0] for face in row["faces"]}
        kind = "roof" if finishes == {fit.ROOF} else "span" if SIDE in finishes else "landing"
        rows[int(row["cell"], 0)] = dict(row, kind=kind)
    sample = audition_olthoi_room.height_sampler()
    owners, carriers = {}, {}
    for origin, arms, returns, pier in FORKS:
        seed = grid[*origin, 0]
        spans = [grid[*xy, 0] for xy in arms]
        lids = {grid[*xy, 0]: grid[*xy, 6] for xy in (origin, *arms, *filter(None, returns))}
        pits = {grid[*xy, 0]: grid[*xy, -6] for xy in arms if DECK[xy] == "B"}
        ends = {arm: grid[*xy, 0] for arm, xy in zip(spans, returns) if xy is not None}
        needed = {*lids, *lids.values(), *pits.values()}
        # The two closed piers need a full upright face on both arms. On
        # the open junction the corresponding sides must stay open.
        directions = [
            spine.unit(spine.subtract(shapes["pos"](rows[c]), shapes["pos"](rows[seed]))) for c in spans
        ]
        for arm, cell in enumerate(spans):
            row = rows[cell]
            mapped = dict(row, surfaces=[hex(fit.WALL) if int(s, 0) == SIDE else s for s in row["surfaces"]])
            supports = any(
                p["role"] == "wall"
                and fit.area(p["outline"]) > 590000
                and fit.dot(
                    (p["world_normal"][0], -p["world_normal"][1], p["world_normal"][2]), directions[1 - arm]
                )
                < -0.99
                for p in fit.describe([mapped])
            )
            if pier and not supports:
                raise ValueError("Missing inside face of the bridge pier")
            if not pier and len(row["faces"]) != 1:
                raise ValueError("Expected an open-sided crossing")
        for left, right in (
            [(seed, c) for c in spans] + list(lids.items()) + list(pits.items()) + list(ends.items())
        ):
            if left != right and any(
                not any(n == b for _, n in data[4].get(a, ())) for a, b in ((left, right), (right, left))
            ):
                raise ValueError("Disconnected gill support")
        fitted = shapes["fit_fork"](
            {c: rows[c] for c in sorted(needed)}, seed, spans, lids, pits, ends, pier, carriers, sample
        )
        if owners.keys() & fitted.keys():
            raise ValueError("Bridge assemblies overlap")
        owners.update(fitted)
    fresh = rows.keys() - owners.keys()
    owners.update({c: dict(rows[c], groups={}, sanctuary_canopy=True) for c in sorted(fresh)})
    shapes["skin"](owners, rows, shapes["pos"](rows[grid[0, 0, 0]]), sample, only=fresh)
    hall["dress"](
        owners,
        rows,
        carriers,
        shapes["path"],
        shapes["organ"],
        shapes["WORLD"],
        shapes["form"]["section"],
        grid,
        axes,
    )
    olthoi_bridge_floor.dress(SOURCE, owners, grid, axes, shapes["form"]["curve"])
    return owners


def pack(owner, groups, body, cache):
    record = dict(
        pieces=kit.saved_pieces(owner, groups),
        lights=kit.lights(owner, groups),
        whole_room=False,
        replace_source=False,
    )
    if "junction_emitter" in owner:
        record["pieces"] = [
            p for p in record["pieces"] if p["name"] not in ("Gills2_shell", "Gills2_membrane")
        ]
        aim = spine.subtract(owner["junction_aim"], owner["junction_emitter"])
        pitch = math.degrees(math.atan2(aim[2], math.hypot(*aim[:2])))
        yaw = math.degrees(math.atan2(aim[1], aim[0]))
        for lamp in record["lights"][:2]:
            lamp.update(position=owner["junction_emitter"], colour=(0.77, 0.43, 0.52))
            if lamp.get("spot"):
                lamp.update(
                    rotation=(max(-90.0, pitch - 7.0), yaw, 0),
                    power=310.0,
                    radius=1040.0,
                    inner=28.0,
                    outer=56.0,
                    length=92.0,
                    source=27.0,
                    indirect=0.65,
                )
            else:
                lamp.update(power=154.0, radius=370.0, source=31.0, specular=0.8)
    geometry = owner["groups"] | {"spine_" + k: v for k, v in owner.get("spines", {}).items()}
    for name, levels in geometry.items():
        raw = cache.encode_levels(levels)
        compressed = zlib.compress(raw)
        plan = owner.get("spine_lods", {}).get(name.removeprefix("spine_"))
        if plan:
            swaps = plan["swaps_cm"]
        elif name in ("spine_ramp_mantle", "spine_ramp_hood", "spine_ramp_lamella", "platform_chitin", "platform_stripe"):
            swaps = cache.lod_plan(levels)
        else:
            # All levels cover the same plane, bounded by the sculpted relief.
            swaps = budget.swap_distances([40.0 if "scutes" in name else 12.0] * 3)
        piece = dict(
            name=name,
            material=MATERIALS[name],
            offset=len(body),
            size=len(compressed),
            raw_size=len(raw),
            swaps_cm=swaps,
            structure=name in ("wall", "floor"),
        )
        if name == "spine_ramp_lamella":
            piece["parameters"] = dict(VeinGlow=1.15, VeinTint=[1.0, 0.51, 0.59])
        if name == "platform_stripe":
            piece["no_shadow"] = True
        record["pieces"].append(piece)
        body.extend(compressed)
    return record


def add_rooms(data, cells, records, body, groups):
    from tools.world_art import olthoi_wide_room_cache as cache

    for room, grid, axes in halls(data):
        if any(str(c) in cells for c in room):
            continue
        shapes = runpy.run_path(str(SOURCE / "fit_bridge.py"))
        hall = runpy.run_path(str(SOURCE / "bridge_hall.py"))
        try:
            owners = owners_for(data, room, grid, axes, shapes, hall)
        except ValueError as error:
            print("BRIDGE_HALL_SKIP", hex(grid[0, 0, 0]), str(error), flush=True)
            continue
        for cell, owner in owners.items():
            record = pack(owner, groups, body, cache)
            if not (record["pieces"] or record["lights"]):
                continue
            cells[str(cell)] = dict(
                data[0][cell >> 16][cell],
                record=len(records),
                surfaces=data[1][cell][1],
                neighbors=sorted(n & 65535 for _, n in data[4][cell]),
            )
            cells[str(cell)].pop("timber_bridge", None)
            records.append(record)
        print("BRIDGE_HALL_MATCH", hex(grid[0, 0, 0]), len(room), "bays", flush=True)
