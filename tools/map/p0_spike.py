#!/usr/bin/env python3
"""ADR 0026 P0 cartographic representation and visual spike.

Reads the existing deterministic terrain/control/placement exports, renders a
project-authored north-up cartographic surface, round-trips it through both P0
representation candidates, and writes measured evidence plus review captures.

The tile candidate stores real eight-level lossless PNG pyramids per 128 px
landblock. The compact candidate keeps ACTW/ACTC/ACPL and renders the same pixels
on demand. No retail texture pixels enter the cartographic output; retail-derived
height, classification, blend/road, and placement metadata does.
"""

from __future__ import annotations

import argparse
import hashlib
from io import BytesIO
import json
import math
import os
from pathlib import Path
import random
import statistics
import struct
import sys
import time
import zlib

import numpy as np
from PIL import Image, ImageDraw, ImageFont


REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "ue" / "Tools"))
import manifest_io  # noqa: E402

DEFAULT_SOURCE = REPO / "datpipe" / "out"
DEFAULT_OUTPUT = REPO / "out" / "map-p0-spike"
DEFAULT_CAPTURE = DEFAULT_OUTPUT / "captures"
DEFAULT_REPORT = DEFAULT_OUTPUT / "report.json"
DEFAULT_ACCEPTANCE = DEFAULT_OUTPUT / "visual-acceptance.json"

BLOCK_PIXELS = 128
BLOCK_METERS = 192.0
CELL_METERS = 24.0
GRID_CELLS = 8
GRID_ORIGIN = 1024
COORD_STEP = 0.1
COORD_BIAS = 0.5

# Project-authored cartographic colors keyed by retail terrain classification.
# These are flat map colors, not sampled or averaged retail ground textures.
PALETTE = np.array([
    (111, 105, 91),   # 00 BarrenRock
    (111, 145, 82),   # 01 Grassland
    (190, 214, 220),  # 02 Ice
    (83, 139, 72),    # 03 LushGrass
    (83, 121, 91),    # 04 MarshSparseSwamp
    (122, 91, 65),    # 05 MudRichDirt
    (72, 62, 70),     # 06 ObsidianPlain
    (151, 119, 76),   # 07 PackedDirt
    (139, 112, 75),   # 08 PatchyDirt
    (102, 137, 78),   # 09 PatchyGrassland
    (205, 184, 112),  # 10 SandYellow
    (166, 158, 139),  # 11 SandGrey
    (151, 139, 111),  # 12 SandRockStrewn
    (139, 124, 105),  # 13 SedimentaryRock
    (128, 119, 105),  # 14 SemiBarrenRock
    (225, 230, 230),  # 15 Snow
    (69, 133, 170),   # 16 WaterRunning
    (67, 126, 157),   # 17 WaterStandingFresh
    (78, 143, 178),   # 18 WaterShallowSea
    (66, 130, 166),   # 19 WaterShallowStillSea
    (45, 96, 139),    # 20 WaterDeepSea
] + [(120, 120, 120)] * 11 + [
    (195, 173, 126),  # 32 Road
], dtype=np.float32)

ROAD_COLOR = np.array((205, 184, 132), dtype=np.float32)
BUILDING_FILL = (225, 216, 194)
BUILDING_OUTLINE = (75, 68, 61)

REGIONS = {
    "city-holtburg": 0xA9B4,
    "road-dense-arwic": 0xC6A9,
    "coast-eastham": 0xCE95,
    "mountain-mount-esper": 0x18C0,
    "wilderness-center": 0x7F7F,
}


def percentile(values: list[float], p: float) -> float:
    if not values:
        return 0.0
    return float(np.percentile(np.asarray(values, dtype=np.float64), p))


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def file_identity(path: Path) -> dict[str, object]:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(1024 * 1024):
            h.update(chunk)
    return {"bytes": path.stat().st_size, "sha256": h.hexdigest()}


def measure_compact_artifact(paths: list[Path]) -> dict[str, object]:
    """Stream the exact ACP0 prototype bytes into a digest without retaining the pack."""
    started = time.perf_counter()
    digest = hashlib.sha256()
    total_bytes = 0

    def emit(payload: bytes) -> None:
        nonlocal total_bytes
        digest.update(payload)
        total_bytes += len(payload)

    emit(struct.pack("<4sII", b"ACP0", 1, len(paths)))
    for path in paths:
        name = path.name.encode("ascii")
        emit(struct.pack("<H", len(name)))
        emit(name)
        emit(struct.pack("<Q", path.stat().st_size))
        with path.open("rb") as source:
            while chunk := source.read(1024 * 1024):
                emit(chunk)

    return {
        "format": "ACP0 v1 streamed prototype bundle",
        "actual_final_bytes": total_bytes,
        "sha256": digest.hexdigest(),
        "assembly_and_sha256_ms": (time.perf_counter() - started) * 1000.0,
        "outer_compression": "none",
    }


