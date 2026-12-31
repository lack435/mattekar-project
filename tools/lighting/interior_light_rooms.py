"""The interior light pass's retail data model (#3091, split out in #4019): building copies and
their cells from the runtime exports, the terrain under them, rooms joined from cell portals and
measured from their faces (floor, ceiling and headroom shares, walls, ledges, the shell's roof), and
the per-copy facts a proposal is judged on (below grade, natural, furniture, the lights a copy
already has, its openings). interior_light_pass re-exports every name here."""
from __future__ import annotations

import collections
import math
import struct
from dataclasses import dataclass, field
from pathlib import Path

from tools.lighting import building_cells
from tools.lighting import prefab_light_inventory as inventory
from tools.lighting import prefab_light_slots as slots
from tools.lighting import prefab_markup as markup

# A downward face this steep is ceiling: an attic's sloped roof covers its room too.
CEILING_MAX_NZ = -0.3
TERRAIN_CELL_M = 24.0
# A face facing up at least this much is a ledge (Room.ledges): a wall light keeps clear space over it.
LEDGE_MIN_NZ = 0.5


# A wall opening this narrow, in a wall, is a doorway: what lies behind it is a room of its own to the eye,
# though group_rooms joins it (one floor level). A wider one, or one with no wall beside it, is open floor.
DOORWAY_MAX_CM = 300.0
DOORWAY_WALL_M2 = 1.0
# A lamp this near lights the floor it has free sight of (lit_share), and a chamber with this share of its
# floor lit needs no lamp of its own: an alcove beside a lamp.
LAMP_REACH_CM = 700.0
LIT_CHAMBER_SHARE = 0.9


# --- inputs ----------------------------------------------------------------------------------------

@dataclass
class Copy:
    """One building copy: a landblock's surface cells sharing one frame."""
    word: int
    position: tuple
    rotation: tuple
    cells: dict = field(default_factory=dict)      # full cell id -> shape
    statics: dict = field(default_factory=dict)    # full cell id -> [(model, position, rotation)]
    surfaces: dict = field(default_factory=dict)   # full cell id -> [surface id]

    @property
    def family(self) -> int:
        return next(iter(self.cells.values())) >> 16


def read_cells(path: Path):
    """read_envcells' rows plus each cell's surfaces: (word, index, shape, position, rotation (w, x, y,
    z), seen outside, statics, surfaces)."""
    data = path.read_bytes()
    magic, version, count = struct.unpack_from("<4sII", data)
    if magic != b"ACEC" or version != 5:
        raise ValueError(f"{path.name}: not an ACEC v5 EnvCell export")
    for i in range(count):
        word, size, offset, _ = struct.unpack_from("<HIQB", data, 12 + 15 * i)
        for _ in range(size):
            cell = struct.unpack_from("<HI7fHHB", data, offset)
            offset += 39
            statics = []
            for j in range(cell[9]):
                record = struct.unpack_from("<II8f", data, offset + 40 * j)
                statics.append((record[1], record[2:5], record[5:9]))
            offset += 40 * cell[9] + 2 * cell[10]
            count_surfaces = struct.unpack_from("<H", data, offset)[0]
            surfaces = list(struct.unpack_from(f"<{count_surfaces}I", data, offset + 2))
            offset += 2 + 4 * count_surfaces
            yield word, cell[0], cell[1], cell[2:5], cell[5:9], bool(cell[11]), statics, surfaces


def load_copies(assets: Path) -> list[Copy]:
    contained = inventory.read_object_cells(assets / "landblock_objects.bin", assets / "landblock_object_cells.bin")
    copies: dict[tuple, Copy] = {}
    for word, index, shape, position, rotation, seen, statics, surfaces in read_cells(assets / "landblock_envcells.bin"):
        if not seen:
            continue
        key = (word, tuple(round(v, 2) for v in position), tuple(round(v, 4) for v in rotation))
        copy = copies.setdefault(key, Copy(word, tuple(position), tuple(rotation)))
        cell = (word << 16) | index
        copy.cells[cell] = shape
        copy.statics[cell] = list(statics) + contained.get(cell, [])
        copy.surfaces[cell] = surfaces
    # A copy mixing environments is not one family's building (one in the world): leave it out.
    return [c for c in copies.values() if len({shape >> 16 for shape in c.cells.values()}) == 1]


