"""Ground-cover override regions (ADR 0049): reviewed, feathered layers in world coordinates.

A region file (`tools/biome/data/ground_cover/<id>.json`, schema
`mattekar.ground-cover-region.v1`) holds an ordered list of layers. A layer is a footprint of
world-coordinate shapes, a required feather, a world-absolute wobble on that feather, an
optional noise pattern, and channel operations. Its weight is 1 inside the footprint and
falls smoothly to 0 across the feather, so composition (in `compose`) blends every layer into
the world recipe and no layer can draw a hard edge.

Coordinates are AC-absolute centimetres: landblock word 0xXXYY spans
[XX * 19200, XX * 19200 + 19200) in x and likewise YY in y. A layer may give
`"origin": {"landblock": "0xXXYY"}` to author its shapes in that block's local centimetres.

This module is the only evaluator of shapes, feathers and composition; everything else
(producers, the runtime) samples the rasterized ACBG fields (`ground_cover_fields_v1`).
"""
from __future__ import annotations

from dataclasses import dataclass
import hashlib
import json
import math
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome.production_temperate_v1 import _temperate_noise2d


SCHEMA = "mattekar.ground-cover-region.v1"
REGION_DIRECTORY = ROOT / "tools" / "biome" / "data" / "ground_cover"
BLOCK_CM = 19200
WORLD_SIDE = 255
# ADR 0049 section 2: every authored layer fades out over at least this distance.
MINIMUM_FEATHER_CM = 800
# A pattern finer than ~4 field samples (3 m spacing) would alias in the raster; sub-3 m
# texture belongs to the kits' own noise.
MINIMUM_PATTERN_SCALE_CM = 1200
DEFAULT_WOBBLE_SCALE_CM = 3000
CODE_RANGE = 65536


@dataclass(frozen=True)
class Channel:
    """One field: `value = minimum + code * (maximum - minimum) / 65536` for a u16 code.
    `stage` says who consumes it: the bake producers or the runtime planner."""
    name: str
    neutral: float
    minimum: float
    maximum: float
    stage: str

    @property
    def step(self) -> float:
        return (self.maximum - self.minimum) / CODE_RANGE

    def encode(self, value: float) -> int:
        return min(CODE_RANGE - 1, max(0, round((value - self.minimum) / self.step)))

    def decode(self, code: int) -> float:
        return self.minimum + code * self.step

    @property
    def neutral_code(self) -> int:
        return self.encode(self.neutral)


def _kit_channels(kit: str, stage_by_parameter: dict[str, str],
                  density_max: float = 8.0,
                  neutrals: dict[str, float] | None = None) -> tuple[Channel, ...]:
    # tint: a signed shade offset the dressing material applies (ADR 0049 P2).
    ranges = {"density": (1.0, 0.0, density_max), "height": (1.0, 0.0, 4.0),
              "height_variation": (1.0, 0.0, 4.0), "scale": (1.0, 0.0, 4.0),
              "tint": (0.0, -1.0, 1.0)}
    for parameter, neutral in (neutrals or {}).items():
        ranges[parameter] = (neutral, *ranges[parameter][1:])
    return tuple(Channel(f"{kit}.{parameter}", *ranges[parameter], stage)
                 for parameter, stage in stage_by_parameter.items())


_PRESENTATION = {"density": "bake", "height": "runtime", "height_variation": "runtime",
                 "scale": "runtime", "tint": "runtime"}
