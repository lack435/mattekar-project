"""Canonical ADR 0028 v1 asset-key and binary-catalog primitives.

This module is deliberately free of Unreal imports. It is the producer-side
reference implementation for bytes that the native runtime parser consumes.
The format is closed: adding an enum value or changing an encoding requires a
new schema revision and new shared fixtures.
"""

from __future__ import annotations

import hashlib
import re
import struct
from dataclasses import dataclass
from types import MappingProxyType
from enum import IntEnum
from typing import Iterable, Mapping

from pathlib import Path
import sys


ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition.catalog_model_v1 import (
    KEY_SCHEMA_VERSION,
    CATALOG_SCHEMA_VERSION,
    CATALOG_MAGIC,
    MAX_KEY_BYTES,
    MAX_KEY_DEPTH,
    MAX_PROJECT_SLUG_BYTES,
    MAX_LOCALE_BYTES,
    MAX_QUALIFIERS,
    MAX_CATALOG_BYTES,
    MAX_STRING_BYTES,
    MAX_STRING_TABLE_BYTES,
    MAX_DEPENDENCY_DEPTH,
    MTRD_HEADER,
    MTRD_SECTION,
    MTRD_HEADER_BYTES,
    MTRD_SECTION_COUNT,
    MTRD_DIRECTORY_BYTES,
    SectionKind,
    SECTION_STRIDES,
    SECTION_LIMITS,
    _PROJECT_SLUG,
    _HASH_DOMAIN,
    _LOCALE,
    CatalogError,
    Namespace,
    AssetKind,
    IdentityKind,
    QualifierTag,
    QualifierValueKind,
    Rendition,
    PresentationFamily,
    PackRole,
    CoverageDisposition,
    ProvenanceKind,
    ProvidesRelation,
    BundleMemberKind,
    FallbackDisposition,
    _NAMESPACE_NAMES,
    _KIND_NAMES,
    _QUALIFIER_NAMES,
    _QUALIFIER_TYPES,
    RECORD_STRUCT,
    PATH_REF_STRUCT,
    BUNDLE_STRUCT,
    MEMBER_STRUCT,
    DEPENDENCY_STRUCT,
    COMPATIBILITY_STRUCT,
    COVERAGE_STRUCT,
    _bounded_ascii,
    _u16_bytes,
    AssetIdentity,
    AssetQualifier,
    AssetKey,
    composite_preimage,
    composite_key,
    canonical_hash,
    CatalogSection,
    ParsedCatalog,
    _ascii_field,
    RecordSpec,
    BundleMemberSpec,
    DependencySpec,
    CompatibilitySpec,
    BundleSpec,
    CatalogBuildResult,
)


def _align8(value: int) -> int:
    return (value + 7) & ~7


def encode_variable_entries(entries: Iterable[bytes], *, maximum: int) -> tuple[bytes, int]:
    rows = list(entries)
    if len(rows) > maximum:
        raise CatalogError("variable section entry count exceeds v1 bound")
    payload = bytearray()
    for row in rows:
        if len(row) > 0xFFFFFFFF:
            raise CatalogError("variable section entry exceeds uint32 bytes")
        payload += struct.pack("<I", len(row))
        payload += row
    return bytes(payload), len(rows)


def encode_string_section(values: Iterable[str]) -> tuple[CatalogSection, dict[str, int]]:
    ordered = sorted(set(values), key=lambda value: value.encode("utf-8"))
    encoded: list[bytes] = []
    for value in ordered:
        raw = value.encode("utf-8")
        if not raw or len(raw) > MAX_STRING_BYTES or b"\0" in raw:
            raise CatalogError("catalog string is empty, excessive, or contains NUL")
        encoded.append(raw)
    payload, count = encode_variable_entries(
        encoded, maximum=SECTION_LIMITS[SectionKind.STRINGS]
    )
    if len(payload) > MAX_STRING_TABLE_BYTES:
        raise CatalogError("string table exceeds v1 byte bound")
    return CatalogSection(SectionKind.STRINGS, payload, count), {
        value: index for index, value in enumerate(ordered)
    }


def encode_key_section(values: Iterable[AssetKey]) -> tuple[CatalogSection, dict[bytes, int]]:
    ordered = sorted({value.canonical_bytes() for value in values})
    payload, count = encode_variable_entries(
        ordered, maximum=SECTION_LIMITS[SectionKind.KEYS]
    )
    return CatalogSection(SectionKind.KEYS, payload, count), {
        value: index for index, value in enumerate(ordered)
    }


