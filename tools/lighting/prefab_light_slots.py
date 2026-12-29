"""The prefab light slot table and its resolution rule, offline (#2927).

The runtime owner is AcPrefabLightSlots.cpp. This mirrors its table loader and its resolution
rule so the light inventory can say, for every copy of a prefab, which slots light, which a
light source already covers, and which a prop blocks. Both sides run the cases in
tests/lighting/prefab_light_slot_cases.json, so the two cannot drift.
"""
from __future__ import annotations

import json
import math
from dataclasses import dataclass
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TABLE = REPO / "ue" / "Plugins" / "AcBridge" / "Resources" / "Lighting" / "prefab_light_slots_v1.json"
SCHEMA = "mattekar.prefab-light-slots.v1"
WALL_TORCH_FLAME_CM = (0.0, 28.0, 58.0)
QUARTZ_GLOW_CM = (0.0, 34.0, -15.0)
DEFAULT_CLEARANCE_CM = {"wall_torch": ((-20.0, 0.0, -30.0), (20.0, 45.0, 80.0)),
                        "oil_lamp": ((-28.0, -20.0, 28.0), (28.0, 40.0, 66.0)),
                        "quartz_pocket": ((-25.0, -25.0, -40.0), (25.0, 25.0, 40.0)),
                        "ceiling_quartz": ((-25.0, -25.0, -40.0), (25.0, 25.0, 40.0)),
                        "fixture": ((-25.0, -25.0, -40.0), (25.0, 25.0, 40.0))}
DEFAULT_COVERS_CM = 150.0
MIN_BLOCKING_PROP_HEIGHT_CM = 10.0
# Architecture placed as a static (a stair tower's 8 x 8 m shell) never blocks: its bounds span the
# room. Square centimetres; the largest stair is about 11 m2.
MAX_BLOCKING_PROP_FOOTPRINT_CM2 = 30.0 * 10000.0
STATES = ("lit", "suppressed", "blocked", "not_needed")


def rotate_yaw(point, yaw_degrees):
    """UE yaw about +Z: +X turns toward +Y."""
    angle = math.radians(yaw_degrees)
    x, y, z = point
    return (x * math.cos(angle) - y * math.sin(angle), x * math.sin(angle) + y * math.cos(angle), z)


@dataclass(frozen=True)
class Slot:
    id: str
    kind: str
    priority: int
    location: tuple[float, float, float]
    yaw: float
    setup: int
    clearance: tuple[tuple[float, float, float], tuple[float, float, float]]
    covers_cm: float
    required: bool
    gloomy: bool = False
    # A wall torch held from bare rock: its arm driven into the stone, no backplate (#3259).
    rock: bool = False
    # The fixture defaults to the retail chandelier drop.
    chain: str = "short"
    broad_chandelier: bool = False
    # What holds a wall lantern (#10175): one of FIXINGS, or nothing.
    fixing: str = ""
    # A wall lantern burning the general store's warmer light.
    warm: bool = False

    def _to_prefab(self, point):
        if self.kind == "ceiling_quartz":
            x, y, z = point
            point = (x, z, -y)
        x, y, z = rotate_yaw(point, self.yaw)
        return (x + self.location[0], y + self.location[1], z + self.location[2])

    def light_location(self):
        if self.kind in ("quartz_pocket", "ceiling_quartz"):
            return self._to_prefab(QUARTZ_GLOW_CM)
        return self.location if self.kind == "fixture" else self._to_prefab(WALL_TORCH_FLAME_CM)

    def prefab_clearance(self):
        lo, hi = self.clearance
        corners = [self._to_prefab((x, y, z)) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]
        return (tuple(min(c[i] for c in corners) for i in range(3)), tuple(max(c[i] for c in corners) for i in range(3)))


@dataclass(frozen=True)
class FinishCell:
    """A dungeon room's cell (#3356): its shape, the surfaces it carries and those it is without."""
    shape: int
    surfaces: tuple[int, ...]
    without: tuple[int, ...] = ()

    def matches(self, shape: int, surfaces) -> bool:
        cell = set(surfaces)
        return shape == self.shape and cell.issuperset(self.surfaces) and not cell & set(self.without)


