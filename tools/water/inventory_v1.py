"""Validate the frozen ADR 0031 P0-A direct-DAT water source inventory."""

from __future__ import annotations

import argparse
import copy
import hashlib
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition import strict_json


REPORT_SCHEMA = "mattekar.water-source-inventory.v1"
SOURCE_SCHEMA = "mattekar.water-source-corpus.v1"
SOURCE_DOMAIN = b"MATTEKAR-WATER-SOURCE-CORPUS-V1\0"
EXPECTED_RECORD_DOMAINS = {
    "cell-envcell",
    "cell-landblock",
    "cell-landblock-info",
    "portal-environment-referenced",
    "portal-region",
    "portal-surface-referenced",
}
EXPECTED_GAPS = {
    "accepted ACWB ACWT and ACWM bytes schemas and bounds",
    "accepted exterior coverage interpolation triangle ownership and shoreline iso-boundary",
    "accepted body class thresholds overrides and stable body region tile identities",
    "accepted EnvCell ordinary-water special-fluid NotFluid and Unknown registry",
    "accepted Classic reference matrix and live ownership evidence",
    "accepted parser mesh component tile reflection field stamp memory and generation limits",
}
SURFACE_CATALOG_FIELDS = [
    "classification",
    "color_value",
    "diffuse_millionths",
    "envcell_slot_use_count",
    "luminosity_millionths",
    "original_palette_id",
    "original_texture_id",
    "polygon_side_use_count",
    "surface_id",
    "surface_type",
    "translucency_millionths",
]


class InventoryError(ValueError):
    """The ADR 0031 source inventory is malformed or internally inconsistent."""


def _fail(message: str) -> None:
    raise InventoryError(message)


def _uint(value: object, label: str, maximum: int = strict_json.U64_MAX) -> int:
    try:
        return strict_json.uint(value, label, maximum)
    except strict_json.StrictJsonError as exc:
        raise InventoryError(str(exc)) from exc


def _members(value: object, expected: set[str], label: str) -> dict[str, object]:
    try:
        strict_json.require_members(value, expected, label)
    except strict_json.StrictJsonError as exc:
        raise InventoryError(str(exc)) from exc
    return value


def _hex_u32(value: object, label: str) -> int:
    if (not isinstance(value, str) or len(value) != 10 or
            not value.startswith("0x") or
            any(character not in "0123456789ABCDEF" for character in value[2:])):
        _fail(f"{label} must be canonical 0x plus eight uppercase hex digits")
    return int(value[2:], 16)


def _record_sets(value: object) -> list[dict[str, object]]:
    if not isinstance(value, list) or len(value) != len(EXPECTED_RECORD_DOMAINS):
        _fail("source_basis.record_sets does not contain the six v1 source domains")
    result = []
    seen: set[str] = set()
    for row in value:
        row = _members(
            row,
            {"domain", "payload_bytes", "record_count", "sha256", "unconsumed_bytes"},
            "water source record set",
        )
        domain = row["domain"]
        if not isinstance(domain, str) or domain not in EXPECTED_RECORD_DOMAINS:
            _fail("water source record set has an unknown domain")
        if domain in seen:
            _fail("water source record set domain is duplicated")
        seen.add(domain)
        try:
            digest = strict_json.hex32(row["sha256"], f"{domain} sha256")
        except strict_json.StrictJsonError as exc:
            raise InventoryError(str(exc)) from exc
        result.append({
            "domain": domain,
            "payload_bytes": _uint(row["payload_bytes"], f"{domain} payload_bytes"),
            "record_count": _uint(
                row["record_count"], f"{domain} record_count", 0xFFFFFFFF
            ),
            "sha256": digest,
            "unconsumed_bytes": _uint(
                row["unconsumed_bytes"], f"{domain} unconsumed_bytes"
            ),
        })
    if seen != EXPECTED_RECORD_DOMAINS:
        _fail("water source record set domains are incomplete")
    if [row["domain"] for row in result] != sorted(EXPECTED_RECORD_DOMAINS):
        _fail("water source record sets are not in canonical domain order")
    return result