def empty_sections() -> dict[SectionKind, CatalogSection]:
    return {
        kind: CatalogSection(kind, b"", 0)
        for kind in SectionKind
    }


def encode_mtrd(sections: Mapping[SectionKind, CatalogSection]) -> bytes:
    if set(sections) != set(SectionKind):
        raise CatalogError("MTRD requires exactly the ten v1 sections")
    directory_end = MTRD_HEADER_BYTES + MTRD_DIRECTORY_BYTES
    offset = _align8(directory_end)
    descriptors: list[bytes] = []
    bodies = bytearray(b"\0" * (offset - directory_end))
    for kind in SectionKind:
        section = sections[kind]
        if section.kind != kind or section.count < 0 or section.count > SECTION_LIMITS[kind]:
            raise CatalogError("invalid MTRD section metadata")
        stride = SECTION_STRIDES[kind]
        if stride and len(section.payload) != section.count * stride:
            raise CatalogError("fixed MTRD section has inconsistent byte length")
        aligned = _align8(offset)
        bodies += b"\0" * (aligned - offset)
        offset = aligned
        descriptors.append(MTRD_SECTION.pack(
            int(kind), 1, 0, offset, len(section.payload), section.count, stride
        ))
        bodies += section.payload
        offset += len(section.payload)
    if offset > MAX_CATALOG_BYTES:
        raise CatalogError("MTRD exceeds v1 file bound")
    header = MTRD_HEADER.pack(
        CATALOG_MAGIC, CATALOG_SCHEMA_VERSION, MTRD_HEADER_BYTES, offset,
        MTRD_SECTION_COUNT, 0, MTRD_HEADER_BYTES, MTRD_DIRECTORY_BYTES,
        b"\0" * 24,
    )
    return header + b"".join(descriptors) + bytes(bodies)


