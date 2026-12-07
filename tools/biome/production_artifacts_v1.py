"""ACBR / ACBO artifact builders (see production_v1)."""
from __future__ import annotations

import sys
from pathlib import Path as _Path
if str(_Path(__file__).resolve().parents[2]) not in sys.path:
    sys.path.insert(0, str(_Path(__file__).resolve().parents[2]))

from tools.biome.production_common_v1 import *  # noqa: F401,F403
from tools.biome.production_common_v1 import _canonical, _cell_vertices, _fail, _load_object, _load_signed_object, _pretty, _read_limited, _sha, _terrain_type  # noqa: F401


def build_acbr(
    path: Path,
    source_input: bytes,
    classifier: bytes,
    recipe: bytes,
    producer: bytes,
) -> bytes:
    document = _load_signed_object(path)
    if set(document) != {
        "entries", "limitation", "revision", "schema", "unknown_disposition",
    } or document.get("schema") != "mattekar.biome-semantic-clearance.v1":
        _fail("semantic-clearance document schema or members are invalid")
    if (
        document["revision"] != 1
        or document["unknown_disposition"] != "broad-keepout-omit-meso"
        or not isinstance(document["limitation"], str)
        or not document["limitation"]
    ):
        _fail("semantic-clearance policy or revision is invalid")
    entries = document["entries"]
    if not isinstance(entries, list) or not entries:
        _fail("semantic-clearance registry is empty")
    if any(
        not isinstance(row, dict) or not isinstance(row.get("key"), str)
        for row in entries
    ):
        _fail("semantic-clearance entries require text keys")
    keys = [row["key"] for row in entries]
    for key in keys:
        try:
            raw_key = key.encode("ascii")
        except UnicodeError as error:
            raise ProductionError("semantic-clearance keys must be ASCII") from error
        if (
            not raw_key or len(raw_key) > contracts.MAX_KEY_BYTES
            or key != key.lower()
        ):
            _fail("semantic-clearance keys must be bounded lowercase ASCII")
    if len(keys) != len(set(keys)):
        _fail("semantic-clearance keys must be unique")
    if keys.count("semantic/unknown") != 1:
        _fail("semantic-clearance registry requires one semantic/unknown entry")
    key_payload, key_indices = contracts._key_table(keys)
    primitive_rows: list[list[Any]] = []
    point_rows_all: list[list[Any]] = []
    entry_rows: list[list[Any]] = []
    for entry_index, row in enumerate(sorted(entries, key=lambda item: item["key"])):
        common_members = {
            "class_flags", "clearance_cm", "disposition", "key", "maximum_z_cm",
            "minimum_z_cm", "review_revision", "source_revision",
        }
        members = set(row)
        if members not in (
            common_members | {"primitive"}, common_members | {"primitives"},
        ):
            _fail("semantic-clearance entry is invalid")
        if not all(
            isinstance(row[name], int) and not isinstance(row[name], bool)
            for name in (
                "class_flags", "clearance_cm", "minimum_z_cm", "maximum_z_cm",
                "review_revision", "source_revision",
            )
        ):
            _fail("semantic-clearance numeric fields must be integers")
        if (
            row["minimum_z_cm"] > row["maximum_z_cm"]
            or row["clearance_cm"] <= 0
            or row["clearance_cm"] >= (1 << 32)
            or row["source_revision"] <= 0
            or row["source_revision"] >= (1 << 32)
            or row["review_revision"] <= 0
            or row["review_revision"] >= (1 << 32)
            or any(
                row[name] < -(1 << 31) or row[name] >= (1 << 31)
                for name in ("minimum_z_cm", "maximum_z_cm")
            )
        ):
            _fail("semantic-clearance bounds or revisions are invalid")
        disposition_names = {
            "unknown": contracts.Disposition.UNKNOWN,
            "exact": contracts.Disposition.EXACT,
        }
        if (
            not isinstance(row["disposition"], str)
            or row["disposition"] not in disposition_names
        ):
            _fail("semantic-clearance disposition is invalid")
        disposition = disposition_names[row["disposition"]]
        known_class_flags = sum(int(value) for value in contracts.ClearanceClass)
        if row["class_flags"] < 0 or row["class_flags"] & ~known_class_flags:
            _fail("semantic-clearance class flags are invalid")
        if disposition == contracts.Disposition.EXACT and row["class_flags"] == 0:
            _fail("exact semantic-clearance entries require a class")
        if (row["key"] == "semantic/unknown") != (
            disposition == contracts.Disposition.UNKNOWN
        ):
            _fail("semantic/unknown is the registry's only Unknown disposition")
        if ("primitive" in row) != (
            disposition == contracts.Disposition.UNKNOWN
        ):
            _fail("Unknown uses primitive; Exact entries use primitives")
        primitives = row.get("primitives", [row.get("primitive")])
        if not isinstance(primitives, list) or not primitives or any(
            not isinstance(primitive, dict) for primitive in primitives
        ):
            _fail("semantic-clearance primitive list is invalid")
        if disposition == contracts.Disposition.UNKNOWN and (
            row["key"] != "semantic/unknown" or row["class_flags"] != 0
            or len(primitives) != 1 or primitives[0].get("shape") != "circle"
        ):
            _fail("Unknown clearance must be the single fail-closed semantic/unknown circle")
        primitive_start = len(primitive_rows)
        for primitive in primitives:
            shape_name = primitive.get("shape")
            if shape_name == "circle":
                expected = {"center_x_cm", "center_y_cm", "radius_cm", "shape"}
                if set(primitive) != expected:
                    _fail("semantic-clearance circle is invalid")
                a_x = b_x = primitive["center_x_cm"]
                a_y = b_y = primitive["center_y_cm"]
                points: list[tuple[int, int]] = []
                shape = contracts.PrimitiveShape.CIRCLE
            elif shape_name == "capsule":
                expected = {
                    "a_x_cm", "a_y_cm", "b_x_cm", "b_y_cm", "radius_cm", "shape",
                }
                if set(primitive) != expected:
                    _fail("semantic-clearance capsule is invalid")
                a_x, a_y = primitive["a_x_cm"], primitive["a_y_cm"]
                b_x, b_y = primitive["b_x_cm"], primitive["b_y_cm"]
                if (a_x, a_y) == (b_x, b_y):
                    _fail("semantic-clearance capsule endpoints must differ")
                points = []
                shape = contracts.PrimitiveShape.CAPSULE
            elif shape_name == "convex-polygon":
                expected = {"points", "radius_cm", "shape"}
                if set(primitive) != expected or not isinstance(primitive["points"], list):
                    _fail("semantic-clearance convex polygon is invalid")
                points = []
                for point in primitive["points"]:
                    if not isinstance(point, dict) or set(point) != {"x_cm", "y_cm"}:
                        _fail("semantic-clearance convex point is invalid")
                    if any(
                        not isinstance(point[name], int) or isinstance(point[name], bool)
                        for name in ("x_cm", "y_cm")
                    ):
                        _fail("semantic-clearance convex point coordinates must be integers")
                    points.append((point["x_cm"], point["y_cm"]))
                if not contracts._strict_convex_ccw(points):
                    _fail(
                        "semantic-clearance convex polygon must be bounded and strictly "
                        "counter-clockwise convex"
                    )
                a_x = a_y = b_x = b_y = 0
                shape = contracts.PrimitiveShape.CONVEX_POLYGON
            else:
                _fail("semantic-clearance primitive shape is invalid")
            numeric_values = [a_x, a_y, b_x, b_y, primitive.get("radius_cm"), *(
                coordinate for point in points for coordinate in point
            )]
            if any(
                not isinstance(value, int) or isinstance(value, bool)
                or value < -(1 << 31) or value >= (1 << 31)
                for value in numeric_values
            ) or primitive["radius_cm"] <= 0:
                _fail("semantic-clearance primitive coordinates or radius are invalid")
            primitive_index = len(primitive_rows)
            point_rows = [
                [primitive_index, ordinal, x, y]
                for ordinal, (x, y) in enumerate(points)
            ]
            primitive_spec = [
                entry_index, shape, a_x, a_y, b_x, b_y,
                row["minimum_z_cm"], row["maximum_z_cm"],
                primitive["radius_cm"], len(point_rows),
            ]
            digest_basis = struct.pack("<IIiiiiiiII", *primitive_spec)
            digest_basis += contracts._pack(point_rows, contracts.PRIMITIVE_POINT)
            primitive_rows.append(primitive_spec + [_sha(digest_basis)])
            point_rows_all.extend(point_rows)
        raw_key = row["key"].encode("ascii")
        entry_spec = [
            key_indices[row["key"]], _sha(raw_key), disposition,
            row["class_flags"], row["minimum_z_cm"], row["maximum_z_cm"],
            row["clearance_cm"], primitive_start, len(primitives), row["source_revision"],
            row["review_revision"],
        ]
        entry_rows.append(entry_spec + [
            _sha(struct.pack("<I32sIIiiIIIII", *entry_spec)),
        ])
    canonical_document = copy.deepcopy(document)
    canonical_document["entries"] = sorted(
        canonical_document["entries"], key=lambda item: item["key"],
    )
    registry_config = contracts._config_hash(
        "MattekarBiomeClearanceRegistryV1", canonical_document,
    )
    identities = contracts.Identities(
        EXPECTED_SOURCE, source_input, registry_config, contracts.ZERO_HASH,
        contracts.ZERO_HASH, contracts.ZERO_HASH, classifier, recipe, producer,
    )
    return contracts.build_artifact("ACBR", identities, [
        contracts.Section(1, key_payload, len(keys), 0),
        contracts.Section(
            2, contracts._pack(entry_rows, contracts.CLEARANCE_ENTRY),
            len(entry_rows), contracts.CLEARANCE_ENTRY.size,
        ),
        contracts.Section(
            3, contracts._pack(primitive_rows, contracts.CLEARANCE_PRIMITIVE),
            len(primitive_rows), contracts.CLEARANCE_PRIMITIVE.size,
        ),
        contracts.Section(
            4, contracts._pack(point_rows_all, contracts.PRIMITIVE_POINT),
            len(point_rows_all), contracts.PRIMITIVE_POINT.size,
        ),
    ])


def build_acbo(source: SourceDocument) -> bytes:
    rows = []
    for row in source.bounds:
        kind = row.model_id >> 24
        prefix = "gfx" if kind == 0x01 else "setup"
        rows.append((
            f"{prefix}/0x{row.model_id:08x}", row.geometry, row.source_hash,
            PRODUCER_REVISION, 0,
        ))
    return contracts.build_acbo(
        EXPECTED_SOURCE, source.mesh_catalog_sha256, rows, PRODUCER_REVISION,
    )