def load_visual_acceptance(path: Path, captures: dict[str, object]) -> dict[str, object]:
    if not path.exists():
        return {
            "state": "awaiting named maintainer review",
            "maintainer": None,
            "decision": None,
            "reviewed_captures": [],
        }
    acceptance = json.loads(path.read_text(encoding="ascii"))
    if acceptance.get("state") == "pending":
        return acceptance
    if acceptance.get("state") != "accepted" or acceptance.get("decision") != "GO":
        raise ValueError(f"invalid P0 visual acceptance decision in {path}")
    if not isinstance(acceptance.get("maintainer"), str) or not acceptance["maintainer"].strip():
        raise ValueError(f"missing P0 visual acceptance maintainer in {path}")
    required = captures["review_capture_hashes"]
    reviewed = acceptance.get("reviewed_captures")
    if not isinstance(reviewed, dict) or reviewed != required:
        raise ValueError(f"P0 visual acceptance hashes do not match captures in {path}")
    return acceptance


class TerrainWorld:
    RECORD_BYTES = 245

    def __init__(self, path: Path):
        self.path = path
        self.data = path.read_bytes()
        magic, version, vertex_dim, cell_size, count, height_count = struct.unpack_from(
            "<4sIHfII", self.data, 0)
        if magic != b"ACTW" or version != 1 or vertex_dim != 9 or height_count != 256:
            raise ValueError("unsupported ACTW input")
        self.count = count
        self.cell_size = cell_size
        self.height_table = np.frombuffer(
            self.data, dtype="<f4", count=height_count, offset=22).copy()
        self.records_offset = 22 + height_count * 4
        expected = self.records_offset + count * self.RECORD_BYTES
        if expected != len(self.data):
            raise ValueError(f"ACTW size {len(self.data)} != expected {expected}")
        self.offsets: dict[int, int] = {}
        for index in range(count):
            offset = self.records_offset + index * self.RECORD_BYTES
            x, y = struct.unpack_from("<BB", self.data, offset)
            self.offsets[(x << 8) | y] = offset

    def record(self, word: int) -> tuple[np.ndarray, np.ndarray] | None:
        offset = self.offsets.get(word)
        if offset is None:
            return None
        heights = np.frombuffer(self.data, dtype=np.uint8, count=81, offset=offset + 2)
        terrain = np.frombuffer(self.data, dtype="<u2", count=81, offset=offset + 83)
        # Source storage is column-major (x * 9 + y); images are row-major (y, x).
        return heights.reshape(9, 9).T.copy(), terrain.reshape(9, 9).T.copy()


class TerrainControl:
    ENTRY_BYTES = 20

    def __init__(self, path: Path):
        self.path = path
        self.data = path.read_bytes()
        magic, version, resolution, count = struct.unpack_from("<4sIHI", self.data, 0)
        if magic != b"ACTC" or version != 3 or resolution != BLOCK_PIXELS:
            raise ValueError("unsupported ACTC input")
        self.resolution = resolution
        self.count = count
        self.entries: dict[int, tuple[int, bytes, int, int]] = {}
        offset = 14
        for index in range(count):
            entry = offset + index * self.ENTRY_BYTES
            word, kind, _pad = struct.unpack_from("<HBB", self.data, entry)
            uniform = self.data[entry + 4:entry + 8]
            comp_len, payload_offset = struct.unpack_from("<IQ", self.data, entry + 8)
            self.entries[word] = (kind, uniform, comp_len, payload_offset)

    def decode(self, word: int) -> tuple[np.ndarray, np.ndarray]:
        kind, uniform, comp_len, offset = self.entries[word]
        pixels = self.resolution * self.resolution
        if kind == 0:
            idx = np.empty((self.resolution, self.resolution, 2), dtype=np.uint8)
            wt = np.empty_like(idx)
            idx[:, :, 0] = uniform[0]
            idx[:, :, 1] = uniform[1]
            wt[:, :, 0] = uniform[2]
            wt[:, :, 1] = uniform[3]
            return idx, wt
        if kind != 1 or comp_len <= 0 or offset + comp_len > len(self.data):
            raise ValueError(f"invalid ACTC entry 0x{word:04X}")
        raw = zlib.decompress(self.data[offset:offset + comp_len])
        if len(raw) != pixels * 4:
            raise ValueError(f"bad ACTC payload size for 0x{word:04X}")
        plane = pixels * 2
        idx = np.frombuffer(raw, dtype=np.uint8, count=plane).reshape(
            self.resolution, self.resolution, 2).copy()
        wt = np.frombuffer(raw, dtype=np.uint8, count=plane, offset=plane).reshape(
            self.resolution, self.resolution, 2).copy()
        return idx, wt


