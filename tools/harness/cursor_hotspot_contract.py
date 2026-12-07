#!/usr/bin/env python3
"""Validate the authored cursor hotspot matrix independently of runtime resolution.

The product catalog owns each mapping's native hotspot. DatPipe scales that point
with round-half-up arithmetic for every platform-DPI/accessibility bucket. This
module reconstructs the 17 x 4 x 4 matrix from the checked-in product catalog and
requires generated source manifests and Win32 artwork oracles to match it exactly.
"""

from __future__ import annotations

import json
from pathlib import Path


PRODUCT_DPI_BUCKETS = (96, 120, 144, 192)
ACCESSIBILITY_SCALE_BUCKETS = (100, 125, 150, 200)
NATIVE_AND_150_DPI_BUCKETS = (96, 144)
NATIVE_ACCESSIBILITY_SCALE = 100
EXPECTED_MAPPING_COUNT = 17
EXPECTED_VARIANT_COUNT = (
    EXPECTED_MAPPING_COUNT * len(PRODUCT_DPI_BUCKETS) *
    len(ACCESSIBILITY_SCALE_BUCKETS)
)

PRODUCT_DATA = Path(__file__).resolve().parents[1] / "product_data"
CATALOG_PATH = PRODUCT_DATA / "cursor-catalog-v1.json"
WIN32_ORACLE_PATH = PRODUCT_DATA / "cursor-win32-fingerprints-v1.json"