@dataclass(frozen=True)
class Room:
    prefab: str
    name: str
    cells: tuple[int, ...]
    minimum: int
    slots: tuple[Slot, ...]
    # A gloomy copy counts to this and lights only the gloomy slots (any, when none is marked);
    # None: the minimum.
    gloomy_minimum: int | None = None
    # A dungeon room (#3356): the shape and finish of each cell, the first its anchor; cells is empty.
    finish_cells: tuple[FinishCell, ...] = ()
    # Its auto-exposure profile: {"range_ev"?, "bias_ev"?}, unset values inherit.
    exposure: tuple[tuple[str, float], ...] = ()


def _hex(text: str) -> int:
    digits = text[2:] if text.lower().startswith("0x") else text
    if not digits or len(digits) > 8:
        raise ValueError(f"bad id {text!r}")
    return int(digits, 16)


def _vector(value, what: str):
    if not isinstance(value, list) or len(value) != 3 or not all(isinstance(v, (int, float)) for v in value):
        raise ValueError(f"{what} must be three numbers")
    return tuple(float(v) for v in value)


def parse_slot(entry: dict) -> Slot:
    kind = entry["kind"]
    if kind not in DEFAULT_CLEARANCE_CM:
        raise ValueError(f"slot {entry.get('id')}: unknown kind {kind}")
    setup = 0
    if kind == "fixture":
        setup = _hex(entry["setup"])
        if setup >> 24 != 0x02:
            raise ValueError(f"slot {entry['id']}: a fixture needs a 0x02 setup")
    clearance = DEFAULT_CLEARANCE_CM[kind]
    if "clearance" in entry:
        clearance = (_vector(entry["clearance"]["min"], "clearance min"), _vector(entry["clearance"]["max"], "clearance max"))
        if any(low > high for low, high in zip(*clearance)):
            raise ValueError(f"slot {entry['id']}: clearance needs min <= max")
    return Slot(entry["id"], kind, int(entry.get("priority", 0)), _vector(entry["location"], "location"),
                float(entry.get("yaw", 0.0)), setup, clearance, max(float(entry.get("covers_cm", DEFAULT_COVERS_CM)), 0.0),
                bool(entry.get("required", False)), _gloomy_flag(entry), _rock_flag(entry, kind), _chain(entry, kind, setup),
                _broad_chandelier(entry, kind, setup), _fixing(entry, kind, setup), _warm(entry, kind, setup))


def _gloomy_flag(entry: dict) -> bool:
    gloomy = entry.get("gloomy", False)
    if not isinstance(gloomy, bool):
        raise ValueError(f"slot {entry.get('id')}: gloomy must be true or false")
    return gloomy


def _rock_flag(entry: dict, kind: str) -> bool:
    rock = entry.get("rock", False)
    if not isinstance(rock, bool) or (rock and kind != "wall_torch"):
        raise ValueError(f"slot {entry.get('id')}: rock is true or false, and only a wall torch is held from rock")
    return rock


CHAINS = ("short", "medium", "long", "extra-long")
# The hexagonal chandelier's setups (AcAuthoredProp::Role's Chandelier): only they hang from a chain.
CHANDELIER_SETUPS = frozenset({0x02000081, 0x02001208, 0x02000B50})


def _broad_chandelier(entry: dict, kind: str, setup: int) -> bool:
    value = entry.get("broad_chandelier", False)
    if "broad_chandelier" in entry and (type(value) is not bool or kind != "fixture" or setup not in CHANDELIER_SETUPS):
        raise ValueError(f"slot {entry.get('id')}: broad_chandelier requires a chandelier fixture and a boolean")
    return value


def _chain(entry: dict, kind: str, setup: int) -> str:
    chain = entry.get("chain", "short")
    if chain not in CHAINS or ("chain" in entry and (kind != "fixture" or setup not in CHANDELIER_SETUPS)):
        raise ValueError(f"slot {entry.get('id')}: expected a chandelier with chain in {CHAINS}")
    return chain


FIXINGS = ("bracket", "chain", "ceiling_chain")
# AcAuthoredProp::Role's WallLantern: only its setups take a fixing.
WALL_LANTERN_SETUPS = frozenset({0x0200010C, 0x020001BA, 0x020001BB, 0x020001BC, 0x020001BD, 0x020001BE, 0x020001BF, 0x02000283, 0x02000284})


def _fixing(entry: dict, kind: str, setup: int) -> str:
    if "fixing" not in entry:
        return ""
    if entry["fixing"] not in FIXINGS or kind != "fixture" or setup not in WALL_LANTERN_SETUPS:
        raise ValueError(f"slot {entry.get('id')}: fixing is one of {FIXINGS}, on a wall lantern fixture")
    return entry["fixing"]