class Placements:
    RECORD_BYTES = 40

    def __init__(self, path: Path):
        self.path = path
        self.data = path.read_bytes()
        magic, version, count = struct.unpack_from("<4sII", self.data, 0)
        if magic != b"ACPL" or version != 2:
            raise ValueError("unsupported ACPL input")
        self.entries: dict[int, tuple[int, int]] = {}
        for index in range(count):
            word, item_count, offset = struct.unpack_from(
                "<HIQ", self.data, 12 + index * 14)
            self.entries[word] = (item_count, offset)

    def buildings(self, word: int) -> list[dict[str, object]]:
        entry = self.entries.get(word)
        if entry is None:
            return []
        count, offset = entry
        result = []
        for index in range(count):
            pos = offset + index * self.RECORD_BYTES
            placement_id, model_id = struct.unpack_from("<II", self.data, pos)
            if placement_id >> 30 != 0:
                continue
            values = struct.unpack_from("<8f", self.data, pos + 8)
            result.append({
                "model_id": model_id,
                "x": values[0],
                "y": values[1],
                "z": values[2],
                "qw": values[3],
                "qz": values[6],
                "scale": values[7],
            })
        return result


class ModelBounds:
    def __init__(self, source: Path):
        self.source = source
        self.cache: dict[int, tuple[float, float]] = {}

    def get(self, model_id: int) -> tuple[float, float]:
        cached = self.cache.get(model_id)
        if cached is not None:
            return cached
        prefix = "setup" if model_id >> 24 == 0x02 else "gfxobj"
        path = self.source / f"{prefix}_0x{model_id:08X}.gltf"
        extent = (8.0, 8.0)
        try:
            doc = json.loads(path.read_text(encoding="utf-8"))
            mins = []
            maxs = []
            for accessor in doc.get("accessors", []):
                if accessor.get("type") != "VEC3":
                    continue
                if "min" in accessor and "max" in accessor:
                    mins.append(accessor["min"])
                    maxs.append(accessor["max"])
            if mins:
                lo = np.min(np.asarray(mins, dtype=np.float64), axis=0)
                hi = np.max(np.asarray(maxs, dtype=np.float64), axis=0)
                # Exporter.cs converts AC (x, y, z) to glTF (x, z, -y).
                # Horizontal footprint depth is therefore glTF Z, not glTF Y.
                extent = (
                    float(np.clip(hi[0] - lo[0], 2.0, 60.0)),
                    float(np.clip(hi[2] - lo[2], 2.0, 60.0)),
                )
        except (OSError, ValueError, TypeError):
            pass
        self.cache[model_id] = extent
        return extent