def scale_value(value: int, platform_dpi: int,
                accessibility_scale_percent: int) -> int:
    """Mirror DatPipe's integer round-half-up cursor geometry scaling."""
    numerator = platform_dpi * accessibility_scale_percent
    denominator = 96 * 100
    return (value * numerator + denominator // 2) // denominator


def _catalog_hotspots(catalog: dict) -> dict[str, tuple[int, int]]:
    if catalog.get("schema") != "mattekar.product.cursor-catalog.v1":
        raise RuntimeError("cursor product catalog has an invalid schema")
    if tuple(catalog.get("platform_dpi", ())) != PRODUCT_DPI_BUCKETS:
        raise RuntimeError("cursor product DPI buckets drifted")
    if (tuple(catalog.get("accessibility_scale_percent", ())) !=
            ACCESSIBILITY_SCALE_BUCKETS):
        raise RuntimeError("cursor accessibility-scale buckets drifted")
    mappings = catalog.get("mappings")
    if not isinstance(mappings, list) or len(mappings) != EXPECTED_MAPPING_COUNT:
        raise RuntimeError("cursor product catalog has an invalid mapping count")
    hotspots = {}
    for mapping in mappings:
        try:
            key = mapping["key"]
            hotspot_values = mapping["hotspot"]
        except (KeyError, TypeError) as exc:
            raise RuntimeError("cursor product catalog has malformed hotspot data") from exc
        if (not isinstance(key, str) or not key or
                not isinstance(hotspot_values, list) or
                any(type(value) is not int for value in hotspot_values)):
            raise RuntimeError("cursor product catalog has malformed hotspot data")
        hotspot = tuple(hotspot_values)
        if key in hotspots:
            raise RuntimeError(f"duplicate cursor product mapping: {key}")
        if len(hotspot) != 2 or any(value < 0 for value in hotspot):
            raise RuntimeError(f"cursor product mapping {key} has an invalid hotspot")
        hotspots[key] = hotspot
    return hotspots


POINTER_TIP_ROLES = frozenset(("Arrow", "Action"))


def _catalog_roles(catalog: dict) -> dict[str, str]:
    return {mapping["key"]: mapping.get("role") for mapping in catalog["mappings"]}


def require_hotspot_placement(key: tuple[str, int, int], role: str,
                              hotspot: tuple[int, int], width: int, height: int) -> None:
    """Require the click point to sit where the artwork points (issue #2622).

    The arrow/action family points with its top-left tip: retail's
    ClientUISystem_UpdateCursorState applies those DIDs with hotspot (0, 0).
    Every other cursor -- the target-mode crosshairs (retail applies the
    28x28 one at (14, 14)), drag, resize and text -- clicks at its centre, to
    within one native pixel (scaled with the variant).
    """
    if role in POINTER_TIP_ROLES:
        if hotspot != (0, 0):
            raise RuntimeError(
                f"cursor variant {key} ({role}) hotspot {hotspot} is not its top-left tip")
        return
    # Doubled coordinates keep the half-pixel centre of an odd size integral.
    tolerance = 2 * -(-key[1] * key[2] // (96 * 100))
    if (abs(2 * hotspot[0] - width) > tolerance or
            abs(2 * hotspot[1] - height) > tolerance):
        raise RuntimeError(
            f"cursor variant {key} ({role}) hotspot {hotspot} is not the centre of "
            f"its {width}x{height} artwork")


def expected_hotspot_matrix(catalog: dict) -> dict[tuple[str, int, int], tuple[int, int]]:
    """Return every catalog mapping's expected hotspot in all 16 scale buckets."""
    native = _catalog_hotspots(catalog)
    return {
        (mapping, dpi, scale): (
            scale_value(hotspot[0], dpi, scale),
            scale_value(hotspot[1], dpi, scale),
        )
        for mapping, hotspot in native.items()
        for dpi in PRODUCT_DPI_BUCKETS
        for scale in ACCESSIBILITY_SCALE_BUCKETS
    }


def validate_variant_geometry(variants: list, catalog: dict) -> dict:
    """Validate a DatPipe/oracle variant list against the independent catalog formula."""
    expected = expected_hotspot_matrix(catalog)
    roles = _catalog_roles(catalog)
    observed = {}
    for entry in variants:
        try:
            mapping = entry["mapping"]
            dpi = entry["platform_dpi"]
            scale = entry["accessibility_scale_percent"]
            hotspot_values = entry["hotspot"]
            width = entry["width"]
            height = entry["height"]
        except (KeyError, TypeError) as exc:
            raise RuntimeError("cursor variant has malformed geometry") from exc
        if (not isinstance(mapping, str) or not mapping
                or type(dpi) is not int or type(scale) is not int
                or type(width) is not int or type(height) is not int
                or not isinstance(hotspot_values, list)
                or any(type(value) is not int for value in hotspot_values)):
            raise RuntimeError("cursor variant has malformed geometry")
        key = (mapping, dpi, scale)
        hotspot = tuple(hotspot_values)
        if key in observed:
            raise RuntimeError(f"duplicate cursor variant geometry key: {key}")
        if key not in expected:
            raise RuntimeError(f"cursor variant has an undeclared catalog key: {key}")
        if hotspot != expected[key]:
            raise RuntimeError(
                f"cursor variant {key} hotspot {hotspot} != expected {expected[key]}")
        if (width <= 0 or height <= 0 or hotspot[0] >= width or
                hotspot[1] >= height):
            raise RuntimeError(f"cursor variant {key} has incoherent dimensions/hotspot")
        require_hotspot_placement(key, roles[mapping], hotspot, width, height)
        observed[key] = entry
    missing = sorted(set(expected) - set(observed))
    if missing:
        raise RuntimeError(f"cursor variant geometry matrix is incomplete; first missing={missing[0]}")
    return observed


def validate_win32_oracle(record: dict, catalog: dict) -> dict:
    """Validate the complete checked-in Win32 oracle and return fingerprints by key."""
    if (record.get("schema") != "mattekar.cursor-win32-fingerprints.v1" or
            record.get("variant_count") != EXPECTED_VARIANT_COUNT):
        raise RuntimeError("cursor Win32 fingerprint oracle has an invalid schema or count")
    for field in ("source_identity", "bindings_digest"):
        value = record.get(field)
        if (not isinstance(value, str) or len(value) != 64 or
                any(character not in "0123456789abcdefABCDEF" for character in value)):
            raise RuntimeError(f"cursor Win32 fingerprint oracle has an invalid {field}")
    variants = record.get("variants")
    if not isinstance(variants, list) or len(variants) != EXPECTED_VARIANT_COUNT:
        raise RuntimeError("cursor Win32 fingerprint oracle has an invalid variant list")
    entries = validate_variant_geometry(variants, catalog)
    fingerprints = {}
    for key, entry in entries.items():
        try:
            fingerprint_value = entry["win32_fingerprint"]
            source_hash = entry["source_actx_sha256"]
        except (KeyError, TypeError, ValueError) as exc:
            raise RuntimeError(f"cursor Win32 oracle entry {key} is malformed") from exc
        if not isinstance(fingerprint_value, str):
            raise RuntimeError(f"cursor Win32 oracle entry {key} has a malformed fingerprint")
        if not isinstance(source_hash, str):
            raise RuntimeError(f"cursor Win32 oracle entry {key} has an invalid source hash")
        try:
            fingerprint = int(fingerprint_value, 0)
        except ValueError as exc:
            raise RuntimeError(
                f"cursor Win32 oracle entry {key} has a malformed fingerprint") from exc
        if not (0 < fingerprint <= 0xFFFFFFFFFFFFFFFF):
            raise RuntimeError(f"cursor Win32 oracle entry {key} has an invalid fingerprint")
        if (len(source_hash) != 64 or
                any(character not in "0123456789abcdefABCDEF" for character in source_hash)):
            raise RuntimeError(f"cursor Win32 oracle entry {key} has an invalid source hash")
        fingerprints[key] = fingerprint
    return fingerprints


def require_matching_corpus(oracle: dict, source_identity: str) -> None:
    """A different Local corpus is an unsupported reference, not bad cursor art."""
    expected = oracle["source_identity"].lower()
    if source_identity.lower() != expected:
        raise RuntimeError(
            f"cursor artwork reference uses corpus {expected}, loaded corpus is "
            f"{source_identity}; regenerate cursor-win32-fingerprints-v1.json with "
            "cursor_artwork_oracle.py --cursor-root <runtime-cursor-root> --output "
            "tools/product_data/cursor-win32-fingerprints-v1.json before grading")


def load_checked_in_matrix() -> tuple[dict, dict, dict]:
    """Load and validate the product catalog plus its complete Win32 oracle."""
    try:
        catalog = json.loads(CATALOG_PATH.read_text(encoding="ascii"))
        oracle = json.loads(WIN32_ORACLE_PATH.read_text(encoding="ascii"))
    except (OSError, json.JSONDecodeError) as exc:
        raise RuntimeError("cursor hotspot fixtures are unreadable") from exc
    fingerprints = validate_win32_oracle(oracle, catalog)
    return catalog, oracle, fingerprints


def native_and_150_dpi_matrix() -> dict:
    """Return the exhaustive 34-entry platform-DPI 96/144, cursor-scale 100 matrix."""
    catalog, oracle, _fingerprints = load_checked_in_matrix()
    entries = validate_variant_geometry(oracle["variants"], catalog)
    return {
        key: entry for key, entry in entries.items()
        if key[1] in NATIVE_AND_150_DPI_BUCKETS and
        key[2] == NATIVE_ACCESSIBILITY_SCALE
    }


def main() -> int:
    matrix = native_and_150_dpi_matrix()
    expected = EXPECTED_MAPPING_COUNT * len(NATIVE_AND_150_DPI_BUCKETS)
    if len(matrix) != expected:
        raise RuntimeError(f"native/150 percent hotspot matrix has {len(matrix)}/{expected} entries")
    print(f"cursor hotspot matrix: PASS ({len(matrix)} variants at platform DPI 96/144)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