class Terrain:
    """terrain_world.bin heights: 9 x 9 vertices 24 m apart per landblock, bilinear between them."""

    def __init__(self, path: Path):
        data = path.read_bytes()
        magic, version, dim, _cell, count, height_count = struct.unpack_from("<4sIHfII", data, 0)
        if magic != b"ACTW" or version != 1 or dim != 9 or height_count != 256:
            raise ValueError(f"{path.name}: not an ACTW v1 terrain export")
        self.table = struct.unpack_from("<256f", data, 22)
        self.blocks = {}
        start = 22 + 256 * 4
        for index in range(count):
            offset = start + index * 245
            x, y = struct.unpack_from("<BB", data, offset)
            self.blocks[(x << 8) | y] = data[offset + 2:offset + 83]

    def height(self, word: int, x: float, y: float) -> float | None:
        heights = self.blocks.get(word)
        if heights is None:
            return None
        fx, fy = min(max(x / TERRAIN_CELL_M, 0.0), 7.999), min(max(y / TERRAIN_CELL_M, 0.0), 7.999)
        ix, iy = int(fx), int(fy)
        tx, ty = fx - ix, fy - iy
        h = lambda i, j: self.table[heights[i * 9 + j]]  # noqa: E731 -- column-major x * 9 + y
        return ((h(ix, iy) * (1 - tx) + h(ix + 1, iy) * tx) * (1 - ty) +
                (h(ix, iy + 1) * (1 - tx) + h(ix + 1, iy + 1) * tx) * ty)


def landblock_point(copy: Copy, local_cm) -> tuple:
    """A prefab-local UE cm point back in landblock-local AC metres (prefab_local's inverse)."""
    x, y, z = local_cm[0] / 100.0, -local_cm[1] / 100.0, local_cm[2] / 100.0
    rx, ry, rz = building_cells._rotate(copy.rotation, (x, y, z))
    return (copy.position[0] + rx, copy.position[1] + ry, copy.position[2] + rz)


# --- rooms -----------------------------------------------------------------------------------------

@dataclass
class Room:
    family: int
    shapes: tuple
    floor_z: float = 0.0
    area_m2: float = 0.0
    centroid: tuple = (0.0, 0.0)
    ceiling_share: float = 0.0
    walls: list = field(default_factory=list)
    floor_triangles: list = field(default_factory=list)
    ceiling_triangles: list = field(default_factory=list)
    # Every near-vertical face over the main floor: the fallback mounts when no standing wall serves.
    wall_triangles: list = field(default_factory=list)
    # Every face of the room's cells and the voids above it: a wall light must fit among them.
    faces: list = field(default_factory=list)
    # The upward-facing faces of the building's shell: its outside roof. Retail cells often stand
    # taller than the roof drawn over them, so a light fitting the cell can still poke out of it.
    roofs: list = field(default_factory=list)
    # Every face of the building (its cells and shell) facing up at least LEDGE_MIN_NZ: a floor, a
    # slope, a ramp, a step or a ledge, its own or a neighbouring cell's. A wall light keeps clear
    # space over them (clear_below).
    ledges: list = field(default_factory=list)
    # The share of the main floor with headroom (no surface lower than recipe headroom_cm above it):
    # the floor that counts toward the room's light count, so an attic's low eaves add none.
    headroom_share: float = 1.0
    # A cave (recipe caves): its wall torches are held from the rock (_host_rock).
    rock: bool = False
    # Its name's first word: "chamber" for a part of a joined room that has its own lights (chambers).
    part: str = "room"

    @property
    def name(self) -> str:
        return f"{self.part}-{min(self.shapes) & 0xFFFF:04X}"


def _main_floor(triangles) -> float | None:
    floors = markup.floors_of(triangles)
    return floors[0]["z_cm"] if floors and floors[0]["area_m2"] >= 1.0 else None