def _warm(entry: dict, kind: str, setup: int) -> bool:
    warm = entry.get("warm", False)
    if "warm" in entry and (not isinstance(warm, bool) or kind != "fixture" or setup not in WALL_LANTERN_SETUPS):
        raise ValueError(f"slot {entry.get('id')}: warm is true or false, on a wall lantern fixture")
    return warm


def _surface_set(entry: dict, field: str, required: bool) -> tuple[int, ...]:
    values = entry.get(field)
    if values is None and not required:
        return ()
    if not isinstance(values, list) or not all(isinstance(v, str) for v in values):
        raise ValueError(f"finish cell {field} must be a list of ids")
    ids = [_hex(v) for v in values]
    if len(set(ids)) != len(ids) or (required and not ids):
        raise ValueError(f"finish cell {field}: each surface once" + (", at least one" if required else ""))
    return tuple(sorted(ids))


def parse_finish_cell(entry: dict) -> FinishCell:
    """AcPrefabLightSlots::ReadFinishCell."""
    if not isinstance(entry, dict) or not isinstance(entry.get("shape"), str):
        raise ValueError("a finish cell needs a shape")
    cell = FinishCell(_hex(entry["shape"]), _surface_set(entry, "surfaces", True), _surface_set(entry, "without", False))
    if set(cell.surfaces) & set(cell.without):
        raise ValueError(f"finish cell 0x{cell.shape:08X} both needs and excludes a surface")
    return cell


def can_match_one_cell(a: FinishCell, b: FinishCell) -> bool:
    """Whether some cell could match both: one shape, and neither excludes a surface the other needs."""
    return a.shape == b.shape and not set(a.surfaces) & set(b.without) and not set(b.surfaces) & set(a.without)


def parse_exposure(room: dict) -> tuple[tuple[str, float], ...]:
    """AcPrefabLightSlots::ReadExposure: range 0..4 and bias -4..4 stops, both optional."""
    exposure = room.get("exposure")
    if exposure is None:
        return ()
    if not isinstance(exposure, dict) or set(exposure) - {"range_ev", "bias_ev"}:
        raise ValueError("exposure is {range_ev?, bias_ev?}")
    result = []
    for field, low, high in (("range_ev", 0.0, 4.0), ("bias_ev", -4.0, 4.0)):
        if field in exposure:
            value = exposure[field]
            if isinstance(value, bool) or not isinstance(value, (int, float)) or not low <= value <= high:
                raise ValueError(f"exposure {field} must be a number from {low:g} to {high:g}")
            result.append((field, float(value)))
    return tuple(result)


def load_table(text: str) -> list[Room]:
    data = json.loads(text)
    if data.get("schema") != SCHEMA:
        raise ValueError("not a prefab light slot table")
    rooms, seen = [], set()
    for prefab in data["prefabs"]:
        if not isinstance(prefab.get("generated", False), bool):
            raise ValueError(f"{prefab['name']}: generated must be true or false")
        for room in prefab["rooms"]:
            if ("cells" in room) == ("finish_cells" in room) or not isinstance(room.get("cells", room.get("finish_cells")), list):
                raise ValueError(f"{prefab['name']}/{room['name']}: a list of cells or of finish_cells, not both")
            finish_cells = tuple(parse_finish_cell(entry) for entry in room.get("finish_cells", ()))
            if "finish_cells" in room:
                # The anchor starts a copy wherever it matches: no cell it matches may match another room's
                # anchor, and no cell may match two of a room's finish cells (AcPrefabLightSlots::CanMatchOneCell).
                pairs = [(a, b) for i, a in enumerate(finish_cells) for b in finish_cells[i + 1:]]
                pairs += [(finish_cells[0], other.finish_cells[0]) for other in rooms if other.finish_cells and finish_cells]
                if not finish_cells or any(can_match_one_cell(a, b) for a, b in pairs):
                    raise ValueError(f"{prefab['name']}/{room['name']}: finish_cells needs cells no one cell matches two of, "
                                     "and a first cell no cell matches together with another room's first cell")
            exposure = parse_exposure(room)
            if exposure and not finish_cells:
                raise ValueError(f"{prefab['name']}/{room['name']}: only a dungeon room (finish_cells) takes an exposure")
            cells = tuple(_hex(cell) for cell in room.get("cells", ()))
            if seen & set(cells) or len(set(cells)) != len(cells):
                raise ValueError(f"{prefab['name']}/{room['name']}: repeated cell")
            seen |= set(cells)
            # A copy of a room is keyed by its prefab and name, as at runtime.
            if any(other.prefab == prefab["name"] and other.name == room["name"] for other in rooms):
                raise ValueError(f"{prefab['name']}: repeated room {room['name']}")
            slots = tuple(parse_slot(entry) for entry in room["slots"])
            if len({slot.id for slot in slots}) != len(slots):
                raise ValueError(f"{prefab['name']}/{room['name']}: repeated slot")
            gloomy_minimum = room.get("gloomy_minimum")
            if gloomy_minimum is not None and (isinstance(gloomy_minimum, bool) or not isinstance(gloomy_minimum, (int, float))
                                               or not 0 <= gloomy_minimum <= 2**31 - 1
                                               or gloomy_minimum != int(gloomy_minimum)):
                raise ValueError(f"{prefab['name']}/{room['name']}: gloomy_minimum must be a whole number, not negative")
            rooms.append(Room(prefab["name"], room["name"], cells, int(room["minimum"]), slots,
                              None if gloomy_minimum is None else int(gloomy_minimum), finish_cells, exposure))
    return rooms