def source_identity(record_sets: list[dict[str, object]]) -> str:
    """Reproduce the source identity emitted by datpipe."""
    digest = hashlib.sha256()
    digest.update(SOURCE_DOMAIN)
    for row in sorted(record_sets, key=lambda item: item["domain"]):
        domain = row["domain"].encode("ascii")
        digest.update(struct.pack("<I", len(domain)))
        digest.update(domain)
        digest.update(struct.pack("<I", row["record_count"]))
        digest.update(struct.pack("<Q", row["payload_bytes"]))
        digest.update(row["sha256"])
        digest.update(struct.pack("<Q", row["unconsumed_bytes"]))
    return digest.hexdigest()


def _validate_exterior(value: object) -> dict[str, object]:
    exterior = _members(
        value,
        {
            "components",
            "duplicate_global_sample_conflict_count",
            "duplicate_global_sample_count",
            "landblock_type_0x10_classes",
            "landblock_count",
            "raw_cell_type_0x10_classes",
            "record_vertex_count",
            "record_type_0x10_vertex_count",
            "terrain_type_counts",
            "type_0x10_component_count",
            "unique_non_type_0x10_sample_count",
            "unique_global_sample_count",
            "unique_type_0x10_sample_count",
            "water_terrain_type",
        },
        "water exterior inventory",
    )
    landblocks = _uint(exterior["landblock_count"], "landblock_count", 0xFFFFFFFF)
    vertices = _uint(exterior["record_vertex_count"], "record_vertex_count")
    type_0x10_vertices = _uint(
        exterior["record_type_0x10_vertex_count"], "record_type_0x10_vertex_count"
    )
    if vertices != landblocks * 81:
        _fail("record vertex denominator does not close over 9x9 landblocks")

    for key, factor in (
        ("landblock_type_0x10_classes", 1),
        ("raw_cell_type_0x10_classes", 64),
    ):
        classes = _members(
            exterior[key],
            {"all_type_0x10", "mixed_type_0x10", "no_type_0x10"},
            key,
        )
        if sum(_uint(raw, f"{key}.{name}") for name, raw in classes.items()) != landblocks * factor:
            _fail(f"{key} does not close over its source denominator")

    terrain_rows = exterior["terrain_type_counts"]
    if not isinstance(terrain_rows, list) or len(terrain_rows) != 32:
        _fail("terrain_type_counts must contain all 32 five-bit identities")
    terrain_total = 0
    type_0x10_count = None
    for expected_type, row in enumerate(terrain_rows):
        row = _members(
            row,
            {"classification", "name", "terrain_type", "vertex_count"},
            "terrain type row",
        )
        terrain_type = _uint(row["terrain_type"], "terrain_type", 31)
        if terrain_type != expected_type:
            _fail("terrain type rows are not in canonical identity order")
        if not isinstance(row["name"], str) or not row["name"].isascii():
            _fail("terrain type name is not ASCII text")
        expected_class = "OrdinaryWater" if terrain_type == 0x10 else "Unknown"
        if row["classification"] != expected_class:
            _fail("terrain type classification exceeds the P0-A evidence boundary")
        count = _uint(row["vertex_count"], "terrain type vertex_count")
        terrain_total += count
        if terrain_type == 0x10:
            type_0x10_count = count
    if terrain_total != vertices or type_0x10_count != type_0x10_vertices:
        _fail("terrain type counts do not close over the vertex denominator")
    if exterior["water_terrain_type"] != 0x10:
        _fail("the managed exterior water identity is not type 0x10")

    unique_samples = _uint(
        exterior["unique_global_sample_count"], "unique_global_sample_count"
    )
    unique_type_0x10 = _uint(
        exterior["unique_type_0x10_sample_count"], "unique_type_0x10_sample_count"
    )
    unique_non_type = _uint(
        exterior["unique_non_type_0x10_sample_count"],
        "unique_non_type_0x10_sample_count",
    )
    duplicates = _uint(
        exterior["duplicate_global_sample_count"], "duplicate_global_sample_count"
    )
    conflicts = _uint(
        exterior["duplicate_global_sample_conflict_count"],
        "duplicate_global_sample_conflict_count",
    )
    if unique_type_0x10 + unique_non_type != unique_samples:
        _fail("type 0x10 and non-type 0x10 samples do not partition the global grid")
    if unique_samples + duplicates != vertices:
        _fail("global samples and duplicates do not close over record vertices")
    if conflicts != 0:
        _fail("shared landblock-edge samples disagree")
    if unique_type_0x10 > type_0x10_vertices:
        _fail("unique type 0x10 samples exceed record-local type 0x10 vertices")

    components = exterior["components"]
    component_count = _uint(
        exterior["type_0x10_component_count"], "type_0x10_component_count", 0xFFFFFFFF
    )
    if not isinstance(components, list) or len(components) != component_count:
        _fail("component rows do not match the type 0x10 component denominator")
    component_samples = 0
    ordering = []
    for row in components:
        row = _members(
            row,
            {
                "classification",
                "maximum_adjacent_elevation_delta_millimeters",
                "maximum_elevation_millimeters",
                "maximum_x",
                "maximum_y",
                "minimum_elevation_millimeters",
                "minimum_x",
                "minimum_y",
                "nonzero_elevation_edge_count",
                "sample_count",
                "seed_x",
                "seed_y",
                "type_0x10_edge_count",
                "type_0x10_missing_edge_count",
                "type_0x10_non_type_0x10_edge_count",
            },
            "water component row",
        )
        if row["classification"] != "unclassified-type-0x10-component":
            _fail("P0-A component row makes an accepted body-class claim")
        count = _uint(row["sample_count"], "component sample_count", 0xFFFFFFFF)
        if count == 0:
            _fail("water component is empty")
        seed_x = _uint(row["seed_x"], "component seed_x", 0xFFFFFFFF)
        seed_y = _uint(row["seed_y"], "component seed_y", 0xFFFFFFFF)
        ordering.append((-count, seed_x, seed_y))
        component_samples += count
        for low, high in (
            ("minimum_x", "maximum_x"),
            ("minimum_y", "maximum_y"),
            ("minimum_elevation_millimeters", "maximum_elevation_millimeters"),
        ):
            if not isinstance(row[low], int) or not isinstance(row[high], int) or row[low] > row[high]:
                _fail(f"water component has an invalid {low}/{high} range")
        if not row["minimum_x"] <= seed_x <= row["maximum_x"]:
            _fail("component seed_x lies outside its component bounds")
        if not row["minimum_y"] <= seed_y <= row["maximum_y"]:
            _fail("component seed_y lies outside its component bounds")
        non_type_edges = _uint(
            row["type_0x10_non_type_0x10_edge_count"],
            "type_0x10_non_type_0x10_edge_count",
        )
        missing_edges = _uint(
            row["type_0x10_missing_edge_count"], "type_0x10_missing_edge_count"
        )
        type_0x10_edges = _uint(
            row["type_0x10_edge_count"], "type_0x10_edge_count"
        )
        nonzero_edges = _uint(
            row["nonzero_elevation_edge_count"], "nonzero_elevation_edge_count"
        )
        _uint(
            row["maximum_adjacent_elevation_delta_millimeters"],
            "maximum_adjacent_elevation_delta_millimeters",
        )
        if nonzero_edges > type_0x10_edges:
            _fail("nonzero gradient edges exceed the component edge denominator")
        if 4 * count != 2 * type_0x10_edges + non_type_edges + missing_edges:
            _fail("component edge counts do not conserve four-neighbor adjacency")
    if component_samples != unique_type_0x10:
        _fail("component rows do not close over unique type 0x10 samples")
    if ordering != sorted(ordering):
        _fail("component rows are not in canonical size/seed order")
    return exterior