def group_rooms(family: int, copies: list[Copy], cell_records: dict, shape_triangles, same_level_cm: float) -> list[Room]:
    """The family's shapes joined across wall portals between cells of one copy whose main floors are
    on one level; a floor link (stairs, a ceiling opening) never joins."""
    shapes = sorted({shape for copy in copies for shape in copy.cells.values()})
    parent = {shape: shape for shape in shapes}

    def find(shape):
        while parent[shape] != shape:
            parent[shape] = parent[parent[shape]]
            shape = parent[shape]
        return shape

    levels = {shape: _main_floor(shape_triangles(shape)) for shape in shapes}
    for copy in copies:
        for cell, shape in copy.cells.items():
            record = cell_records.get(cell)
            for portal in (record or {}).get("portals", ()):
                if portal["outside"] or "vertices" not in portal:
                    continue
                other = (copy.word << 16) | int(portal["other_cell"], 16)
                other_shape = copy.cells.get(other)
                if other_shape is None or markup._opening(portal, "", [])["kind"] == "floor_link":
                    continue
                a, b = levels[shape], levels[other_shape]
                if a is not None and b is not None and abs(a - b) <= same_level_cm:
                    parent[find(shape)] = find(other_shape)
    groups: dict[int, list] = collections.defaultdict(list)
    for shape in shapes:
        groups[find(shape)].append(shape)
    return [Room(family, tuple(sorted(group))) for group in groups.values()]


def _triangle_contains(points, x, y) -> bool:
    (ax, ay, _), (bx, by, _), (cx, cy, _) = points
    d1 = (x - bx) * (ay - by) - (ax - bx) * (y - by)
    d2 = (x - cx) * (by - cy) - (bx - cx) * (y - cy)
    d3 = (x - ax) * (cy - ay) - (cx - ax) * (y - ay)
    return not ((d1 < 0 or d2 < 0 or d3 < 0) and (d1 > 0 or d2 > 0 or d3 > 0))


# A face this close to vertical is a wall: it roofs nothing.
ROOF_MIN_ABS_NZ = 0.05
# A shell face facing up at least this much is its outside roof (a steep gable's included).
ROOF_MIN_NZ = 0.3
SKY_SAMPLE_CM = 50.0


def _wall_beside(points, triangles) -> float:
    """The area of the cell's own wall standing in an opening's plane."""
    (ax, ay, _), (bx, by, _) = max(((p, q) for p in points for q in points), key=lambda e: math.dist(e[0][:2], e[1][:2]))
    length = math.dist((ax, ay), (bx, by))
    if length <= 0:
        return 0.0
    nx, ny = -(by - ay) / length, (bx - ax) / length
    d = nx * ax + ny * ay
    return sum(markup._area_m2(face) for face, normal in triangles
               if abs(normal[2]) <= markup.WALL_MAX_NZ and abs(normal[0] * nx + normal[1] * ny) > 0.95
               and all(abs(p[0] * nx + p[1] * ny - d) < 8.0 for p in face))


def chambers(room: Room, copies: list[Copy], cell_records: dict, shape_triangles, recipe: dict) -> list[tuple]:
    """The room's shapes parted at its doorways, each part with floor enough for a light of its own
    (recipe minimum_floor_m2); the parts of a room without a doorway are the room."""
    parent = {shape: shape for shape in room.shapes}

    def find(shape):
        while parent[shape] != shape:
            shape = parent[shape]
        return shape

    for copy in copies:
        for cell, shape in copy.cells.items():
            if shape not in parent:
                continue
            for portal in (cell_records.get(cell) or {}).get("portals", ()):
                if portal["outside"] or "vertices" not in portal:
                    continue
                other = copy.cells.get((copy.word << 16) | int(portal["other_cell"], 16))
                if other not in parent or find(other) == find(shape):
                    continue
                opening = markup._opening(portal, "", [])
                if opening["kind"] == "floor_link":
                    continue
                points = [(x * 100.0, -y * 100.0, z * 100.0) for x, y, z in portal["vertices"]]
                if opening["width_cm"] <= DOORWAY_MAX_CM and max(
                        _wall_beside(points, shape_triangles(shape)), _wall_beside(points, shape_triangles(other))) >= DOORWAY_WALL_M2:
                    continue
                parent[find(shape)] = find(other)
    parts = collections.defaultdict(list)
    for shape in room.shapes:
        parts[find(shape)].append(shape)
    return sorted(tuple(sorted(part)) for part in parts.values()
                  if sum(markup._area_m2(face) for shape in part for face, normal in shape_triangles(shape)
                         if normal[2] >= markup.FLOOR_MIN_NZ) >= recipe["minimum_floor_m2"])