def load_shipped() -> list[Room]:
    return load_table(TABLE.read_text(encoding="ascii"))


def is_blocking_prop(prop) -> bool:
    """AcPrefabLightSlots::IsBlockingProp: a prop at least MIN_BLOCKING_PROP_HEIGHT_CM tall whose
    footprint is furniture-sized."""
    (lx, ly, lz), (hx, hy, hz) = prop
    return hz - lz >= MIN_BLOCKING_PROP_HEIGHT_CM and (hx - lx) * (hy - ly) <= MAX_BLOCKING_PROP_FOOTPRINT_CM2


def intersects(a, b) -> bool:
    return all(a[0][i] <= b[1][i] and b[0][i] <= a[1][i] for i in range(3))


def resolve(room: Room, lights, props, gloomy: bool = False) -> tuple[dict[str, str], int]:
    """The runtime rule (AcPrefabLightSlots::Resolve): required slots light unless blocked, then in
    (priority, id) order a slot neither covered by a light nor blocked by a prop lights until the room
    reaches its minimum. A gloomy copy uses the gloomy minimum and slots. lights are points, props
    (min, max) boxes, both prefab-local cm."""
    states = {slot.id: "not_needed" for slot in room.slots}
    count = len(lights)
    minimum = room.gloomy_minimum if gloomy and room.gloomy_minimum is not None else room.minimum
    subset = gloomy and any(slot.gloomy for slot in room.slots)
    order = [slot for slot in sorted(room.slots, key=lambda slot: (slot.priority, slot.id)) if not subset or slot.gloomy]

    def blocked(slot):
        clearance = slot.prefab_clearance()
        return any(is_blocking_prop(prop) and intersects(prop, clearance) for prop in props)

    def suppressed(slot):
        spot = slot.light_location()
        return any(math.dist(light, spot) <= slot.covers_cm for light in lights)

    for slot in order:
        if slot.required:
            if blocked(slot):
                states[slot.id] = "blocked"
            else:
                states[slot.id] = "lit"
                count += 1
    for slot in order:
        if slot.required or count >= minimum:
            continue
        if suppressed(slot):
            states[slot.id] = "suppressed"
        elif blocked(slot):
            states[slot.id] = "blocked"
        else:
            states[slot.id] = "lit"
            count += 1
    return states, count


def prefab_local(cell_position, cell_rotation_wxyz, point):
    """A landblock-local AC point (metres) in its building's prefab-local UE frame (cm): the cell's
    inverse rotation applied to the offset, then C=(x, -y, z) x 100 -- the conversion the streamer's
    placement transforms make, checked against a live tavern to 0.2 cm."""
    w, x, y, z = cell_rotation_wxyz
    d = [point[i] - cell_position[i] for i in range(3)]
    # Rotate d by the conjugate quaternion (w, -x, -y, -z).
    qx, qy, qz = -x, -y, -z
    tx = 2 * (qy * d[2] - qz * d[1])
    ty = 2 * (qz * d[0] - qx * d[2])
    tz = 2 * (qx * d[1] - qy * d[0])
    lx = d[0] + w * tx + (qy * tz - qz * ty)
    ly = d[1] + w * ty + (qz * tx - qx * tz)
    lz = d[2] + w * tz + (qx * ty - qy * tx)
    return (lx * 100.0, -ly * 100.0, lz * 100.0)