# The steerable channels of ADR 0049: the coverage lattice, the temperate meadow kits (P1) and
# the stream and composition kits' density (P4).
# A kit gains a channel here only together with the consumer that reads it. height_variation
# scales a spread the runtime derives (the coverage's per-key height, the meadow fine grass's
# patch field); the accents have none, so they carry no such channel.
CHANNELS: tuple[Channel, ...] = tuple(sorted((
    *_kit_channels("coverage", _PRESENTATION),
    # The meadow's density reaches 16, filling its MEADOW_TUFTS_CAPACITY of 32 tuft slots.
    *_kit_channels("kit/temperate-meadow", _PRESENTATION, density_max=16.0),
    # The lawn places nothing in the recipe: its density is an admission probability whose
    # neutral is 0 (family_dressing_v1._lawn_rows); it shapes, tints and clumps as the meadow.
    Channel("kit/temperate-lawn.density", 0.0, 0.0, 1.0, "bake"),
    # Lawns exist only in towns and region files, so the lawn's own neutrals are the town look:
    # tall enough to read as grass, and shaded so it sits into the terrain (#2708, tuned live at
    # Rithwic; -0.4375 is the nearest exactly-encodable tint to Holtburg's -0.45 from #2705).
    *_kit_channels("kit/temperate-lawn",
                   {key: stage for key, stage in _PRESENTATION.items() if key != "density"},
                   neutrals={"height": 2.5, "tint": -0.4375}),
    Channel("kit/temperate-lawn.clump_share", 0.0, 0.0, 1.0, "runtime"),
    # The share of admitted lawn roots that draw low clutter instead of grass (weeds, crabgrass,
    # flowers, twigs; family_dressing_kits_v1.LAWN_CLUTTER_SHARE is its neutral).
    Channel("kit/temperate-lawn.clutter_share", 0.1015625, 0.0, 1.0, "bake"),
    *_kit_channels("kit/temperate-meadow-accent",
                   {key: stage for key, stage in _PRESENTATION.items() if key != "height_variation"}),
    # Shares of 256, as the meadow recipe stores them (family_dressing_v1).
    Channel("kit/temperate-meadow.olive_share", 77.0, 0.0, 256.0, "bake"),
    Channel("kit/temperate-meadow-accent.clover_share", 160.0, 0.0, 256.0, "bake"),
    # Region-only accents: dry grass and hillside scrub are absent (share 0) in the recipe.
    Channel("kit/temperate-meadow-accent.dry_grass_share", 0.0, 0.0, 256.0, "bake"),
    Channel("kit/temperate-meadow-accent.scrub_share", 0.0, 0.0, 256.0, "bake"),
    # The settlement keepout both world producers share: below 1 a region admits ground the
    # keepout clears, with probability 1 - clearance (compact_coverage_v1.ParentAdmission).
    # Values above 1 act as 1; the range only keeps the neutral exactly representable.
    Channel("settlement.clearance", 1.0, 0.0, 2.0, "bake"),
    # The share of the meadow's grass tufts the runtime draws as lawn clumps
    # (AcBiomeLawnClumps): presentation only, so no rebake.
    Channel("kit/temperate-meadow.clump_share", 0.0, 0.0, 1.0, "runtime"),
    # Shares of 256 of the coverage's short grass the runtime draws in stands of each variant
    # mesh (AcBiomeCoverageVariants): presentation only, so no rebake. The neutrals are the world
    # mix; a region sets them, e.g. dense stands at a forest edge, or 0 for an even sward.
    Channel("coverage.dense_share", 13.0, 0.0, 256.0, "runtime"),
    Channel("coverage.spreading_share", 51.0, 0.0, 256.0, "runtime"),
    Channel("coverage.bent_share", 38.0, 0.0, 256.0, "runtime"),
    # ADR 0049 P4. The world stream kits thin by `density` (values above 1 act as 1; the range
    # keeps the neutral exactly representable), so a region clears ground for a prop or a
    # composition (family_dressing_v1).
    *(Channel(f"{kit}.density", 1.0, 0.0, 2.0, "bake") for kit in (
        "kit/tundra-shelves", "kit/tundra-herbs", "kit/tundra-grass", "kit/tundra-stones",
        "kit/volcanic-wall", "kit/volcanic-relief")),
    # The corners' hero compositions as region-only kits: the recipe places none, and a region's
    # density is the probability that a colony, cluster or candidate is planted (above 1 acts as
    # 1; the range keeps a full density exactly representable).
    *(Channel(f"{kit}.density", 0.0, 0.0, 2.0, "bake") for kit in (
        "kit/temperate-forest-accent", "kit/tundra-foreground", "kit/tundra-ribbon",
        "kit/volcanic-outcrop-field")),
), key=lambda channel: channel.name.encode("ascii")))
CHANNEL_INDEX = {channel.name: index for index, channel in enumerate(CHANNELS)}
OPERATIONS = ("set", "multiply", "add")


class RegionError(ValueError):
    pass


def _fail(message: str) -> None:
    raise RegionError(message)


for _channel in CHANNELS:
    if _channel.decode(_channel.neutral_code) != _channel.neutral:
        _fail(f"channel {_channel.name} cannot represent its neutral value exactly")