def in_cells(shapes, shape_triangles, point) -> bool:
    """The point stands over one of the shapes' floors, or inside its bounds where it has no floor there."""
    x, y, z = point
    for shape in shapes:
        triangles = shape_triangles(shape)
        corners = [p for face, _normal in triangles for p in face]
        if not corners or not min(p[2] for p in corners) - 1.0 <= z <= max(p[2] for p in corners) + 1.0:
            continue
        if any(_triangle_contains(face, x, y) for face, normal in triangles if normal[2] >= markup.FLOOR_MIN_NZ):
            return True
    return False


def _blocks(face, start, end) -> bool:
    """The face stands between the two points, clear of the end (a lamp's own wall)."""
    a, b, c = face
    d = [end[i] - start[i] for i in range(3)]
    e1, e2, s = ([p[i] - a[i] for i in range(3)] for p in (b, c, start))

    def cross(u, v):
        return (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])

    p, q = cross(d, e2), cross(s, e1)
    determinant = sum(map(lambda x, y: x * y, e1, p))
    if abs(determinant) < 1e-9:
        return False
    u, v, along = (sum(map(lambda x, y: x * y, m, n)) / determinant for m, n in ((s, p), (d, q), (e2, q)))
    return u >= 0 and v >= 0 and u + v <= 1 and 0 < along * math.dist(start, end) < math.dist(start, end) - 15.0


def lit_share(shapes, room: Room, shape_triangles, lights: list) -> float:
    """The share of the shapes' floor that one of the lights reaches in free sight past the room's own faces."""
    walls = [face for shape in room.shapes for face, _normal in shape_triangles(shape)]
    total = lit = 0.0
    for shape in shapes:
        for face, normal in shape_triangles(shape):
            if normal[2] < markup.FLOOR_MIN_NZ:
                continue
            area = markup._area_m2(face)
            eye = tuple(sum(p[i] for p in face) / 3 + (120.0 if i == 2 else 0.0) for i in range(3))
            total += area
            lit += area * any(math.dist(eye, light) < LAMP_REACH_CM and not any(_blocks(wall, eye, light) for wall in walls)
                              for light in lights)
    return lit / total if total else 1.0


def open_above(room: Room, copies: list[Copy], cell_records: dict, shape_triangles) -> list[int]:
    """The floorless cells (a roof void, a vault, a stair shaft) the room opens into through ceiling
    openings, followed up through one another: a cottage's room is often open to its rafters, whose
    faces belong to the void cell above, not to the room's own cells. A cell with a floor of its own
    is a room (an upstairs), never a ceiling."""
    found = set()
    for copy in holders(room, copies):
        frontier = [cell for cell, shape in copy.cells.items() if shape in room.shapes]
        seen = set(frontier)
        while frontier:
            cell = frontier.pop()
            for portal in (cell_records.get(cell) or {}).get("portals", ()):
                if portal["outside"] or "vertices" not in portal:
                    continue
                other_cell = (copy.word << 16) | int(portal["other_cell"], 16)
                other = copy.cells.get(other_cell)
                if (other is None or other_cell in seen or other in room.shapes
                        or markup._opening(portal, "", [])["kind"] != "floor_link"
                        or _main_floor(shape_triangles(other)) is not None):
                    continue
                seen.add(other_cell)
                found.add(other)
                frontier.append(other_cell)
    return sorted(found)


# A building's shell (a LandblockInfo.Buildings placement: ACPL v2 source kind 0, the top two
# bits of its placement id) stands at exactly its cells' frame.
SHELL_FRAME_M = 0.05


def shells_of(records, copies: list[Copy], has_mesh) -> dict[tuple, list[int]]:
    """Per copy (landblock, frame position), the models of the building shells standing at its
    frame: the shell's roof, not any cell, covers many a room (a hall's cells often stop at its
    walls). Its mesh is then in the copy's prefab-local frame as it is."""
    frames = collections.defaultdict(list)
    for copy in copies:
        frames[copy.word].append(copy)
    found = collections.defaultdict(list)
    for word, placement, model, position, rotation in records:
        if placement >> 30 != 0 or word not in frames or not has_mesh(model):
            continue
        for copy in frames[word]:
            if (math.dist(position, copy.position) <= SHELL_FRAME_M and
                    abs(sum(a * b for a, b in zip(rotation, copy.rotation))) >= 0.9999):
                found[(copy.word, copy.position)].append(model)
    return found