def _validate_interior(value: object) -> dict[str, object]:
    interior = _members(
        value,
        {
            "classification_status",
            "envcell_record_count",
            "envcell_surface_slot_count",
            "envcell_without_landblock_info_count",
            "invalid_polygon_surface_index_count",
            "missing_cell_structure_count",
            "missing_environment_count",
            "missing_referenced_surface_count",
            "orphan_envcell_count",
            "polygon_side_reference_count",
            "real_envcell_count",
            "referenced_environment_count",
            "referenced_surface_count",
            "shape_surface_variant_count",
            "surface_catalog_fields",
            "surface_catalog_rows",
        },
        "water interior inventory",
    )
    if interior["classification_status"] != (
            "registry-required-all-surface-identities-unknown"):
        _fail("interior classification boundary changed")
    records = _uint(interior["envcell_record_count"], "envcell_record_count")
    real = _uint(interior["real_envcell_count"], "real_envcell_count")
    orphan = _uint(interior["orphan_envcell_count"], "orphan_envcell_count")
    if real + orphan != records:
        _fail("real and orphan EnvCells do not partition the source records")
    for label in (
        "envcell_without_landblock_info_count",
        "invalid_polygon_surface_index_count",
        "missing_cell_structure_count",
        "missing_environment_count",
        "missing_referenced_surface_count",
    ):
        if _uint(interior[label], label) != 0:
            _fail(f"frozen retail inventory has nonzero {label}")

    if interior["surface_catalog_fields"] != SURFACE_CATALOG_FIELDS:
        _fail("surface catalog field vector is not canonical")
    catalog = interior["surface_catalog_rows"]
    surface_count = _uint(
        interior["referenced_surface_count"], "referenced_surface_count", 0xFFFFFFFF
    )
    if not isinstance(catalog, list) or len(catalog) != surface_count:
        _fail("surface catalog does not close over referenced Surface DIDs")
    field = {name: index for index, name in enumerate(SURFACE_CATALOG_FIELDS)}
    ids = []
    slot_uses = 0
    polygon_uses = 0
    for row in catalog:
        if not isinstance(row, list) or len(row) != len(SURFACE_CATALOG_FIELDS):
            _fail("surface catalog row does not match its field vector")
        if row[field["classification"]] != "Unknown":
            _fail("P0-A surface catalog makes a registry classification claim")
        surface_id = _hex_u32(row[field["surface_id"]], "surface_id")
        _hex_u32(row[field["original_palette_id"]], "original_palette_id")
        _hex_u32(row[field["original_texture_id"]], "original_texture_id")
        if surface_id >> 24 != 0x08:
            _fail("surface catalog contains a non-Surface DID")
        ids.append(surface_id)
        slot_uses += _uint(
            row[field["envcell_slot_use_count"]], "envcell_slot_use_count"
        )
        polygon_uses += _uint(
            row[field["polygon_side_use_count"]], "polygon_side_use_count"
        )
        _uint(row[field["surface_type"]], "surface_type", 0xFFFFFFFF)
        _uint(row[field["color_value"]], "color_value", 0xFFFFFFFF)
        for label in (
            "diffuse_millionths", "luminosity_millionths", "translucency_millionths"
        ):
            if not isinstance(row[field[label]], int):
                _fail(f"{label} must be an integer")
    if ids != sorted(ids) or len(ids) != len(set(ids)):
        _fail("surface catalog is not in unique canonical DID order")
    if slot_uses != _uint(interior["envcell_surface_slot_count"], "envcell_surface_slot_count"):
        _fail("surface slot uses do not close over the interior denominator")
    if polygon_uses != _uint(
            interior["polygon_side_reference_count"], "polygon_side_reference_count"):
        _fail("polygon surface uses do not close over the interior denominator")
    return interior


