"""ADR 0031 P0-B water contracts_v1 source-inventory readers.

Adapters that read the frozen source_inventory_v1.json census and derive the
registry expectations and measurements the fixture and validator bind against.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.water._contracts_layout import *  # noqa: F401,F403
from tools.water._contracts_codec import _fail


def _source_surface_ids() -> list[int]:
    try:
        document = json.loads((ROOT / SOURCE_INVENTORY_PATH).read_text(
            encoding="ascii"
        ))
        interior = document["interior"]
        fields = interior["surface_catalog_fields"]
        rows = interior["surface_catalog_rows"]
        surface_index = fields.index("surface_id")
        classification_index = fields.index("classification")
        surface_ids = [int(row[surface_index], 16) for row in rows]
    except (OSError, ValueError, KeyError, TypeError) as exc:
        raise ContractError(f"cannot read source Surface catalog: {exc}") from exc
    if (len(surface_ids) != interior.get("referenced_surface_count") or
            len(surface_ids) != len(set(surface_ids)) or
            surface_ids != sorted(surface_ids) or
            any(row[classification_index] != "Unknown" for row in rows)):
        _fail("source Surface catalog is incomplete, unsorted, or preclassified")
    return surface_ids


def _source_terrain_rows() -> list[dict[str, object]]:
    try:
        document = json.loads((ROOT / SOURCE_INVENTORY_PATH).read_text(
            encoding="ascii"
        ))
        rows = document["exterior"]["terrain_type_counts"]
    except (OSError, ValueError, KeyError, TypeError) as exc:
        raise ContractError(f"cannot read source terrain catalog: {exc}") from exc
    if ([row.get("terrain_type") for row in rows] != list(range(32)) or
            any(row.get("classification") not in ("OrdinaryWater", "Unknown")
                for row in rows) or
            [row.get("terrain_type") for row in rows
             if row.get("classification") == "OrdinaryWater"] != [16]):
        _fail("source terrain catalog classification is not the frozen P0-A set")
    return rows


def _source_registry_expectations() -> dict[str, tuple[IntEnum, IntEnum, IntEnum, int]]:
    expected = {}
    for row in _source_terrain_rows():
        terrain_type = row["terrain_type"]
        if row["classification"] == "OrdinaryWater":
            disposition = RegistryDisposition.ORDINARY_WATER
            special = SpecialFluid.NONE
            route = RouteCapability.DEDICATED_ELIGIBLE
        else:
            disposition = RegistryDisposition.UNKNOWN
            special = (SpecialFluid.SEA_SLIME if row.get("name") == "SeaSlime"
                       else SpecialFluid.NONE)
            route = RouteCapability.EXISTING_OWNER_ONLY
        expected[f"terrain/{terrain_type:02x}"] = (
            disposition, special, route, terrain_type,
        )
    for surface_id in _source_surface_ids():
        expected[f"envcell/surface/{surface_id:08x}"] = (
            RegistryDisposition.UNKNOWN, SpecialFluid.NONE,
            RouteCapability.EXISTING_OWNER_ONLY, surface_id,
        )
    return expected


def _source_measurements() -> dict[str, int]:
    try:
        document = json.loads((ROOT / SOURCE_INVENTORY_PATH).read_text(
            encoding="ascii"
        ))
        exterior = document["exterior"]
        components = exterior["components"]
    except (OSError, ValueError, KeyError, TypeError) as exc:
        raise ContractError(f"cannot read source water measurements: {exc}") from exc
    return {
        "component_count": exterior["type_0x10_component_count"],
        "largest_component_sample_count": max(
            row["sample_count"] for row in components
        ),
        "maximum_component_width_samples": max(
            row["maximum_x"] - row["minimum_x"] + 1 for row in components
        ),
        "maximum_component_height_samples": max(
            row["maximum_y"] - row["minimum_y"] + 1 for row in components
        ),
        "maximum_adjacent_elevation_delta_mm": max(
            row["maximum_adjacent_elevation_delta_millimeters"]
            for row in components
        ),
        "mixed_source_cell_count": exterior[
            "raw_cell_type_0x10_classes"
        ]["mixed_type_0x10"],
        "source_landblock_count": exterior["landblock_count"],
        "type_0x10_unique_sample_count": exterior["unique_type_0x10_sample_count"],
    }