def floor_samples(room: Room) -> set:
    """Points on the room's main floor every SKY_SAMPLE_CM (each once, though it lies on a shared
    edge); a floor narrower than that lattice falls back to its triangles' centroids."""
    samples = set()
    for floor, _normal in room.floor_triangles:
        for i in range(math.floor(min(p[0] for p in floor) / SKY_SAMPLE_CM), math.ceil(max(p[0] for p in floor) / SKY_SAMPLE_CM)):
            for j in range(math.floor(min(p[1] for p in floor) / SKY_SAMPLE_CM), math.ceil(max(p[1] for p in floor) / SKY_SAMPLE_CM)):
                x, y = (i + 0.5) * SKY_SAMPLE_CM, (j + 0.5) * SKY_SAMPLE_CM
                if _triangle_contains(floor, x, y):
                    samples.add((x, y))
    if not samples:
        samples = {(sum(p[0] for p in floor) / 3, sum(p[1] for p in floor) / 3) for floor, _normal in room.floor_triangles}
    return samples


def _clear_share(room: Room, building, band) -> float:
    """The share of the room's floor (sampled every SKY_SAMPLE_CM) with none of the building's
    surfaces over it at a height in band(x, y) = [low, high). Any surface counts, whatever its
    slope or cell."""
    buckets = collections.defaultdict(list)
    for points, normal in building:
        if abs(normal[2]) < ROOF_MIN_ABS_NZ:
            continue
        for gx in range(int(min(p[0] for p in points) // 100), int(max(p[0] for p in points) // 100) + 1):
            for gy in range(int(min(p[1] for p in points) // 100), int(max(p[1] for p in points) // 100) + 1):
                buckets[(gx, gy)].append(points)
    samples = floor_samples(room)

    def clear(x: float, y: float) -> bool:
        low, high = band(x, y)
        return not any(_triangle_contains(face, x, y) and low <= _height_at(face, x, y) < high
                       for face in buckets[(int(x // 100), int(y // 100))])

    return sum(clear(x, y) for x, y in samples) / len(samples) if samples else 0.0


def sky_share(room: Room, building, clearance_cm: float) -> float:
    """The share of the room's floor with none of the building's surfaces at least clearance_cm
    above it: open to the sky. A steep A-frame, a stair shaft's top or an upstairs floor roofs the spot."""
    top = room.floor_z + clearance_cm
    return _clear_share(room, building, lambda x, y: (top, math.inf))


# A surface this close above the floor is the floor itself (or a step on it), not a low ceiling.
HEADROOM_FLOOR_CM = 10.0


def headroom_share(room: Room, building, headroom_cm: float) -> float:
    """The share of the room's floor a person stands up on: nothing of the building lower than
    headroom_cm above it (an attic's eaves, a stair's underside). Each spot is measured from its
    own floor face, so a dais within the room's level is floor, not an obstruction over it."""

    def band(x: float, y: float) -> tuple:
        z = next((_height_at(t[0], x, y) for t in room.floor_triangles if _triangle_contains(t[0], x, y)), room.floor_z)
        return z + HEADROOM_FLOOR_CM, z + headroom_cm

    return _clear_share(room, building, band)


def shell_underside(shell) -> list:
    """The shell's faces facing down at its lowest level: the bottom of the house, seen only from below."""
    if not shell:
        return []
    low = min(p[2] for points, _normal in shell for p in points)
    return [t for t in shell if t[1][2] <= -0.9 and all(abs(p[2] - low) <= 1.0 for p in t[0])]


def measure_room(room: Room, triangles, recipe: dict, overhead=(), building=None, shell=()) -> None:
    """The room's main floor (level, area, a centroid on it), its ceiling share, headroom share and
    standing walls. overhead is the faces of the cells open_above finds: a hanging light hangs from
    them too. building is every face of the building's cells and shell (default: the room's and
    overhead's); the ceiling share is the part of the floor something in the building roofs. shell
    is the shell models' faces alone: their upward ones are the roof every light must stay under."""
    room.faces = list(triangles) + list(overhead)
    room.roofs = [t for t in shell if t[1][2] >= ROOF_MIN_NZ]
    floors = markup.floors_of(triangles)
    if not floors:
        return
    room.floor_z = floors[0]["z_cm"]
    level = recipe["same_level_cm"]
    room.floor_triangles = [t for t in triangles if t[1][2] >= markup.FLOOR_MIN_NZ
                            and abs(sum(p[2] for p in t[0]) / 3 - room.floor_z) <= level]
    area = sum(markup._area_m2(t[0]) for t in room.floor_triangles)
    room.area_m2 = round(area, 2)
    if area <= 0:
        return
    cx = sum(markup._area_m2(t[0]) * sum(p[0] for p in t[0]) / 3 for t in room.floor_triangles) / area
    cy = sum(markup._area_m2(t[0]) * sum(p[1] for p in t[0]) / 3 for t in room.floor_triangles) / area
    # The area centroid of an L-shaped room can fall outside it: take the floor's nearest point.
    nearest = min(room.floor_triangles, key=lambda t: math.dist((cx, cy), (sum(p[0] for p in t[0]) / 3, sum(p[1] for p in t[0]) / 3)))
    room.centroid = (cx, cy) if _triangle_contains(nearest[0], cx, cy) else (
        sum(p[0] for p in nearest[0]) / 3, sum(p[1] for p in nearest[0]) / 3)
    clearance = recipe["walls"]["min_height_cm"]
    room.ceiling_triangles = [t for t in list(triangles) + list(overhead)
                              if t[1][2] <= CEILING_MAX_NZ and sum(p[2] for p in t[0]) / 3 > room.floor_z + clearance]
    everything = list(triangles) + list(overhead) if building is None else building
    # The main floor is a ledge too: every kit stands high enough (its min_height_cm) to clear it.
    room.ledges = [t for t in everything if t[1][2] >= LEDGE_MIN_NZ]
    room.ceiling_share = round(1.0 - sky_share(room, everything, clearance), 2)
    # The shell's underside (the bottom of the house, facing down at its lowest level) is no ceiling
    # anyone stands under: a room sunk below it keeps its headroom (#3655).
    underside = {id(t) for t in shell_underside(shell)}
    room.headroom_share = round(headroom_share(room, [t for t in everything if id(t) not in underside], recipe["headroom_cm"]), 2)
    room.walls = [w for w in markup.walls_of(triangles, floors)
                  if abs(w["z"][0] - room.floor_z) <= level and w["z"][1] - w["z"][0] >= recipe["walls"]["min_height_cm"]]
    room.wall_triangles = [t for t in triangles if abs(t[1][2]) <= markup.WALL_MAX_NZ
                           and min(p[2] for p in t[0]) < room.floor_z + 200.0 and max(p[2] for p in t[0]) > room.floor_z + 100.0]


def _height_at(points, x: float, y: float) -> float:
    """The triangle's plane height at (x, y): a sloped roof is higher at the ridge than at its eave."""
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = points
    nx = (by - ay) * (cz - az) - (bz - az) * (cy - ay)
    ny = (bz - az) * (cx - ax) - (bx - ax) * (cz - az)
    nz = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)
    return az - (nx * (x - ax) + ny * (y - ay)) / nz if nz else min(az, bz, cz)


def ceiling_above(room: Room, x: float, y: float) -> float | None:
    """The lowest ceiling face over (x, y), at its height there."""
    heights = [_height_at(t[0], x, y) for t in room.ceiling_triangles if _triangle_contains(t[0], x, y)]
    return min(heights) if heights else None


# --- per-copy facts --------------------------------------------------------------------------------

def holders(room: Room, copies: list[Copy]) -> list[Copy]:
    return [c for c in copies if any(shape in room.shapes for shape in c.cells.values())]


def below_grade(room: Room, copies: list[Copy], terrain: Terrain, margin_m: float) -> bool:
    """The room's floor is under the terrain there in most copies."""
    votes = []
    for copy in holders(room, copies):
        x, y, z = landblock_point(copy, (room.centroid[0], room.centroid[1], room.floor_z))
        ground = terrain.height(copy.word, x, y)
        if ground is not None:
            votes.append(z < ground - margin_m)
    return bool(votes) and sum(votes) * 2 > len(votes)


def natural(room: Room, copies: list[Copy], cavern: set[int], share: float) -> bool:
    """Most of the room's surfaces (in its fullest copy) are cavern ones."""
    mine = holders(room, copies)
    if not mine:
        return False
    copy = max(mine, key=lambda c: sum(shape in room.shapes for shape in c.cells.values()))
    surfaces = [s & 0xFFFF for cell, shape in copy.cells.items() if shape in room.shapes
                for s in copy.surfaces.get(cell, ())]
    return bool(surfaces) and sum(s in cavern for s in surfaces) >= share * len(surfaces)


def room_items(room: Room, copy: Copy, lit_models: set[int], bounds: dict) -> list:
    """The furniture of the room's cells in this copy (cell statics and the landblock statics standing
    in them), prefab-local."""
    items = []
    for cell, shape in copy.cells.items():
        if shape not in room.shapes:
            continue
        for model, position, rotation in copy.statics.get(cell, ()):
            items.append(markup.static_item(model, model in lit_models, copy.position, copy.rotation,
                                            position, rotation, bounds))
    return items


def server_lights(room: Room, copy: Copy, contents: dict, setup_lights: set[int]) -> list:
    """Lit, drawn server objects in the room's cells, prefab-local, as the runtime counts them."""
    lights = []
    for cell, shape in copy.cells.items():
        if shape not in room.shapes:
            continue
        for row in contents.get(cell, ()):
            if inventory.lights_a_room(row, setup_lights):
                lights.append(slots.prefab_local(copy.position, copy.rotation,
                                                 (float(row["x"]), float(row["y"]), float(row["z"]))))
    return lights


def _kit_flame(mount: dict) -> tuple:
    """A kit torch's flame in its source's UE frame (cm)."""
    if "inward_normal" in mount:
        # A torch on a tapered wall uses MakeFromYZ(normal, Up), as the kit does.
        normal = mount["inward_normal"]
        length = math.sqrt(sum(v*v for v in normal))
        axis_y = tuple(v / length for v in normal)
        axis_z = tuple((1.0 if i == 2 else 0.0) - axis_y[i] * axis_y[2] for i in range(3))
        length = math.sqrt(sum(v*v for v in axis_z))
        axis_z = tuple(v / length for v in axis_z)
        x, y, z = tuple(axis_y[i] * slots.WALL_TORCH_FLAME_CM[1] +
                        axis_z[i] * slots.WALL_TORCH_FLAME_CM[2] for i in range(3))
    else:
        x, y, z = slots.rotate_yaw(slots.WALL_TORCH_FLAME_CM, mount["yaw"])
    return (x + mount["location"][0], y + mount["location"][1], z + mount["location"][2])


def kit_lights(room: Room, copy: Copy, recipe: dict) -> list:
    """The flames of the wall torches an authored kit mounts in the room's cells (recipe kit_torches), on a
    cell or on one of its statics, prefab-local: lights the room already has, as the runtime counts them."""
    kit = recipe.get("kit_torches", {})
    on_cells = {int(shape, 16): mounts for shape, mounts in kit.get("cells", {}).items()}
    on_statics = {int(model, 16): mounts for model, mounts in kit.get("statics", {}).items()}
    lights = []
    for cell, shape in copy.cells.items():
        if shape not in room.shapes:
            continue
        lights += [_kit_flame(mount) for mount in on_cells.get(shape, ())]
        for model, position, rotation in copy.statics.get(cell, ()):
            for mount in on_statics.get(model, ()):
                x, y, z = _kit_flame(mount)
                offset = building_cells._rotate(rotation, (x / 100.0, -y / 100.0, z / 100.0))
                lights.append(slots.prefab_local(copy.position, copy.rotation, tuple(a + b for a, b in zip(offset, position))))
    return lights


def room_openings(room: Room, copy: Copy, cell_records: dict) -> list[tuple]:
    """(centre x, y, half width) of every vertical opening out of the room: doors, windows, doorways."""
    result = []
    for cell, shape in copy.cells.items():
        if shape not in room.shapes:
            continue
        for portal in (cell_records.get(cell) or {}).get("portals", ()):
            if "vertices" not in portal:
                continue
            other = None if portal["outside"] else copy.cells.get((copy.word << 16) | int(portal["other_cell"], 16))
            if other is not None and other in room.shapes:
                continue
            opening = markup._opening(portal, "outside" if portal["outside"] else "room", [room.floor_z])
            if opening["kind"] != "floor_link":
                result.append((opening["center"][0], opening["center"][1], (opening["width_cm"] or 0.0) / 2))
    return result