def build_catalog(
    records: Iterable[RecordSpec],
    bundles: Iterable[BundleSpec],
    composite_preimages: Mapping[AssetKey, bytes] | None = None,
) -> CatalogBuildResult:
    record_rows = sorted(records, key=lambda row: row.core_id())
    bundle_rows = sorted(bundles, key=lambda row: row.core_id())
    if len(record_rows) > SECTION_LIMITS[SectionKind.RECORDS]:
        raise CatalogError("asset-record count exceeds v1 bound")
    if len(bundle_rows) > SECTION_LIMITS[SectionKind.BUNDLES]:
        raise CatalogError("bundle count exceeds v1 bound")
    record_ids = [row.core_id() for row in record_rows]
    if len(set(record_ids)) != len(record_ids):
        raise CatalogError("duplicate RecordCoreId")
    bundle_ids = [row.core_id() for row in bundle_rows]
    if len(set(bundle_ids)) != len(bundle_ids):
        raise CatalogError("duplicate CandidateCoreId")
    record_index = {core_id: index for index, core_id in enumerate(record_ids)}
    bundle_index_by_id = {core_id: index for index, core_id in enumerate(bundle_ids)}
    all_member_ids = {member.record_core_id for row in bundle_rows for member in row.members}
    if all_member_ids != set(record_ids):
        raise CatalogError("bundle membership does not cover exactly the record table")
    bundle_by_identity = {
        (row.key.canonical_bytes(), int(row.rendition)): row for row in bundle_rows
    }
    if len(bundle_by_identity) != len(bundle_rows):
        raise CatalogError("duplicate bundle key/rendition")
    candidates_by_key: dict[bytes, list[BundleSpec]] = {}
    for bundle in bundle_rows:
        candidates_by_key.setdefault(bundle.key.canonical_bytes(), []).append(bundle)
    for record in record_rows:
        if (record.bundle_key.canonical_bytes(), int(record.rendition)) not in bundle_by_identity:
            raise CatalogError("record names a missing bundle")

    dependency_graph: dict[bytes, set[bytes]] = {core_id: set() for core_id in bundle_ids}
    for bundle, core_id in zip(bundle_rows, bundle_ids):
        for dependency in bundle.dependencies:
            matches = [
                candidate for candidate in candidates_by_key.get(
                    dependency.bundle_key.canonical_bytes(), []
                )
                if dependency.minimum_rendition <= candidate.rendition <= dependency.maximum_rendition
            ]
            if not matches:
                raise CatalogError("bundle dependency has no candidate in its rendition range")
            dependency_graph[core_id].update(candidate.core_id() for candidate in matches)

    visiting: set[bytes] = set()
    visited: set[bytes] = set()

    def visit_dependency(core_id: bytes, depth: int) -> None:
        if depth > MAX_DEPENDENCY_DEPTH:
            raise CatalogError("bundle dependency depth exceeds v1 bound")
        if core_id in visiting:
            raise CatalogError("bundle dependency graph contains a cycle")
        if core_id in visited:
            return
        visiting.add(core_id)
        for child in dependency_graph[core_id]:
            visit_dependency(child, depth + 1)
        visiting.remove(core_id)
        visited.add(core_id)

    for core_id in bundle_ids:
        visit_dependency(core_id, 1)

    strings_set: set[str] = {"produced"}
    keys_set: set[AssetKey] = set()
    for record in record_rows:
        strings_set.update((record.expected_class, record.recipe_id, record.license_id,
                            record.provides_contract, *record.paths))
        keys_set.update((record.payload_key, record.target_key, record.bundle_key))
    for bundle in bundle_rows:
        strings_set.add(bundle.recipe_id)
        keys_set.add(bundle.key)
        for dependency in bundle.dependencies:
            strings_set.add(dependency.label)
            keys_set.add(dependency.bundle_key)
    if composite_preimages:
        keys_set.update(composite_preimages)
    string_section, string_index = encode_string_section(strings_set)
    key_section, key_index = encode_key_section(keys_set)

    path_payload = bytearray()
    record_payload = bytearray()
    coverage_rows: list[tuple[tuple[int, int, int, int, int], bytes]] = []
    path_count = 0
    duplicate_tuple: set[tuple[bytes, bytes, int, int, bytes, int]] = set()
    for record, core_id in zip(record_rows, record_ids):
        tuple_key = (
            record.payload_key.canonical_bytes(), record.target_key.canonical_bytes(),
            int(record.family), int(record.rendition), record.bundle_key.canonical_bytes(),
            record.coverage_role,
        )
        if tuple_key in duplicate_tuple:
            raise CatalogError("duplicate asset-record target tuple")
        duplicate_tuple.add(tuple_key)
        first_path = path_count
        for path in record.paths:
            path_payload += PATH_REF_STRUCT.pack(string_index[path])
            path_count += 1
        if len(record.paths) > 0xFFFF:
            raise CatalogError("one record has too many object paths")
        record_payload += RECORD_STRUCT.pack(
            core_id,
            key_index[record.payload_key.canonical_bytes()],
            key_index[record.target_key.canonical_bytes()],
            int(record.family), int(record.rendition), int(record.coverage), int(record.provenance),
            string_index[record.expected_class], first_path, len(record.paths),
            int(record.relation), record.coverage_role,
            key_index[record.bundle_key.canonical_bytes()],
            string_index[record.recipe_id], string_index[record.license_id],
            string_index[record.provides_contract],
            record.source_hash, record.authoring_hash,
            record.recipe_revision, record.provides_contract_revision,
        )
        coverage_key = (
            key_index[record.target_key.canonical_bytes()], int(record.family),
            int(record.rendition), record.coverage_role, int(record.coverage),
        )
        coverage_rows.append((coverage_key, COVERAGE_STRUCT.pack(
            key_index[record.target_key.canonical_bytes()], int(record.family),
            int(record.rendition), int(record.coverage), record.coverage_role,
            string_index["produced"],
        )))
    if path_count > SECTION_LIMITS[SectionKind.PATH_REFS]:
        raise CatalogError("path-reference count exceeds v1 bound")

    member_payload = bytearray()
    dependency_payload = bytearray()
    compatibility_payload = bytearray()
    bundle_payload = bytearray()
    member_count = 0
    dependency_count = 0
    compatibility_count = 0
    for bundle, core_id in zip(bundle_rows, bundle_ids):
        derived_mask = 0
        for member in bundle.members:
            record = record_rows[record_index[member.record_core_id]]
            derived_mask |= 1 << int(record.family)
        pending = list(dependency_graph[core_id])
        dependency_closure: set[bytes] = set()
        while pending:
            dependency_id = pending.pop()
            if dependency_id in dependency_closure:
                continue
            dependency_closure.add(dependency_id)
            dependency_bundle = bundle_rows[bundle_index_by_id[dependency_id]]
            derived_mask |= dependency_bundle.family_mask
            pending.extend(dependency_graph[dependency_id])
        for compatibility in bundle.compatibility:
            for family, (requested, effective) in enumerate(
                    zip(compatibility.requested, compatibility.effective)):
                if requested != Rendition.CLASSIC or effective != Rendition.CLASSIC:
                    derived_mask |= 1 << family
        if derived_mask != bundle.family_mask:
            raise CatalogError("bundle family mask does not match member closure")
        first_member = member_count
        for member in bundle.members:
            member_payload += MEMBER_STRUCT.pack(
                record_index[member.record_core_id], int(member.kind), member.coverage_role, 0
            )
            member_count += 1
        first_dependency = dependency_count
        for dependency in bundle.dependencies:
            dependency_payload += DEPENDENCY_STRUCT.pack(
                key_index[dependency.bundle_key.canonical_bytes()],
                int(dependency.minimum_rendition), int(dependency.maximum_rendition), 0,
                string_index[dependency.label],
            )
            dependency_count += 1
        first_compatibility = compatibility_count
        for compatibility in bundle.compatibility:
            compatibility_payload += COMPATIBILITY_STRUCT.pack(
                compatibility.core_id(),
                *(int(value) for value in compatibility.requested),
                *(int(value) for value in compatibility.effective),
            )
            compatibility_count += 1
        bundle_payload += BUNDLE_STRUCT.pack(
            core_id, key_index[bundle.key.canonical_bytes()], int(bundle.rendition),
            bundle.family_mask, int(bundle.coverage), int(bundle.fallback),
            string_index[bundle.recipe_id], bundle.recipe_revision,
            first_member, len(bundle.members),
            first_dependency, len(bundle.dependencies),
            first_compatibility, len(bundle.compatibility),
        )
    if member_count > SECTION_LIMITS[SectionKind.MEMBERS]:
        raise CatalogError("bundle-member count exceeds v1 bound")
    if dependency_count > SECTION_LIMITS[SectionKind.DEPENDENCIES]:
        raise CatalogError("bundle-dependency count exceeds v1 bound")
    if compatibility_count > SECTION_LIMITS[SectionKind.COMPATIBILITY]:
        raise CatalogError("compatibility-tuple count exceeds v1 bound")

    composite_payload = bytearray()
    composite_count = 0
    if composite_preimages:
        rows = sorted(
            ((key.canonical_bytes(), key, preimage)
             for key, preimage in composite_preimages.items()),
            key=lambda row: row[0],
        )
        for canonical, key, preimage in rows:
            if (key.namespace != Namespace.AC_COMPOSITE or
                    key.identity.value != hashlib.sha256(preimage).digest()):
                raise CatalogError("composite preimage does not match its key digest")
            composite_payload += struct.pack("<II", key_index[canonical], len(preimage))
            composite_payload += preimage
            composite_count += 1

    sections = empty_sections()
    sections[SectionKind.STRINGS] = string_section
    sections[SectionKind.KEYS] = key_section
    sections[SectionKind.RECORDS] = CatalogSection(
        SectionKind.RECORDS, bytes(record_payload), len(record_rows)
    )
    sections[SectionKind.PATH_REFS] = CatalogSection(
        SectionKind.PATH_REFS, bytes(path_payload), path_count
    )
    sections[SectionKind.BUNDLES] = CatalogSection(
        SectionKind.BUNDLES, bytes(bundle_payload), len(bundle_rows)
    )
    sections[SectionKind.MEMBERS] = CatalogSection(
        SectionKind.MEMBERS, bytes(member_payload), member_count
    )
    sections[SectionKind.DEPENDENCIES] = CatalogSection(
        SectionKind.DEPENDENCIES, bytes(dependency_payload), dependency_count
    )
    sections[SectionKind.COMPATIBILITY] = CatalogSection(
        SectionKind.COMPATIBILITY, bytes(compatibility_payload), compatibility_count
    )
    sections[SectionKind.COVERAGE] = CatalogSection(
        SectionKind.COVERAGE,
        b"".join(payload for _, payload in sorted(coverage_rows)),
        len(record_rows),
    )
    sections[SectionKind.COMPOSITE_PREIMAGES] = CatalogSection(
        SectionKind.COMPOSITE_PREIMAGES, bytes(composite_payload), composite_count
    )
    data = encode_mtrd(sections)
    parse_mtrd(data)
    return CatalogBuildResult(
        data=data,
        catalog_hash=hashlib.sha256(data).digest(),
        record_count=len(record_rows),
        bundle_count=len(bundle_rows),
        path_reference_count=path_count,
    )