def validate_bytes(data: bytes) -> dict[str, object]:
    try:
        report = strict_json.loads(data)
    except strict_json.StrictJsonError as exc:
        raise InventoryError(str(exc)) from exc
    report = _members(
        report,
        {
            "exterior",
            "interior",
            "report_identity_sha256",
            "schema",
            "source_basis",
            "source_identity_sha256",
            "unresolved_evidence",
        },
        "water source inventory",
    )
    if report["schema"] != REPORT_SCHEMA:
        _fail("water source inventory schema is not v1")
    if data != strict_json.canonical_bytes(report, label="water source inventory"):
        _fail("water source inventory is not canonical JSON")
    exterior = _validate_exterior(report["exterior"])
    interior = _validate_interior(report["interior"])

    source_basis = _members(
        report["source_basis"],
        {"normalization", "record_sets", "schema"},
        "water source_basis",
    )
    if source_basis["schema"] != SOURCE_SCHEMA:
        _fail("water source corpus schema is not v1")
    if source_basis["normalization"] != (
            "ascending uint32 record id, uint32 payload length, exact decompressed DAT record bytes"):
        _fail("water source normalization changed")
    rows = _record_sets(source_basis["record_sets"])
    if any(row["record_count"] == 0 or row["payload_bytes"] == 0 for row in rows):
        _fail("water source record set has an empty denominator")
    if any(row["unconsumed_bytes"] != 0 for row in rows):
        _fail("a water source parser left unconsumed DAT record bytes")
    if report["source_identity_sha256"] != source_identity(rows):
        _fail("water source identity does not reproduce from the frozen record sets")
    by_domain = {row["domain"]: row for row in rows}
    if by_domain["cell-landblock"]["record_count"] != exterior["landblock_count"]:
        _fail("landblock metric denominator disagrees with its source record set")
    if by_domain["cell-envcell"]["record_count"] != interior["envcell_record_count"]:
        _fail("EnvCell metric denominator disagrees with its source record set")
    if by_domain["portal-environment-referenced"]["record_count"] != interior["referenced_environment_count"]:
        _fail("Environment metric denominator disagrees with its source record set")
    if by_domain["portal-surface-referenced"]["record_count"] != interior["referenced_surface_count"]:
        _fail("Surface metric denominator disagrees with its source record set")
    if by_domain["portal-region"]["record_count"] != 1:
        _fail("water source corpus must bind exactly one Region record")

    gaps = report["unresolved_evidence"]
    if not isinstance(gaps, list) or len(gaps) != len(EXPECTED_GAPS) or set(gaps) != EXPECTED_GAPS:
        _fail("P0-A source inventory does not preserve every declared evidence gap")

    try:
        report_identity = strict_json.hex32(
            report["report_identity_sha256"], "report_identity_sha256"
        ).hex()
    except strict_json.StrictJsonError as exc:
        raise InventoryError(str(exc)) from exc
    identity_basis = copy.deepcopy(report)
    del identity_basis["report_identity_sha256"]
    expected_identity = hashlib.sha256(
        strict_json.canonical_bytes(identity_basis, label="water inventory identity basis")
    ).hexdigest()
    if report_identity != expected_identity:
        _fail("whole-report identity does not reproduce from the canonical inventory")
    return report


def validate_path(path: Path) -> dict[str, object]:
    try:
        return validate_bytes(path.read_bytes())
    except OSError as exc:
        raise InventoryError(f"cannot read {path}: {exc}") from exc


def compare_paths(committed_path: Path, generated_path: Path) -> dict[str, object]:
    committed = validate_path(committed_path)
    generated = validate_path(generated_path)
    try:
        if committed_path.read_bytes() != generated_path.read_bytes():
            _fail("generated water source inventory differs from the committed report")
    except OSError as exc:
        raise InventoryError(f"cannot compare inventory reports: {exc}") from exc
    return generated


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--generated", type=Path)
    args = parser.parse_args()
    try:
        report = (
            compare_paths(args.report, args.generated)
            if args.generated is not None
            else validate_path(args.report)
        )
    except InventoryError as exc:
        print(f"water-source-inventory: FAIL {exc}", file=sys.stderr)
        return 2
    print(f"water-source-inventory: PASS source={report['source_identity_sha256']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