class Renderer:
    def __init__(self, world: TerrainWorld, control: TerrainControl,
                 placements: Placements, bounds: ModelBounds):
        self.world = world
        self.control = control
        self.placements = placements
        self.bounds = bounds

    def render_block(self, word: int, include_buildings: bool = True) -> np.ndarray:
        record = self.world.record(word)
        if record is None or word not in self.control.entries:
            return np.full((BLOCK_PIXELS, BLOCK_PIXELS, 3), PALETTE[20], dtype=np.uint8)
        height_bytes, _terrain = record
        idx, wt = self.control.decode(word)
        types0 = np.minimum(idx[:, :, 0], len(PALETTE) - 1)
        types1 = np.minimum(idx[:, :, 1], len(PALETTE) - 1)
        blend = wt[:, :, 0:1].astype(np.float32) / 255.0
        rgb = PALETTE[types0] * (1.0 - blend) + PALETTE[types1] * blend
        road = wt[:, :, 1:2].astype(np.float32) / 255.0
        rgb = rgb * (1.0 - road * 0.82) + ROAD_COLOR * (road * 0.82)

        heights = self.world.height_table[height_bytes]
        height_image = Image.fromarray(heights.astype(np.float32), mode="F").resize(
            (BLOCK_PIXELS, BLOCK_PIXELS), Image.Resampling.BILINEAR)
        smooth = np.asarray(height_image, dtype=np.float32)
        gy, gx = np.gradient(smooth, BLOCK_METERS / BLOCK_PIXELS)
        # Northwest cartographic light. The bounded modulation keeps type colors legible.
        nx = -gx
        ny = gy
        nz = np.full_like(nx, 1.8)
        norm = np.sqrt(nx * nx + ny * ny + nz * nz)
        shade = (nx * -0.55 + ny * 0.55 + nz * 0.72) / norm
        shade = np.clip(0.82 + 0.24 * shade, 0.70, 1.12)
        rgb *= shade[:, :, None]
        image = Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8), mode="RGB")
        if include_buildings:
            self._draw_buildings(image, word)
        return np.asarray(image, dtype=np.uint8).copy()

    def _draw_buildings(self, image: Image.Image, word: int) -> None:
        draw = ImageDraw.Draw(image)
        pixels_per_meter = BLOCK_PIXELS / BLOCK_METERS
        for building in self.placements.buildings(word):
            width, depth = self.bounds.get(int(building["model_id"]))
            scale = float(building["scale"])
            hw = width * scale * pixels_per_meter * 0.5
            hd = depth * scale * pixels_per_meter * 0.5
            cx = float(building["x"]) * pixels_per_meter
            cy = float(building["y"]) * pixels_per_meter
            yaw = 2.0 * math.atan2(float(building["qz"]), float(building["qw"]))
            cosine = math.cos(yaw)
            sine = math.sin(yaw)
            points = []
            for px, py in ((-hw, -hd), (hw, -hd), (hw, hd), (-hw, hd)):
                x = cx + px * cosine - py * sine
                y = cy + px * sine + py * cosine
                points.append((x, y))
            draw.polygon(points, fill=BUILDING_FILL, outline=BUILDING_OUTLINE, width=1)

    def render_region(self, center: int, radius: int = 2) -> Image.Image:
        cx = center >> 8
        cy = center & 0xFF
        side = radius * 2 + 1
        canvas = Image.new("RGB", (side * BLOCK_PIXELS, side * BLOCK_PIXELS))
        for dx in range(-radius, radius + 1):
            for dy in range(-radius, radius + 1):
                bx = cx + dx
                by = cy + dy
                if bx < 0 or bx > 254 or by < 0 or by > 254:
                    continue
                word = (bx << 8) | by
                block = self.render_block(word)
                # Source +Y is north. Flip each tile and reverse block rows.
                tile = Image.fromarray(np.flipud(block), mode="RGB")
                px = (dx + radius) * BLOCK_PIXELS
                py = (radius - dy) * BLOCK_PIXELS
                canvas.paste(tile, (px, py))
        return canvas


def landscape_coord(cell_id: int) -> tuple[int, int]:
    low = cell_id & 0xFFFF
    if low < 1 or low >= 0x100:
        raise ValueError("retail landscape coordinates require an outdoor landcell")
    bx = (cell_id >> 24) & 0xFF
    by = (cell_id >> 16) & 0xFF
    index = low - 1
    return bx * 8 + index // 8, by * 8 + index % 8


def ac_coord(grid: int) -> float:
    return (grid - GRID_ORIGIN) * COORD_STEP + COORD_BIAS


def coord_grid(value: float) -> int:
    return int(round((value - COORD_BIAS) / COORD_STEP + GRID_ORIGIN))


def coordinate_proof() -> dict[str, object]:
    cases = []
    grids = {0, 1, 7, 8, 9, 2030, 2031, 2038, 2039}
    for seam in range(8, 2040, 8):
        grids.add(seam - 1)
        grids.add(seam)
    failures = []
    for grid in sorted(grids):
        value = ac_coord(grid)
        roundtrip = coord_grid(value)
        if roundtrip != grid:
            failures.append({"grid": grid, "coord": value, "roundtrip": roundtrip})
    for cell_id in (0x00000001, 0x7F7F0040, 0xA9B40019, 0xFEFE0040):
        gx, gy = landscape_coord(cell_id)
        cases.append({
            "cell": f"0x{cell_id:08X}",
            "grid": [gx, gy],
            "coordinates": [ac_coord(gx), ac_coord(gy)],
            "roundtrip_grid": [coord_grid(ac_coord(gx)), coord_grid(ac_coord(gy))],
        })
    return {
        "rule": "grid=(landblock*8+cell); coord=(grid-1024)*0.1+0.5",
        "world_grid_bounds": [0, 2039],
        "coordinate_bounds": [ac_coord(0), ac_coord(2039)],
        "tested_grid_values": len(grids),
        "failures": failures,
        "cases": cases,
        "pass": not failures,
    }