def smoothstep(edge0: float, edge1: float, value: float) -> float:
    t = min(1.0, max(0.0, (value - edge0) / (edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def noise01(x_cm: float, y_cm: float, scale_cm: float, salt: int) -> float:
    """World-absolute value noise in [0, 1]. Three octaves, each twice as fine, put its
    features between 4 x `scale_cm` and `scale_cm`, so `scale_cm` is the finest one."""
    offset_x = (salt & 0xFFFF) * 7.31
    offset_y = ((salt >> 16) & 0xFFFF) * 3.97
    x = x_cm / (4.0 * scale_cm) + offset_x
    y = y_cm / (4.0 * scale_cm) + offset_y
    value = 0.0
    strength = 1.0
    for _ in range(3):
        strength *= 0.5
        value += strength * _temperate_noise2d(x, y)
        x, y = x * 1.6 + y * -1.2, x * 1.2 + y * 1.6
    return min(1.0, max(0.0, 0.5 + value / 0.875 * 0.5))


# ---------------------------------------------------------------------------------------
# Shapes: signed distance in centimetres, negative inside.
# ---------------------------------------------------------------------------------------

@dataclass(frozen=True)
class Shape:
    kind: str
    points: tuple[tuple[float, float], ...]
    radii: tuple[float, float] = (0.0, 0.0)
    rotation: float = 0.0
    width: float = 0.0

    def bounds(self) -> tuple[float, float, float, float]:
        if self.kind == "ellipse":
            (cx, cy), reach = self.points[0], max(self.radii)
            return cx - reach, cy - reach, cx + reach, cy + reach
        half = self.width / 2.0
        xs = [x for x, _ in self.points]
        ys = [y for _, y in self.points]
        return min(xs) - half, min(ys) - half, max(xs) + half, max(ys) + half

    def distance(self, x: float, y: float) -> float:
        if self.kind == "rectangle":
            (x0, y0), (x1, y1) = self.points
            dx = max(x0 - x, 0.0, x - x1)
            dy = max(y0 - y, 0.0, y - y1)
            if dx > 0.0 or dy > 0.0:
                return math.hypot(dx, dy)
            return -min(x - x0, x1 - x, y - y0, y1 - y)
        if self.kind == "ellipse":
            (cx, cy), (rx, ry) = self.points[0], self.radii
            cosine, sine = math.cos(self.rotation), math.sin(self.rotation)
            local_x = (x - cx) * cosine + (y - cy) * sine
            local_y = -(x - cx) * sine + (y - cy) * cosine
            inside = (local_x / rx) ** 2 + (local_y / ry) ** 2 < 1.0
            if rx < ry:
                rx, ry, local_x, local_y = ry, rx, local_y, local_x
            distance = _ellipse_distance(rx, ry, abs(local_x), abs(local_y))
            return -distance if inside else distance
        if self.kind == "polyline":
            return _segments_distance(self.points, x, y, closed=False) - self.width / 2.0
        edge = _segments_distance(self.points, x, y, closed=True)
        return -edge if _inside_polygon(self.points, x, y) else edge


def _ellipse_distance(e0: float, e1: float, y0: float, y1: float) -> float:
    """Exact distance from (y0, y1) >= 0 to the axis-aligned ellipse with semi-axes
    e0 >= e1 > 0 (Eberly, "Distance from a point to an ellipse"). Exact, so a layer's weight
    is zero outside `Layer.bounds()` and no edge sample escapes the blocks it rasterizes."""
    if y1 > 0.0:
        if y0 > 0.0:
            z0, z1 = y0 / e0, y1 / e1
            g = z0 * z0 + z1 * z1 - 1.0
            if g == 0.0:
                return 0.0
            r0 = (e0 / e1) ** 2
            n0 = r0 * z0
            s0, s1 = z1 - 1.0, (0.0 if g < 0.0 else math.hypot(n0, z1) - 1.0)
            s = s0
            for _ in range(160):
                s = (s0 + s1) / 2.0
                if s in (s0, s1):
                    break
                g = (n0 / (s + r0)) ** 2 + (z1 / (s + 1.0)) ** 2 - 1.0
                if g > 0.0:
                    s0 = s
                elif g < 0.0:
                    s1 = s
                else:
                    break
            return math.hypot(r0 * y0 / (s + r0) - y0, y1 / (s + 1.0) - y1)
        return abs(y1 - e1)
    numerator, denominator = e0 * y0, e0 * e0 - e1 * e1
    if numerator < denominator:
        ratio = numerator / denominator
        return math.hypot(e0 * ratio - y0, e1 * math.sqrt(1.0 - ratio * ratio))
    return abs(y0 - e0)


def _segment_distance(ax, ay, bx, by, x, y) -> float:
    dx, dy = bx - ax, by - ay
    length = dx * dx + dy * dy
    t = 0.0 if length == 0.0 else min(1.0, max(0.0, ((x - ax) * dx + (y - ay) * dy) / length))
    return math.hypot(x - ax - t * dx, y - ay - t * dy)


def _segments_distance(points, x: float, y: float, *, closed: bool) -> float:
    pairs = list(zip(points, points[1:]))
    if closed:
        pairs.append((points[-1], points[0]))
    return min(_segment_distance(*a, *b, x, y) for a, b in pairs)


def _inside_polygon(points, x: float, y: float) -> bool:
    inside = False
    for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1]):
        if (ay > y) != (by > y) and x < ax + (y - ay) * (bx - ax) / (by - ay):
            inside = not inside
    return inside


# ---------------------------------------------------------------------------------------
# Layers and regions
# ---------------------------------------------------------------------------------------

@dataclass(frozen=True)
class Operation:
    channel: str
    op: str
    value: float

    def apply(self, current: float) -> float:
        if self.op == "set":
            return self.value
        if self.op == "multiply":
            return current * self.value
        return current + self.value


@dataclass(frozen=True)
class Layer:
    id: str
    shapes: tuple[Shape, ...]
    feather: float
    wobble_amplitude: float
    wobble_scale: float
    pattern: tuple[float, float, float] | None  # (scale_cm, low, high)
    operations: tuple[Operation, ...]
    salt: int

    def bounds(self) -> tuple[float, float, float, float]:
        boxes = [shape.bounds() for shape in self.shapes]
        reach = self.feather + self.wobble_amplitude
        return (min(b[0] for b in boxes) - reach, min(b[1] for b in boxes) - reach,
                max(b[2] for b in boxes) + reach, max(b[3] for b in boxes) + reach)

    def weight(self, x: float, y: float) -> float:
        distance = min(shape.distance(x, y) for shape in self.shapes)
        if self.wobble_amplitude:
            distance += self.wobble_amplitude * (
                2.0 * noise01(x, y, self.wobble_scale, self.salt) - 1.0)
        weight = 1.0 - smoothstep(0.0, self.feather, distance)
        if weight and self.pattern:
            scale, low, high = self.pattern
            weight *= smoothstep(low, high, noise01(x, y, scale, self.salt ^ 0x5A5A5A5A))
        return weight


@dataclass(frozen=True)
class Region:
    id: str
    priority: int
    revision: int
    layers: tuple[Layer, ...]
    canonical: bytes  # the validated document, canonical JSON: the region's identity


_ID = re.compile(r"^[a-z0-9]+(-[a-z0-9]+)*$")
_REGION_KEYS = {"schema", "id", "priority", "reason", "revision", "review", "layers"}
_LAYER_KEYS = {"id", "origin", "shapes", "feather_cm", "wobble", "pattern", "operations"}


def _keys(value: object, allowed: set[str], required: set[str], where: str) -> dict:
    if not isinstance(value, dict):
        _fail(f"{where} must be an object")
    unknown = set(value) - allowed
    if unknown:
        _fail(f"{where} has unknown keys {sorted(unknown)}")
    missing = required - set(value)
    if missing:
        _fail(f"{where} is missing {sorted(missing)}")
    return value


def _number(value: object, where: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        _fail(f"{where} must be a finite number")
    return float(value)


def _integer(value: object, where: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        _fail(f"{where} must be an integer")
    return value


def _text(value: object, where: str) -> str:
    if not isinstance(value, str) or not value.strip() or not value.isascii():
        _fail(f"{where} must be a non-empty ASCII string")
    return value


def _point(value: object, origin: tuple[int, int], where: str) -> tuple[float, float]:
    if not isinstance(value, list) or len(value) != 2:
        _fail(f"{where} must be an [x_cm, y_cm] pair")
    return origin[0] + _number(value[0], where), origin[1] + _number(value[1], where)


def _shape(value: object, origin: tuple[int, int], where: str) -> Shape:
    kind = value.get("kind") if isinstance(value, dict) else None
    if kind == "rectangle":
        value = _keys(value, {"kind", "min", "max"}, {"kind", "min", "max"}, where)
        low, high = _point(value["min"], origin, where), _point(value["max"], origin, where)
        if not (low[0] < high[0] and low[1] < high[1]):
            _fail(f"{where} min must be below max on both axes")
        return Shape(kind, (low, high))
    if kind == "ellipse":
        value = _keys(value, {"kind", "center", "radii", "rotation_deg"}, {"kind", "center", "radii"}, where)
        if not isinstance(value["radii"], list) or len(value["radii"]) != 2:
            _fail(f"{where} radii must be [rx_cm, ry_cm]")
        radii = tuple(_number(radius, where) for radius in value["radii"])
        if min(radii) <= 0.0:
            _fail(f"{where} radii must be positive")
        rotation = math.radians(_number(value.get("rotation_deg", 0), where))
        return Shape(kind, (_point(value["center"], origin, where),), radii, rotation)
    if kind in ("polygon", "polyline"):
        allowed = {"kind", "points"} | ({"width_cm"} if kind == "polyline" else set())
        value = _keys(value, allowed, allowed, where)
        points = value["points"]
        if not isinstance(points, list) or len(points) < (3 if kind == "polygon" else 2):
            _fail(f"{where} has too few points")
        width = _number(value["width_cm"], where) if kind == "polyline" else 0.0
        if kind == "polyline" and width <= 0.0:
            _fail(f"{where} width_cm must be positive")
        return Shape(kind, tuple(_point(point, origin, where) for point in points), width=width)
    _fail(f"{where} kind must be rectangle, ellipse, polygon or polyline")


def _origin(value: object, where: str) -> tuple[int, int]:
    if value is None:
        return 0, 0
    value = _keys(value, {"landblock"}, {"landblock"}, where)
    text = value["landblock"]
    if not isinstance(text, str) or not re.fullmatch(r"0x[0-9A-F]{4}", text):
        _fail(f"{where} landblock must be a 0xXXYY word in upper-case hex")
    word = int(text, 16)
    if (word >> 8) >= WORLD_SIDE or (word & 0xFF) >= WORLD_SIDE:
        _fail(f"{where} landblock is outside the world")
    return (word >> 8) * BLOCK_CM, (word & 0xFF) * BLOCK_CM


def _salt(region_id: str, layer_id: str) -> int:
    digest = hashlib.sha256(f"MattekarGroundCoverLayerV1\0{region_id}\0{layer_id}".encode("ascii"))
    return int.from_bytes(digest.digest()[:4], "little")


def _layer(value: object, region_id: str, where: str) -> Layer:
    value = _keys(value, _LAYER_KEYS, {"id", "shapes", "feather_cm", "operations"}, where)
    layer_id = _text(value["id"], f"{where} id")
    if not _ID.match(layer_id):
        _fail(f"{where} id must be lower-case kebab-case")
    where = f"{where} '{layer_id}'"
    origin = _origin(value.get("origin"), f"{where} origin")
    shapes = value["shapes"]
    if not isinstance(shapes, list) or not shapes:
        _fail(f"{where} needs at least one shape")
    feather = _number(value["feather_cm"], f"{where} feather_cm")
    if feather < MINIMUM_FEATHER_CM:
        _fail(f"{where} feather_cm must be at least {MINIMUM_FEATHER_CM} (ADR 0049)")
    wobble = _keys(value.get("wobble", {}), {"amplitude_cm", "scale_cm"}, set(), f"{where} wobble")
    amplitude = _number(wobble.get("amplitude_cm", feather / 4.0), f"{where} wobble amplitude_cm")
    wobble_scale = _number(wobble.get("scale_cm", DEFAULT_WOBBLE_SCALE_CM), f"{where} wobble scale_cm")
    if amplitude < 0.0 or amplitude > feather or wobble_scale < MINIMUM_PATTERN_SCALE_CM:
        _fail(f"{where} wobble needs 0 <= amplitude_cm <= feather_cm and scale_cm >= "
              f"{MINIMUM_PATTERN_SCALE_CM}")
    pattern = None
    if "pattern" in value:
        raw = _keys(value["pattern"], {"scale_cm", "low", "high"}, {"scale_cm", "low", "high"},
                    f"{where} pattern")
        pattern = (_number(raw["scale_cm"], where), _number(raw["low"], where),
                   _number(raw["high"], where))
        if pattern[0] < MINIMUM_PATTERN_SCALE_CM or not 0.0 <= pattern[1] < pattern[2] <= 1.0:
            _fail(f"{where} pattern needs scale_cm >= {MINIMUM_PATTERN_SCALE_CM} and "
                  "0 <= low < high <= 1")
    operations = value["operations"]
    if not isinstance(operations, list) or not operations:
        _fail(f"{where} needs at least one operation")
    parsed = []
    for index, raw in enumerate(operations):
        raw = _keys(raw, {"channel", "op", "value"}, {"channel", "op", "value"},
                    f"{where} operation {index}")
        if not isinstance(raw["channel"], str) or raw["channel"] not in CHANNEL_INDEX:
            _fail(f"{where} operation {index}: no kit declares channel {raw['channel']!r}")
        if not isinstance(raw["op"], str) or raw["op"] not in OPERATIONS:
            _fail(f"{where} operation {index}: op must be one of {OPERATIONS}")
        parsed.append(Operation(raw["channel"], raw["op"], _number(raw["value"], where)))
    return Layer(
        layer_id,
        tuple(_shape(shape, origin, f"{where} shape {index}") for index, shape in enumerate(shapes)),
        feather, amplitude, wobble_scale, pattern, tuple(parsed), _salt(region_id, layer_id),
    )


def parse_region(document: object, where: str = "region") -> Region:
    document = _keys(document, _REGION_KEYS, _REGION_KEYS, where)
    if document["schema"] != SCHEMA:
        _fail(f"{where} schema must be {SCHEMA}")
    region_id = _text(document["id"], f"{where} id")
    if not _ID.match(region_id):
        _fail(f"{where} id must be lower-case kebab-case")
    where = f"region '{region_id}'"
    priority = _integer(document["priority"], f"{where} priority")
    revision = _integer(document["revision"], f"{where} revision")
    if revision < 1:
        _fail(f"{where} revision must be at least 1")
    _text(document["reason"], f"{where} reason")
    _text(document["review"], f"{where} review")
    layers = document["layers"]
    if not isinstance(layers, list) or not layers:
        _fail(f"{where} needs at least one layer")
    parsed = tuple(_layer(layer, region_id, f"{where} layer {index}")
                   for index, layer in enumerate(layers))
    if len({layer.id for layer in parsed}) != len(parsed):
        _fail(f"{where} layer ids must be unique")
    canonical = json.dumps(document, sort_keys=True, separators=(",", ":")).encode("ascii")
    return Region(region_id, priority, revision, parsed, canonical)


def load_regions(directory: Path = REGION_DIRECTORY) -> tuple[Region, ...]:
    """Every `<id>.json` region in `directory`, in composition order (ADR 0049 section 2:
    ascending priority, ties by id bytewise). A missing directory holds no regions."""
    return regions_from_files(region_files(directory))


def region_files(directory: Path = REGION_DIRECTORY) -> tuple[tuple[str, bytes], ...]:
    """The `(file name, bytes)` of every `<id>.json` in `directory`, sorted by name: everything
    the regions are parsed from, so it also keys what is derived from them."""
    directory = Path(directory)
    if not directory.is_dir():
        return ()
    return tuple((path.name, path.read_bytes()) for path in sorted(directory.glob("*.json")))


def regions_from_files(files) -> tuple[Region, ...]:
    """The regions `region_files` read, parsed and in composition order."""
    regions = []
    for name, data in files:
        try:
            document = json.loads(data.decode("ascii"))
        except (UnicodeDecodeError, json.JSONDecodeError) as error:
            _fail(f"{name}: {error}")
        region = parse_region(document, name)
        if Path(name).stem != region.id:
            _fail(f"{name}: the file name must be the region id ({region.id}.json)")
        regions.append(region)
    return order(regions)


def order(regions) -> tuple[Region, ...]:
    ordered = tuple(sorted(regions, key=lambda region: (region.priority, region.id.encode("ascii"))))
    for left, right in zip(ordered, ordered[1:]):
        if left.id == right.id:
            _fail(f"region id {left.id!r} is used twice")
    return ordered


def ordered_layers(regions) -> tuple[Layer, ...]:
    """Every layer in composition order. ADR 0049's generated layers, when they exist,
    precede these."""
    return tuple(layer for region in order(regions) for layer in region.layers)


def compose(layers, x: float, y: float, weights: dict | None = None) -> dict[str, float]:
    """Each channel some layer touches at (x, y): lerp from neutral through every layer in
    order by that layer's weight. `weights` may carry precomputed per-layer weights."""
    values: dict[str, float] = {}
    for index, layer in enumerate(layers):
        weight = weights[index] if weights is not None else layer.weight(x, y)
        if weight <= 0.0:
            continue
        for operation in layer.operations:
            current = values.get(operation.channel, CHANNELS[CHANNEL_INDEX[operation.channel]].neutral)
            values[operation.channel] = current + (operation.apply(current) - current) * weight
    return values