def _parse_variable_entries(payload: bytes, count: int, label: str) -> list[bytes]:
    rows: list[bytes] = []
    offset = 0
    for _ in range(count):
        if offset + 4 > len(payload):
            raise CatalogError(f"truncated {label} length")
        size = struct.unpack_from("<I", payload, offset)[0]
        offset += 4
        end = offset + size
        if end < offset or end > len(payload):
            raise CatalogError(f"truncated {label} entry")
        rows.append(payload[offset:end])
        offset = end
    if offset != len(payload):
        raise CatalogError(f"{label} section has trailing bytes")
    return rows


def parse_mtrd(data: bytes) -> ParsedCatalog:
    if len(data) < MTRD_HEADER_BYTES + MTRD_DIRECTORY_BYTES or len(data) > MAX_CATALOG_BYTES:
        raise CatalogError("MTRD byte length is outside v1 bounds")
    (magic, schema, header_bytes, file_bytes, section_count, flags,
     directory_offset, directory_bytes, reserved) = MTRD_HEADER.unpack_from(data)
    if (magic != CATALOG_MAGIC or schema != CATALOG_SCHEMA_VERSION or
            header_bytes != MTRD_HEADER_BYTES or file_bytes != len(data) or
            section_count != MTRD_SECTION_COUNT or flags != 0 or
            directory_offset != MTRD_HEADER_BYTES or
            directory_bytes != MTRD_DIRECTORY_BYTES or reserved != b"\0" * 24):
        raise CatalogError("invalid MTRD header")
    result: dict[SectionKind, CatalogSection] = {}
    claimed_end = MTRD_HEADER_BYTES + MTRD_DIRECTORY_BYTES
    for index, expected_kind in enumerate(SectionKind):
        descriptor_offset = MTRD_HEADER_BYTES + index * MTRD_SECTION.size
        kind_raw, version, section_flags, offset, size, count, stride = MTRD_SECTION.unpack_from(
            data, descriptor_offset
        )
        if kind_raw != int(expected_kind) or version != 1 or section_flags != 0:
            raise CatalogError("invalid MTRD section descriptor")
        if count > SECTION_LIMITS[expected_kind] or stride != SECTION_STRIDES[expected_kind]:
            raise CatalogError("MTRD section count or stride exceeds v1 contract")
        if offset % 8 != 0 or offset < claimed_end:
            raise CatalogError("MTRD sections overlap or are not aligned")
        end = offset + size
        if end < offset or end > len(data):
            raise CatalogError("MTRD section is outside file bounds")
        if any(data[claimed_end:offset]):
            raise CatalogError("MTRD alignment padding is nonzero")
        if stride and size != count * stride:
            raise CatalogError("fixed MTRD section has inconsistent byte length")
        result[expected_kind] = CatalogSection(expected_kind, data[offset:end], count)
        claimed_end = end
    if claimed_end != len(data):
        raise CatalogError("MTRD has trailing bytes")
    if len(result[SectionKind.STRINGS].payload) > MAX_STRING_TABLE_BYTES:
        raise CatalogError("string table exceeds v1 byte bound")

    string_rows = _parse_variable_entries(
        result[SectionKind.STRINGS].payload,
        result[SectionKind.STRINGS].count,
        "string",
    )
    if string_rows != sorted(set(string_rows)):
        raise CatalogError("string table is not unique and canonical")
    strings: list[str] = []
    for row in string_rows:
        if not row or len(row) > MAX_STRING_BYTES or b"\0" in row:
            raise CatalogError("catalog string is empty, excessive, or contains NUL")
        try:
            strings.append(row.decode("utf-8"))
        except UnicodeDecodeError as exc:
            raise CatalogError("catalog string is not UTF-8") from exc
    key_rows = _parse_variable_entries(
        result[SectionKind.KEYS].payload,
        result[SectionKind.KEYS].count,
        "key",
    )
    if key_rows != sorted(set(key_rows)):
        raise CatalogError("key table is not unique and canonical")
    keys = tuple(AssetKey.from_canonical(row) for row in key_rows)

    path_section = result[SectionKind.PATH_REFS]
    path_refs = [
        PATH_REF_STRUCT.unpack_from(path_section.payload, index * PATH_REF_STRUCT.size)[0]
        for index in range(path_section.count)
    ]
    if any(index >= len(strings) for index in path_refs):
        raise CatalogError("path reference names a missing string")

    record_section = result[SectionKind.RECORDS]
    parsed_records: list[RecordSpec] = []
    record_ids: list[bytes] = []
    used_paths = [False] * len(path_refs)
    duplicate_targets: set[tuple[bytes, bytes, int, int, bytes, int]] = set()
    for index in range(record_section.count):
        row = RECORD_STRUCT.unpack_from(record_section.payload, index * RECORD_STRUCT.size)
        (core_id, payload_index, target_index, family_raw, rendition_raw, coverage_raw,
         provenance_raw, class_index, first_path, path_count, relation_raw, coverage_role,
         bundle_index, recipe_index, license_index, provides_index, source_hash,
         authoring_hash, recipe_revision, provides_revision) = row
        indices = (payload_index, target_index, bundle_index)
        string_indices = (class_index, recipe_index, license_index, provides_index)
        if any(value >= len(keys) for value in indices) or any(
                value >= len(strings) for value in string_indices):
            raise CatalogError("asset record names an out-of-range table index")
        if first_path > len(path_refs) or path_count > len(path_refs) - first_path:
            raise CatalogError("asset record path range is outside its section")
        if any(used_paths[path_index] for path_index in range(first_path, first_path + path_count)):
            raise CatalogError("asset record path ranges overlap")
        for path_index in range(first_path, first_path + path_count):
            used_paths[path_index] = True
        try:
            spec = RecordSpec(
                payload_key=keys[payload_index], target_key=keys[target_index],
                family=PresentationFamily(family_raw), rendition=Rendition(rendition_raw),
                expected_class=strings[class_index],
                paths=tuple(strings[path_refs[path_index]]
                            for path_index in range(first_path, first_path + path_count)),
                bundle_key=keys[bundle_index], source_hash=source_hash,
                authoring_hash=authoring_hash, recipe_id=strings[recipe_index],
                recipe_revision=recipe_revision, provenance=ProvenanceKind(provenance_raw),
                license_id=strings[license_index], coverage=CoverageDisposition(coverage_raw),
                relation=ProvidesRelation(relation_raw), coverage_role=coverage_role,
                provides_contract=strings[provides_index],
                provides_contract_revision=provides_revision,
            )
        except ValueError as exc:
            raise CatalogError("asset record contains an unknown enum") from exc
        if spec.core_id() != core_id:
            raise CatalogError("RecordCoreId digest mismatch")
        duplicate_key = (
            spec.payload_key.canonical_bytes(), spec.target_key.canonical_bytes(),
            family_raw, rendition_raw, spec.bundle_key.canonical_bytes(), coverage_role,
        )
        if duplicate_key in duplicate_targets:
            raise CatalogError("duplicate asset-record target tuple")
        duplicate_targets.add(duplicate_key)
        parsed_records.append(spec)
        record_ids.append(core_id)
    if record_ids != sorted(set(record_ids)):
        raise CatalogError("asset record table is not unique and canonical")
    if not all(used_paths):
        raise CatalogError("path-reference table contains an unclaimed row")
    record_index_by_id = {core_id: index for index, core_id in enumerate(record_ids)}

    member_section = result[SectionKind.MEMBERS]
    members: list[BundleMemberSpec] = []
    member_record_indices: list[int] = []
    for index in range(member_section.count):
        record_index, kind_raw, role, reserved = MEMBER_STRUCT.unpack_from(
            member_section.payload, index * MEMBER_STRUCT.size
        )
        if record_index >= len(parsed_records) or reserved != 0:
            raise CatalogError("bundle member is invalid")
        try:
            kind = BundleMemberKind(kind_raw)
        except ValueError as exc:
            raise CatalogError("bundle member has an unknown kind") from exc
        members.append(BundleMemberSpec(record_ids[record_index], kind, role))
        member_record_indices.append(record_index)

    dependency_section = result[SectionKind.DEPENDENCIES]
    dependencies: list[DependencySpec] = []
    for index in range(dependency_section.count):
        key_index, minimum_raw, maximum_raw, flags, label_index = DEPENDENCY_STRUCT.unpack_from(
            dependency_section.payload, index * DEPENDENCY_STRUCT.size
        )
        if key_index >= len(keys) or label_index >= len(strings) or flags != 0:
            raise CatalogError("bundle dependency is invalid")
        try:
            dependency = DependencySpec(
                keys[key_index], Rendition(minimum_raw), Rendition(maximum_raw), strings[label_index]
            )
        except ValueError as exc:
            raise CatalogError("bundle dependency contains an unknown rendition") from exc
        dependency.validate()
        dependencies.append(dependency)

    compatibility_section = result[SectionKind.COMPATIBILITY]
    compatibility: list[CompatibilitySpec] = []
    for index in range(compatibility_section.count):
        row = COMPATIBILITY_STRUCT.unpack_from(
            compatibility_section.payload, index * COMPATIBILITY_STRUCT.size
        )
        core_id, *vector_values = row
        try:
            spec = CompatibilitySpec(
                tuple(Rendition(value) for value in vector_values[:len(PresentationFamily)]),
                tuple(Rendition(value) for value in vector_values[len(PresentationFamily):]),
            )
        except ValueError as exc:
            raise CatalogError("compatibility tuple contains an unknown rendition") from exc
        if spec.core_id() != core_id:
            raise CatalogError("compatibility tuple digest mismatch")
        compatibility.append(spec)

    bundle_section = result[SectionKind.BUNDLES]
    bundle_ids: list[bytes] = []
    bundle_keys: set[tuple[bytes, int]] = set()
    parsed_bundles: list[BundleSpec] = []
    record_membership = [0] * len(parsed_records)
    dependency_ownership = [0] * len(dependencies)
    compatibility_ownership = [0] * len(compatibility)
    for index in range(bundle_section.count):
        row = BUNDLE_STRUCT.unpack_from(bundle_section.payload, index * BUNDLE_STRUCT.size)
        (core_id, key_index, rendition_raw, family_mask, coverage_raw, fallback_raw,
         recipe_index, recipe_revision, first_member, member_count,
         first_dependency, dependency_count, first_compatibility, compatibility_count) = row
        if key_index >= len(keys) or recipe_index >= len(strings):
            raise CatalogError("bundle names an out-of-range table index")
        if first_member > len(members) or member_count > len(members) - first_member:
            raise CatalogError("bundle member range is outside its section")
        if (first_dependency > dependency_section.count or
                dependency_count > dependency_section.count - first_dependency or
                first_compatibility > compatibility_section.count or
                compatibility_count > compatibility_section.count - first_compatibility):
            raise CatalogError("bundle dependency or compatibility range is invalid")
        try:
            spec = BundleSpec(
                key=keys[key_index], rendition=Rendition(rendition_raw),
                family_mask=family_mask,
                members=tuple(members[first_member:first_member + member_count]),
                recipe_id=strings[recipe_index], recipe_revision=recipe_revision,
                coverage=CoverageDisposition(coverage_raw),
                fallback=FallbackDisposition(fallback_raw),
                dependencies=tuple(dependencies[
                    first_dependency:first_dependency + dependency_count
                ]),
                compatibility=tuple(compatibility[
                    first_compatibility:first_compatibility + compatibility_count
                ]),
            )
        except ValueError as exc:
            raise CatalogError("bundle contains an unknown enum") from exc
        if spec.core_id() != core_id:
            raise CatalogError("CandidateCoreId digest mismatch")
        identity = (spec.key.canonical_bytes(), rendition_raw)
        if identity in bundle_keys:
            raise CatalogError("duplicate bundle key/rendition")
        bundle_keys.add(identity)
        for member_index in range(first_member, first_member + member_count):
            record_membership[member_record_indices[member_index]] += 1
            record = parsed_records[member_record_indices[member_index]]
            if record.bundle_key != spec.key or record.rendition != spec.rendition:
                raise CatalogError("record/bundle logical membership disagrees")
        for dependency_index in range(first_dependency, first_dependency + dependency_count):
            dependency_ownership[dependency_index] += 1
        for compatibility_index in range(first_compatibility, first_compatibility + compatibility_count):
            compatibility_ownership[compatibility_index] += 1
        bundle_ids.append(core_id)
        parsed_bundles.append(spec)
    if bundle_ids != sorted(set(bundle_ids)):
        raise CatalogError("bundle table is not unique and canonical")
    if any(count != 1 for count in record_membership):
        raise CatalogError("every asset record must belong to exactly one bundle")
    if any(count != 1 for count in dependency_ownership):
        raise CatalogError("every dependency row must belong to exactly one bundle")
    if any(count != 1 for count in compatibility_ownership):
        raise CatalogError("every compatibility tuple must belong to exactly one bundle")

    candidates_by_key: dict[bytes, list[int]] = {}
    for bundle_index, bundle in enumerate(parsed_bundles):
        candidates_by_key.setdefault(bundle.key.canonical_bytes(), []).append(bundle_index)
    dependency_graph: list[set[int]] = [set() for _ in parsed_bundles]
    for bundle_index, bundle in enumerate(parsed_bundles):
        for dependency in bundle.dependencies:
            matches = [
                candidate_index for candidate_index in candidates_by_key.get(
                    dependency.bundle_key.canonical_bytes(), []
                )
                if dependency.minimum_rendition <= parsed_bundles[candidate_index].rendition <=
                   dependency.maximum_rendition
            ]
            if not matches:
                raise CatalogError("bundle dependency closure is missing")
            dependency_graph[bundle_index].update(matches)

    visiting: set[int] = set()
    visited: set[int] = set()

    def visit_dependency(bundle_index: int, depth: int) -> None:
        if depth > MAX_DEPENDENCY_DEPTH:
            raise CatalogError("bundle dependency depth exceeds v1 bound")
        if bundle_index in visiting:
            raise CatalogError("bundle dependency graph contains a cycle")
        if bundle_index in visited:
            return
        visiting.add(bundle_index)
        for child_index in dependency_graph[bundle_index]:
            visit_dependency(child_index, depth + 1)
        visiting.remove(bundle_index)
        visited.add(bundle_index)

    for bundle_index, bundle in enumerate(parsed_bundles):
        visit_dependency(bundle_index, 1)
        derived_mask = 0
        for member in bundle.members:
            derived_mask |= 1 << int(parsed_records[record_index_by_id[member.record_core_id]].family)
        pending = list(dependency_graph[bundle_index])
        closure: set[int] = set()
        while pending:
            dependency_index = pending.pop()
            if dependency_index in closure:
                continue
            closure.add(dependency_index)
            derived_mask |= parsed_bundles[dependency_index].family_mask
            pending.extend(dependency_graph[dependency_index])
        for row in bundle.compatibility:
            for family, (requested, effective) in enumerate(zip(row.requested, row.effective)):
                if requested != Rendition.CLASSIC or effective != Rendition.CLASSIC:
                    derived_mask |= 1 << family
        if derived_mask != bundle.family_mask:
            raise CatalogError("bundle family mask does not match transitive closure")

    coverage_section = result[SectionKind.COVERAGE]
    coverage_rows = [
        COVERAGE_STRUCT.unpack_from(coverage_section.payload, index * COVERAGE_STRUCT.size)
        for index in range(coverage_section.count)
    ]
    coverage_order: list[tuple[int, int, int, int, int]] = []
    for key_index, family_raw, rendition_raw, disposition_raw, role, reason_index in coverage_rows:
        if key_index >= len(keys) or reason_index >= len(strings):
            raise CatalogError("coverage row names an out-of-range table index")
        try:
            PresentationFamily(family_raw)
            Rendition(rendition_raw)
            CoverageDisposition(disposition_raw)
        except ValueError as exc:
            raise CatalogError("coverage row contains an unknown enum") from exc
        coverage_order.append((key_index, family_raw, rendition_raw, role, disposition_raw))
    if coverage_order != sorted(set(coverage_order)):
        raise CatalogError("coverage table is not unique and canonical")

    composite_section = result[SectionKind.COMPOSITE_PREIMAGES]
    composite_offset = 0
    composite_indices: list[int] = []
    for _ in range(composite_section.count):
        if composite_offset + 8 > len(composite_section.payload):
            raise CatalogError("composite preimage header is truncated")
        key_index, preimage_bytes = struct.unpack_from(
            "<II", composite_section.payload, composite_offset
        )
        composite_offset += 8
        end = composite_offset + preimage_bytes
        if end < composite_offset or end > len(composite_section.payload) or key_index >= len(keys):
            raise CatalogError("composite preimage is outside section bounds")
        key = keys[key_index]
        preimage = composite_section.payload[composite_offset:end]
        if (key.namespace != Namespace.AC_COMPOSITE or
                key.identity.value != hashlib.sha256(preimage).digest()):
            raise CatalogError("composite preimage digest mismatch")
        composite_indices.append(key_index)
        composite_offset = end
    if composite_offset != len(composite_section.payload):
        raise CatalogError("composite preimage section has trailing bytes")
    expected_composites = [
        index for index, key in enumerate(keys) if key.namespace == Namespace.AC_COMPOSITE
    ]
    if composite_indices != expected_composites:
        raise CatalogError("composite preimages are missing, duplicate, or noncanonical")
    return ParsedCatalog(MappingProxyType(result), tuple(strings), keys)