def seam_proof(world: TerrainWorld) -> dict[str, object]:
    height_pairs = 0
    height_mismatches = 0
    terrain_pairs = 0
    terrain_mismatches = 0
    for center in REGIONS.values():
        cx = center >> 8
        cy = center & 0xFF
        for dx in range(-2, 3):
            for dy in range(-2, 3):
                word = ((cx + dx) << 8) | (cy + dy)
                record = world.record(word)
                if record is None:
                    continue
                heights, terrain = record
                right = world.record(word + 0x100)
                north = world.record(word + 1)
                if right is not None:
                    height_pairs += 9
                    terrain_pairs += 9
                    height_mismatches += int(np.count_nonzero(heights[:, -1] != right[0][:, 0]))
                    terrain_mismatches += int(np.count_nonzero(terrain[:, -1] != right[1][:, 0]))
                if north is not None:
                    height_pairs += 9
                    terrain_pairs += 9
                    height_mismatches += int(np.count_nonzero(heights[-1, :] != north[0][0, :]))
                    terrain_mismatches += int(np.count_nonzero(terrain[-1, :] != north[1][0, :]))
    return {
        "representative_height_edge_vertices": height_pairs,
        "height_mismatches": height_mismatches,
        "representative_terrain_edge_vertices": terrain_pairs,
        "terrain_mismatches": terrain_mismatches,
        "height_pass": height_mismatches == 0,
        # Terrain words can differ across a blended boundary; continuity comes from ACTC weights.
        "terrain_note": "raw classifications may differ at a blend boundary; height must be exact",
    }


def fit_font(size: int) -> ImageFont.ImageFont:
    candidates = [
        Path(os.environ.get("WINDIR", r"C:\Windows")) / "Fonts" / "segoeui.ttf",
        Path(os.environ.get("WINDIR", r"C:\Windows")) / "Fonts" / "arial.ttf",
    ]
    for path in candidates:
        try:
            return ImageFont.truetype(str(path), size)
        except OSError:
            pass
    return ImageFont.load_default()


MIP_SIZES = (128, 64, 32, 16, 8, 4, 2, 1)


def encode_png(image: Image.Image) -> bytes:
    output = BytesIO()
    image.save(output, format="PNG", optimize=True)
    return output.getvalue()


def decode_png(payload: bytes) -> Image.Image:
    with Image.open(BytesIO(payload)) as image:
        return image.convert("RGB").copy()


def encode_tile_pyramid(rgb: np.ndarray) -> list[tuple[int, bytes]]:
    base = Image.fromarray(rgb, mode="RGB")
    levels = []
    for size in MIP_SIZES:
        image = base if size == BLOCK_PIXELS else base.resize(
            (size, size), Image.Resampling.LANCZOS)
        levels.append((size, encode_png(image)))
    return levels


def render_tile_region(renderer: Renderer, center: int, radius: int = 2) -> tuple[Image.Image, int]:
    side = radius * 2 + 1
    canvas = Image.new("RGB", (side * BLOCK_PIXELS, side * BLOCK_PIXELS))
    cx = center >> 8
    cy = center & 0xFF
    payload_bytes = 0
    for row, dy in enumerate(range(radius, -radius - 1, -1)):
        for col, dx in enumerate(range(-radius, radius + 1)):
            word = ((cx + dx) << 8) | (cy + dy)
            pyramid = encode_tile_pyramid(renderer.render_block(word))
            payload_bytes += sum(len(payload) for _size, payload in pyramid)
            decoded = decode_png(pyramid[0][1]).transpose(Image.Transpose.FLIP_TOP_BOTTOM)
            canvas.paste(decoded, (col * BLOCK_PIXELS, row * BLOCK_PIXELS))
    return canvas, payload_bytes


def build_display_capture(map_image: Image.Image, size: tuple[int, int], dpi_scale: float,
                          title: str) -> tuple[Image.Image, dict[str, object]]:
    width, height = size
    image = Image.new("RGB", size, (24, 29, 34))
    draw = ImageDraw.Draw(image)
    margin = int(34 * dpi_scale)
    toolbar = int(58 * dpi_scale)
    sidebar = int(300 * dpi_scale)
    font = fit_font(max(12, int(18 * dpi_scale)))
    small = fit_font(max(10, int(14 * dpi_scale)))
    draw.rounded_rectangle(
        (margin, margin, width - margin, height - margin),
        radius=int(10 * dpi_scale), fill=(42, 49, 55), outline=(78, 87, 94), width=2)
    draw.text((margin + 18 * dpi_scale, margin + 16 * dpi_scale), title,
              fill=(235, 238, 240), font=font)
    content_top = margin + toolbar
    draw.rectangle((margin, content_top, margin + sidebar, height - margin), fill=(34, 40, 46))
    for index, label in enumerate(("Search", "Cities", "Roads", "Landmarks", "Personal markers")):
        y = content_top + int((24 + index * 40) * dpi_scale)
        draw.text((margin + 20 * dpi_scale, y), label, fill=(204, 211, 216), font=small)
    map_box = (margin + sidebar, content_top, width - margin, height - margin)
    map_w = max(1, map_box[2] - map_box[0])
    map_h = max(1, map_box[3] - map_box[1])
    map_side = max(1, min(map_w, map_h))
    fitted = map_image.resize((map_side, map_side), Image.Resampling.LANCZOS)
    x = map_box[0] + (map_w - fitted.width) // 2
    y = map_box[1] + (map_h - fitted.height) // 2
    image.paste(fitted, (x, y))
    return image, {
        "map_render_pixels": [fitted.width, fitted.height],
        "map_pixel_sha256": sha256_bytes(fitted.tobytes()),
    }


def build_captures(renderer: Renderer, capture_dir: Path) -> tuple[dict[str, object], dict[str, Image.Image]]:
    capture_dir.mkdir(parents=True, exist_ok=True)
    region_images: dict[str, Image.Image] = {}
    candidate_rows = []
    pixel_hashes = {}
    for name, center in REGIONS.items():
        compact = renderer.render_region(center)
        tile, tile_payload_bytes = render_tile_region(renderer, center)
        region_images[name] = compact
        raw = compact.tobytes()
        if tile.tobytes() != raw:
            raise AssertionError(f"PNG tile pyramid changed max-level pixels for {name}")
        compact_path = capture_dir / f"compact-{name}.png"
        tile_path = capture_dir / f"tile-{name}.png"
        compact.save(compact_path, optimize=True)
        tile.save(tile_path, optimize=True)
        pixel_hashes[name] = {
            "sha256": sha256_bytes(raw),
            "tile_pyramid_payload_bytes": tile_payload_bytes,
            "pixels_equal": True,
            "compact_capture": compact_path.name,
            "tile_capture": tile_path.name,
        }
        candidate_rows.append((name, compact, tile))

    cell = 320
    comparison = Image.new("RGB", (cell * 2, cell * len(candidate_rows)), (25, 29, 33))
    draw = ImageDraw.Draw(comparison)
    font = fit_font(15)
    for row, (name, compact, tile) in enumerate(candidate_rows):
        for col, (label, source) in enumerate((("compact", compact), ("tile", tile))):
            thumb = source.resize((cell, cell), Image.Resampling.LANCZOS)
            comparison.paste(thumb, (col * cell, row * cell))
            draw.rectangle((col * cell, row * cell, col * cell + 155, row * cell + 24), fill=(18, 22, 25))
            draw.text((col * cell + 6, row * cell + 4), f"{label}: {name}", fill="white", font=font)
    comparison.save(capture_dir / "candidate-comparison.png", optimize=True)

    primary = region_images["city-holtburg"]
    displays = [((1920, 1080), 1.0, "1080p / 100%"),
                ((2560, 1440), 1.25, "1440p / 125%"),
                ((3840, 2160), 2.0, "4K / 200%")]
    display_paths = []
    display_measurements = {}
    for size, scale, label in displays:
        path = capture_dir / f"display-{size[0]}x{size[1]}-{int(scale * 100)}pct.png"
        capture, measurement = build_display_capture(
            primary, size, scale, f"Mattekar Map - {label}")
        capture.save(path, optimize=True)
        display_paths.append(path.name)
        display_measurements[path.name] = measurement

    dpi_canvas = Image.new("RGB", (2560, 1440), (20, 24, 28))
    panels = [(1.0, "100%"), (1.25, "125%"), (1.5, "150%"), (2.0, "200%")]
    dpi_measurements = {}
    for index, (scale, label) in enumerate(panels):
        panel, measurement = build_display_capture(
            primary, (1280, 720), scale, f"DPI {label}")
        dpi_canvas.paste(panel, ((index % 2) * 1280, (index // 2) * 720))
        dpi_measurements[label] = measurement
    dpi_path = capture_dir / "dpi-comparison-2560x1440.png"
    dpi_canvas.save(dpi_path, optimize=True)

    review_paths = [capture_dir / "candidate-comparison.png",
                    *(capture_dir / name for name in display_paths), dpi_path]
    review_hashes = {path.name: file_identity(path)["sha256"] for path in review_paths}
    return {
        "candidate_comparison": "candidate-comparison.png",
        "display_captures": display_paths,
        "dpi_capture": "dpi-comparison-2560x1440.png",
        "display_measurements": display_measurements,
        "dpi_measurements": dpi_measurements,
        "region_pixel_hashes": pixel_hashes,
        "review_capture_hashes": review_hashes,
    }, region_images


def measure(renderer: Renderer, world: TerrainWorld, control: TerrainControl,
            placements: Placements, capture_evidence: dict[str, object]) -> dict[str, object]:
    representative_words = list(REGIONS.values())
    for center in list(REGIONS.values()):
        cx = center >> 8
        cy = center & 0xFF
        for dx in range(-2, 3):
            for dy in range(-2, 3):
                word = ((cx + dx) << 8) | (cy + dy)
                if word in world.offsets and word in control.entries:
                    representative_words.append(word)
    representative_words = sorted(set(representative_words))
    available_words = sorted(set(world.offsets).intersection(control.entries))
    random_words = random.Random(0x26).sample(available_words, min(512, len(available_words)))
    words = sorted(set(representative_words).union(random_words))

    render_ms = []
    compact_decode_ms = []
    tile_decode_ms = []
    tile_encode_ms = []
    tile_max_sizes = []
    tile_pyramid_sizes = []
    for word in words:
        start = time.perf_counter()
        control.decode(word)
        compact_decode_ms.append((time.perf_counter() - start) * 1000.0)
        start = time.perf_counter()
        rgb = renderer.render_block(word)
        render_ms.append((time.perf_counter() - start) * 1000.0)
        start = time.perf_counter()
        pyramid = encode_tile_pyramid(rgb)
        tile_encode_ms.append((time.perf_counter() - start) * 1000.0)
        tile_max_sizes.append(len(pyramid[0][1]))
        tile_pyramid_sizes.append(sum(len(payload) for _size, payload in pyramid))
        start = time.perf_counter()
        decoded = decode_png(pyramid[0][1]).tobytes()
        tile_decode_ms.append((time.perf_counter() - start) * 1000.0)
        if decoded != rgb.tobytes():
            raise AssertionError("tile round trip changed block pixels")

    region_ms = []
    for center in REGIONS.values():
        start = time.perf_counter()
        renderer.render_region(center)
        region_ms.append((time.perf_counter() - start) * 1000.0)

    source_bytes = world.path.stat().st_size + control.path.stat().st_size + placements.path.stat().st_size
    compact_artifact = measure_compact_artifact([world.path, control.path, placements.path])
    compact_final_bytes = int(compact_artifact["actual_final_bytes"])
    blocks = world.count
    mean_max_tile = statistics.mean(tile_max_sizes)
    mean_pyramid = statistics.mean(tile_pyramid_sizes)
    max_level_projected = int(mean_max_tile * blocks)
    mip_payload_projected = int(mean_pyramid * blocks)
    index_entries = blocks * 8
    tile_projected = mip_payload_projected + index_entries * 20 + 64
    compact_cache_blocks = 256
    control_decoded_bytes = BLOCK_PIXELS * BLOCK_PIXELS * 4
    rendered_bytes = BLOCK_PIXELS * BLOCK_PIXELS * 3
    compact_cache = compact_cache_blocks * (control_decoded_bytes + rendered_bytes)
    tile_cache = compact_cache_blocks * rendered_bytes

    return {
        "sample": {
            "total_block_count": len(words),
            "required_region_block_count": len(representative_words),
            "deterministic_uniform_random_block_count": len(random_words),
            "random_seed": "0x26",
            "world_block_count": len(available_words),
        },
        "generation": {
            "representative_render_ms_total": sum(render_ms),
            "per_block_render_ms_median": statistics.median(render_ms),
            "per_block_render_ms_p95": percentile(render_ms, 95),
            "five_by_five_region_ms_median": statistics.median(region_ms),
            "five_by_five_region_ms_p95": percentile(region_ms, 95),
            "projected_full_compact_render_seconds": statistics.mean(render_ms) * blocks / 1000.0,
            "tile_png_encode_ms_median": statistics.median(tile_encode_ms),
            "tile_png_encode_ms_p95": percentile(tile_encode_ms, 95),
            "projected_full_tile_pyramid_seconds":
                (statistics.mean(render_ms) + statistics.mean(tile_encode_ms)) * blocks / 1000.0,
        },
        "compact_candidate": {
            "actual_source_bytes": source_bytes,
            "artifact": compact_artifact,
            "components": {
                "terrain_world": world.path.stat().st_size,
                "terrain_control": control.path.stat().st_size,
                "building_placements": placements.path.stat().st_size,
            },
            "control_decode_ms_median": statistics.median(compact_decode_ms),
            "control_decode_ms_p95": percentile(compact_decode_ms, 95),
            "render_upload_bytes_per_block_rgb": rendered_bytes,
            "cache_target_blocks": compact_cache_blocks,
            "bounded_working_set_bytes": compact_cache,
        },
        "tile_candidate": {
            "codec": "lossless PNG per tile and mip",
            "mip_sizes": list(MIP_SIZES),
            "sample_max_level_payload_bytes_mean": mean_max_tile,
            "sample_max_level_payload_bytes_p95": percentile(tile_max_sizes, 95),
            "sample_full_pyramid_payload_bytes_mean": mean_pyramid,
            "sample_full_pyramid_payload_bytes_p95": percentile(tile_pyramid_sizes, 95),
            "projected_max_level_payload_bytes": max_level_projected,
            "projected_all_mips_and_index_bytes": tile_projected,
            "projection_basis": "measured 8-level lossless PNG pyramids over required regions plus a deterministic uniform random world sample; 20-byte index entries",
            "decode_ms_median": statistics.median(tile_decode_ms),
            "decode_ms_p95": percentile(tile_decode_ms, 95),
            "upload_bytes_per_block_rgb": rendered_bytes,
            "cache_target_blocks": compact_cache_blocks,
            "bounded_working_set_bytes": tile_cache,
        },
        "zoom_latency": {
            "compact_five_by_five_ms_p95": percentile(region_ms, 95),
            "tile_estimated_25_block_decode_ms_p95": percentile(tile_decode_ms, 95) * 25.0,
        },
        "hard_limits": {
            "target_bytes": 750 * 1024 * 1024,
            "release_ceiling_bytes": 1536 * 1024 * 1024,
            "compact_under_target": compact_final_bytes < 750 * 1024 * 1024,
            "tile_projection_under_target": tile_projected < 750 * 1024 * 1024,
            "tile_projection_under_ceiling": tile_projected < 1536 * 1024 * 1024,
        },
        "candidate_pixel_equality": all(
            item["pixels_equal"]
            for item in capture_evidence["region_pixel_hashes"].values()
        ),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--capture-dir", type=Path, default=DEFAULT_CAPTURE)
    parser.add_argument("--report", type=Path, default=DEFAULT_REPORT)
    parser.add_argument("--acceptance", type=Path, default=DEFAULT_ACCEPTANCE)
    args = parser.parse_args()

    started = time.perf_counter()
    world = TerrainWorld(args.source / "terrain_world.bin")
    control = TerrainControl(args.source / "terrain_control.bin")
    placements = Placements(args.source / "landblock_objects.bin")
    renderer = Renderer(world, control, placements, ModelBounds(args.source))

    captures, _region_images = build_captures(renderer, args.capture_dir)
    measurements = measure(renderer, world, control, placements, captures)
    report = {
        "schema": 1,
        "adr": "0026",
        "phase": "P0",
        "generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "style": {
            "name": "p0-cartographic-v1",
            "pixels_per_landblock": BLOCK_PIXELS,
            "meters_per_pixel": BLOCK_METERS / BLOCK_PIXELS,
            "north_up": True,
            "retail_texture_pixels_consumed": False,
            "retail_derived_metadata_consumed": True,
            "layers": ["terrain classification", "road weight", "hillshade", "building bounds"],
        },
        "inputs": {
            "terrain_world": file_identity(world.path),
            "terrain_control": file_identity(control.path),
            "landblock_objects": file_identity(placements.path),
            "landblock_count": world.count,
        },
        "regions": {name: f"0x{word:04X}" for name, word in REGIONS.items()},
        "coordinate_proof": coordinate_proof(),
        "seam_proof": seam_proof(world),
        "captures": captures,
        "measurements": measurements,
        "selection": {
            "representation": "compact ACTW/ACTC/ACPL bundle with on-demand block rendering",
            "reason": "lossless-equivalent accepted pixels and substantially lower artifact size, at the measured cost of a 2.3x larger cache and slower 25-block zoom than the PNG tile pyramid",
            "pack_layout": "ACP0 v1 header plus exact ACTW, ACTC, and ACPL payloads",
            "compression": "no outer compression; ACTC retains its source-native zlib records",
            "cache_target_blocks": 256,
        },
        "visual_acceptance": load_visual_acceptance(args.acceptance, captures),
        "elapsed_seconds": time.perf_counter() - started,
    }
    manifest_io.write_json_atomic(str(args.report), report, indent=2,
                                  encoding="ascii", trailing_newline=True)
    print(json.dumps({
        "report": str(args.report),
        "capture_dir": str(args.capture_dir),
        "elapsed_seconds": report["elapsed_seconds"],
        "compact_bytes": measurements["compact_candidate"]["artifact"]["actual_final_bytes"],
        "tile_projected_bytes": measurements["tile_candidate"]["projected_all_mips_and_index_bytes"],
        "coordinate_pass": report["coordinate_proof"]["pass"],
        "height_seam_pass": report["seam_proof"]["height_pass"],
    }, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
