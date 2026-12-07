"""ADR 0033 schema-v2 MTRD projection for representation routes.

The first ten sections retain the ADR 0028 v1 encodings.  Schema v2 adds one
bounded variable section whose rows carry complete CandidateV2 route closures.
Parsing reconstructs a v1 catalog from the first ten sections and runs the v1
validator before accepting any representation data.
"""

from __future__ import annotations

import functools
import struct
from dataclasses import dataclass
from types import MappingProxyType
from enum import IntEnum
from typing import Iterable, Mapping

from tools.rendition import catalog_v1 as v1
from tools.rendition import representation_plan_v1 as representation


CATALOG_SCHEMA_VERSION = 2
MTRD_SECTION_COUNT = 11
MTRD_DIRECTORY_BYTES = MTRD_SECTION_COUNT * v1.MTRD_SECTION.size


class SectionKind(IntEnum):
    STRINGS = 1
    KEYS = 2
    RECORDS = 3
    PATH_REFS = 4
    BUNDLES = 5
    MEMBERS = 6
    DEPENDENCIES = 7
    COMPATIBILITY = 8
    COVERAGE = 9
    COMPOSITE_PREIMAGES = 10
    REPRESENTATIONS = 11


SECTION_STRIDES = {
    **{SectionKind(int(kind)): stride for kind, stride in v1.SECTION_STRIDES.items()},
    SectionKind.REPRESENTATIONS: 0,
}
SECTION_LIMITS = {
    **{SectionKind(int(kind)): limit for kind, limit in v1.SECTION_LIMITS.items()},
    SectionKind.REPRESENTATIONS: v1.SECTION_LIMITS[v1.SectionKind.BUNDLES],
}


@dataclass(frozen=True)
class CatalogSection:
    kind: SectionKind
    payload: bytes
    count: int


@dataclass(frozen=True)
class ParsedCatalog:
    sections: Mapping[SectionKind, CatalogSection]
    base: v1.ParsedCatalog
    representations: tuple[representation.CandidateRepresentationsV2, ...]

    @property
    def strings(self):
        return self.base.strings

    @property
    def keys(self):
        return self.base.keys


@dataclass(frozen=True)
class CatalogBuildResult:
    data: bytes
    catalog_hash: bytes
    record_count: int
    bundle_count: int
    path_reference_count: int
    representation_count: int


def _u32(value: int) -> bytes:
    if not 0 <= value <= 0xFFFFFFFF:
        raise v1.CatalogError("schema-v2 value is outside uint32")
    return struct.pack("<I", value)


def _counted(value: bytes) -> bytes:
    return _u32(len(value)) + value


def _candidate_bytes(candidate: representation.CandidateRepresentationsV2) -> bytes:
    candidate.validate()
    out = bytearray(candidate.semantic_candidate_core_id)
    out += _u32(len(candidate.routes))
    for route in candidate.routes:
        route_id = route.route_id()
        out += bytes((int(route.representation),)) + route_id + _u32(len(route.records))
        for record in route.records:
            record.core_id()
            out += record.semantic_core_id
            out += bytes((int(record.representation),))
            out += struct.pack("<I", int(record.provided_renderer_capabilities))
            if record.representation == representation.RepresentationKind.COOKED_OBJECT:
                out += _counted(record.cooked_object_path.encode("ascii"))
                continue
            runtime = record.runtime
            assert runtime is not None
            artifact = runtime.artifact
            artifact.canonical_bytes()
            out += artifact.pack_content_id
            out += bytes((int(artifact.pack_role),))
            out += _counted(artifact.relative_path.encode("ascii"))
            out += struct.pack("<Q", artifact.byte_count)
            out += artifact.sha256
            out += _counted(runtime.archive_contract.encode("ascii"))
            out += _u32(runtime.archive_version)
            out += bytes((int(runtime.record_kind), int(runtime.object_kind)))
            out += _counted(runtime.semantic_record_key.canonical_bytes())
            dependencies = tuple(sorted(
                dependency.canonical_bytes() for dependency in runtime.dependency_keys))
            out += _u32(len(dependencies))
            for dependency in dependencies:
                out += _counted(dependency)
    return bytes(out)


class _Cursor:
    def __init__(self, data: bytes):
        self.data = data
        self.offset = 0

    def take(self, size: int) -> bytes:
        end = self.offset + size
        if size < 0 or end < self.offset or end > len(self.data):
            raise v1.CatalogError("schema-v2 representation row is truncated")
        result = self.data[self.offset:end]
        self.offset = end
        return result

    def u8(self) -> int:
        return self.take(1)[0]

    def u32(self) -> int:
        return struct.unpack("<I", self.take(4))[0]

    def u64(self) -> int:
        return struct.unpack("<Q", self.take(8))[0]

    def counted(self) -> bytes:
        return self.take(self.u32())

    def ascii(self, label: str) -> str:
        raw = self.counted()
        try:
            value = raw.decode("ascii")
        except UnicodeDecodeError as exc:
            raise v1.CatalogError(f"{label} is not ASCII") from exc
        if not value or b"\0" in raw:
            raise v1.CatalogError(f"{label} is empty or contains NUL")
        return value


def _parse_candidate(data: bytes) -> representation.CandidateRepresentationsV2:
    cursor = _Cursor(data)
    semantic_candidate = cursor.take(32)
    route_count = cursor.u32()
    if not 1 <= route_count <= representation.MAX_ROUTES_PER_CANDIDATE:
        raise v1.CatalogError("schema-v2 representation route count is outside bounds")
    routes = []
    for _ in range(route_count):
        try:
            kind = representation.RepresentationKind(cursor.u8())
        except ValueError as exc:
            raise v1.CatalogError("schema-v2 route has an unknown representation kind") from exc
        declared_route_id = cursor.take(32)
        record_count = cursor.u32()
        if not 1 <= record_count <= representation.MAX_RECORDS_PER_ROUTE:
            raise v1.CatalogError("schema-v2 route record count is outside bounds")
        records = []
        for _ in range(record_count):
            semantic_core_id = cursor.take(32)
            try:
                record_kind = representation.RepresentationKind(cursor.u8())
                capabilities = representation.RendererCapability(cursor.u32())
            except ValueError as exc:
                raise v1.CatalogError("schema-v2 record has an unknown enum or capability") from exc
            if record_kind == representation.RepresentationKind.COOKED_OBJECT:
                record = representation.RepresentationRecordV2(
                    semantic_core_id, record_kind,
                    cooked_object_path=cursor.ascii("cooked object path"),
                    provided_renderer_capabilities=capabilities,
                )
            else:
                pack_content_id = cursor.take(32)
                try:
                    pack_role = v1.PackRole(cursor.u8())
                except ValueError as exc:
                    raise v1.CatalogError("schema-v2 runtime artifact has an unknown role") from exc
                relative_path = cursor.ascii("runtime archive path")
                byte_count = cursor.u64()
                sha256 = cursor.take(32)
                archive_contract = cursor.ascii("runtime archive contract")
                archive_version = cursor.u32()
                try:
                    archive_kind = representation.ArchiveRecordKind(cursor.u8())
                    object_kind = representation.PresentationObjectKind(cursor.u8())
                except ValueError as exc:
                    raise v1.CatalogError("schema-v2 runtime record has an unknown kind") from exc
                semantic_key = v1.AssetKey.from_canonical(cursor.counted())
                dependency_count = cursor.u32()
                if dependency_count > representation.MAX_DEPENDENCIES_PER_RECORD:
                    raise v1.CatalogError("schema-v2 runtime dependency count exceeds its bound")
                dependencies = tuple(
                    v1.AssetKey.from_canonical(cursor.counted())
                    for _ in range(dependency_count)
                )
                runtime = representation.RuntimeRecordReference(
                    representation.ExactArchiveArtifact(
                        pack_content_id, pack_role, relative_path, byte_count, sha256),
                    archive_contract, archive_version, archive_kind, semantic_key,
                    object_kind, dependencies,
                )
                record = representation.RepresentationRecordV2(
                    semantic_core_id, record_kind, runtime=runtime,
                    provided_renderer_capabilities=capabilities,
                )
            record.core_id()
            records.append(record)
        route = representation.RepresentationRoute(kind, tuple(records))
        if route.route_id() != declared_route_id:
            raise v1.CatalogError("schema-v2 declared route identity is inconsistent")
        routes.append(route)
    if cursor.offset != len(data):
        raise v1.CatalogError("schema-v2 representation row has trailing bytes")
    candidate = representation.CandidateRepresentationsV2(
        semantic_candidate, tuple(routes))
    candidate.validate()
    if _candidate_bytes(candidate) != data:
        raise v1.CatalogError("schema-v2 representation row is not canonical")
    return candidate


def _base_sections(data: bytes) -> dict[SectionKind, CatalogSection]:
    result = {}
    for index, kind in enumerate(tuple(SectionKind)[:10]):
        offset = v1.MTRD_HEADER_BYTES + index * v1.MTRD_SECTION.size
        kind_raw, version, flags, payload_offset, size, count, stride = \
            v1.MTRD_SECTION.unpack_from(data, offset)
        if kind_raw != int(kind) or version != 1 or flags != 0:
            raise v1.CatalogError("schema-v2 base section descriptor is invalid")
        result[kind] = CatalogSection(
            kind, data[payload_offset:payload_offset + size], count)
        if stride != SECTION_STRIDES[kind]:
            raise v1.CatalogError("schema-v2 base section stride is invalid")
    return result


def _encode(sections: Mapping[SectionKind, CatalogSection]) -> bytes:
    if set(sections) != set(SectionKind):
        raise v1.CatalogError("schema-v2 MTRD requires exactly eleven sections")
    directory_end = v1.MTRD_HEADER_BYTES + MTRD_DIRECTORY_BYTES
    offset = v1._align8(directory_end)
    descriptors = []
    bodies = bytearray(b"\0" * (offset - directory_end))
    for kind in SectionKind:
        section = sections[kind]
        stride = SECTION_STRIDES[kind]
        if section.kind != kind or section.count < 0 or section.count > SECTION_LIMITS[kind]:
            raise v1.CatalogError("schema-v2 section count exceeds its bound")
        if stride and len(section.payload) != section.count * stride:
            raise v1.CatalogError("schema-v2 fixed section has inconsistent byte length")
        aligned = v1._align8(offset)
        bodies += b"\0" * (aligned - offset)
        offset = aligned
        descriptors.append(v1.MTRD_SECTION.pack(
            int(kind), 1, 0, offset, len(section.payload), section.count, stride))
        bodies += section.payload
        offset += len(section.payload)
    if offset > v1.MAX_CATALOG_BYTES:
        raise v1.CatalogError("schema-v2 MTRD exceeds its file bound")
    header = v1.MTRD_HEADER.pack(
        v1.CATALOG_MAGIC, CATALOG_SCHEMA_VERSION, v1.MTRD_HEADER_BYTES, offset,
        MTRD_SECTION_COUNT, 0, v1.MTRD_HEADER_BYTES, MTRD_DIRECTORY_BYTES,
        b"\0" * 24)
    return header + b"".join(descriptors) + bytes(bodies)


def _bind(base: v1.ParsedCatalog,
          candidates: Iterable[representation.CandidateRepresentationsV2]) -> None:
    record_section = base.sections[v1.SectionKind.RECORDS]
    semantic_records = {}
    semantic_record_ids = []
    for index in range(record_section.count):
        row = v1.RECORD_STRUCT.unpack_from(
            record_section.payload, index * v1.RECORD_STRUCT.size)
        semantic_records[row[0]] = row
        semantic_record_ids.append(row[0])
    bundle_section = base.sections[v1.SectionKind.BUNDLES]
    bundle_rows = tuple(v1.BUNDLE_STRUCT.unpack_from(
        bundle_section.payload, index * v1.BUNDLE_STRUCT.size)
        for index in range(bundle_section.count))
    semantic_candidates = {row[0] for row in bundle_rows}
    candidate_rows = tuple(candidates)
    candidate_ids = tuple(candidate.semantic_candidate_core_id for candidate in candidate_rows)
    if set(candidate_ids) != semantic_candidates or len(candidate_ids) != len(set(candidate_ids)):
        raise v1.CatalogError(
            "schema-v2 representation candidates do not cover the semantic bundle table")
    member_section = base.sections[v1.SectionKind.MEMBERS]
    member_rows = tuple(v1.MEMBER_STRUCT.unpack_from(
        member_section.payload, index * v1.MEMBER_STRUCT.size)
        for index in range(member_section.count))
    dependency_section = base.sections[v1.SectionKind.DEPENDENCIES]
    dependency_rows = tuple(v1.DEPENDENCY_STRUCT.unpack_from(
        dependency_section.payload, index * v1.DEPENDENCY_STRUCT.size)
        for index in range(dependency_section.count))
    bundles_by_key = {}
    for index, row in enumerate(bundle_rows):
        bundles_by_key.setdefault(row[1], []).append(index)
    graph = []
    for row in bundle_rows:
        children = set()
        first_dependency, dependency_count = row[10], row[11]
        for dependency in dependency_rows[first_dependency:first_dependency + dependency_count]:
            key_index, minimum, maximum = dependency[:3]
            children.update(index for index in bundles_by_key.get(key_index, ())
                            if minimum <= bundle_rows[index][2] <= maximum)
        graph.append(children)
    closure_records = {}
    required_records = {}
    for root_index, row in enumerate(bundle_rows):
        closure = set()
        pending = [root_index]
        while pending:
            index = pending.pop()
            if index in closure:
                continue
            closure.add(index)
            pending.extend(graph[index])
        records = set()
        required = set()
        for index in closure:
            bundle = bundle_rows[index]
            first_member, member_count = bundle[8], bundle[9]
            for member in range(first_member, first_member + member_count):
                record_index, member_kind = member_rows[member][:2]
                records.add(record_index)
                if member_kind == int(v1.BundleMemberKind.REQUIRED):
                    required.add(record_index)
        closure_records[row[0]] = {semantic_record_ids[index] for index in records}
        required_records[row[0]] = {semantic_record_ids[index] for index in required}
    path_section = base.sections[v1.SectionKind.PATH_REFS]
    for candidate in candidate_rows:
        for route in candidate.routes:
            route_semantics = {record.semantic_core_id for record in route.records}
            if (not required_records[candidate.semantic_candidate_core_id] <= route_semantics or
                    not route_semantics <= closure_records[candidate.semantic_candidate_core_id]):
                raise v1.CatalogError(
                    "schema-v2 representation route does not close required semantic dependencies")
            for record in route.records:
                semantic = semantic_records.get(record.semantic_core_id)
                if semantic is None:
                    raise v1.CatalogError(
                        "schema-v2 representation record names a missing semantic record")
                if record.representation != representation.RepresentationKind.COOKED_OBJECT:
                    continue
                first_path, path_count = semantic[8], semantic[9]
                paths = set()
                for index in range(first_path, first_path + path_count):
                    string_index = v1.PATH_REF_STRUCT.unpack_from(
                        path_section.payload, index * v1.PATH_REF_STRUCT.size)[0]
                    paths.add(base.strings[string_index])
                if record.cooked_object_path not in paths:
                    raise v1.CatalogError(
                        "schema-v2 cooked path is not owned by its semantic record")


def build_catalog(
    records: Iterable[v1.RecordSpec],
    bundles: Iterable[v1.BundleSpec],
    representations: Iterable[representation.CandidateRepresentationsV2],
    composite_preimages: Mapping[v1.AssetKey, bytes] | None = None,
) -> CatalogBuildResult:
    base_result = v1.build_catalog(records, bundles, composite_preimages)
    base = v1.parse_mtrd(base_result.data)
    candidates = tuple(sorted(representations, key=lambda candidate: candidate.core_id()))
    if len(candidates) > SECTION_LIMITS[SectionKind.REPRESENTATIONS]:
        raise v1.CatalogError("schema-v2 representation candidate count exceeds its bound")
    _bind(base, candidates)
    payload, count = v1.encode_variable_entries(
        (_candidate_bytes(candidate) for candidate in candidates),
        maximum=SECTION_LIMITS[SectionKind.REPRESENTATIONS])
    sections = _base_sections(base_result.data)
    sections[SectionKind.REPRESENTATIONS] = CatalogSection(
        SectionKind.REPRESENTATIONS, payload, count)
    data = _encode(sections)
    parsed = parse_mtrd(data)
    import hashlib
    return CatalogBuildResult(
        data, hashlib.sha256(data).digest(), base_result.record_count,
        base_result.bundle_count, base_result.path_reference_count,
        len(parsed.representations))


def cooked_only_representations(
    records: Iterable[v1.RecordSpec],
    bundles: Iterable[v1.BundleSpec],
) -> tuple[representation.CandidateRepresentationsV2, ...]:
    """Project existing semantic candidates into explicit cooked-only P0 routes."""
    records = tuple(records)
    bundles = tuple(bundles)
    record_by_id = {record.core_id(): record for record in records}
    bundles_by_key = {}
    for bundle in bundles:
        bundles_by_key.setdefault(bundle.key.canonical_bytes(), []).append(bundle)
    result = []
    for bundle in bundles:
        closure = []
        pending = [bundle]
        seen = set()
        while pending:
            current = pending.pop()
            current_id = current.core_id()
            if current_id in seen:
                continue
            seen.add(current_id)
            closure.append(current)
            for dependency in current.dependencies:
                pending.extend(candidate for candidate in bundles_by_key.get(
                    dependency.bundle_key.canonical_bytes(), ())
                    if dependency.minimum_rendition <= candidate.rendition <=
                    dependency.maximum_rendition)
        route_records = {}
        for current in closure:
            for member in current.members:
                record = record_by_id.get(member.record_core_id)
                if record is None:
                    raise v1.CatalogError(
                        "cooked projection bundle names a missing semantic record")
                route_records[record.core_id()] = representation.RepresentationRecordV2(
                    record.core_id(), representation.RepresentationKind.COOKED_OBJECT,
                    cooked_object_path=record.paths[0])
        route = representation.RepresentationRoute(
            representation.RepresentationKind.COOKED_OBJECT,
            tuple(sorted(route_records.values(), key=lambda row: row.core_id())))
        result.append(representation.CandidateRepresentationsV2(
            bundle.core_id(), (route,)))
    return tuple(sorted(result, key=lambda row: row.core_id()))


def parse_mtrd(data: bytes) -> ParsedCatalog:
    """Parse and fully validate a schema-v2 MTRD catalog.

    A parse is a pure function of the bytes and its result is immutable, so the last few
    distinct catalogs are memoized by content: one Base publish binds the same catalog through
    the envelope provenance, the manifest bind and the staged re-validation, and each full parse
    of the shipped catalog costs seconds. A rejected catalog is not memoized and fails again."""
    return _parse_mtrd_cached(bytes(data))


# Two entries: a publish that swaps one catalog for another holds both. A parsed shipped
# catalog is about 33 MB.
@functools.lru_cache(maxsize=2)
def _parse_mtrd_cached(data: bytes) -> ParsedCatalog:
    if len(data) < v1.MTRD_HEADER_BYTES + MTRD_DIRECTORY_BYTES or \
            len(data) > v1.MAX_CATALOG_BYTES:
        raise v1.CatalogError("schema-v2 MTRD byte length is outside bounds")
    (magic, schema, header_bytes, file_bytes, section_count, flags,
     directory_offset, directory_bytes, reserved) = v1.MTRD_HEADER.unpack_from(data)
    if (magic != v1.CATALOG_MAGIC or schema != CATALOG_SCHEMA_VERSION or
            header_bytes != v1.MTRD_HEADER_BYTES or file_bytes != len(data) or
            section_count != MTRD_SECTION_COUNT or flags != 0 or
            directory_offset != v1.MTRD_HEADER_BYTES or
            directory_bytes != MTRD_DIRECTORY_BYTES or any(reserved)):
        raise v1.CatalogError("schema-v2 MTRD header is invalid")
    sections = {}
    claimed_end = v1.MTRD_HEADER_BYTES + MTRD_DIRECTORY_BYTES
    for index, kind in enumerate(SectionKind):
        descriptor = v1.MTRD_HEADER_BYTES + index * v1.MTRD_SECTION.size
        kind_raw, version, section_flags, offset, size, count, stride = \
            v1.MTRD_SECTION.unpack_from(data, descriptor)
        if (kind_raw != int(kind) or version != 1 or section_flags != 0 or
                count > SECTION_LIMITS[kind] or stride != SECTION_STRIDES[kind] or
                offset % 8 or offset < claimed_end or offset + size > len(data) or
                any(data[claimed_end:offset]) or (stride and size != count * stride)):
            raise v1.CatalogError("schema-v2 MTRD section descriptor is invalid")
        sections[kind] = CatalogSection(kind, data[offset:offset + size], count)
        claimed_end = offset + size
    if claimed_end != len(data):
        raise v1.CatalogError("schema-v2 MTRD has trailing bytes")
    v1_sections = {
        v1.SectionKind(int(kind)): v1.CatalogSection(
            v1.SectionKind(int(kind)), sections[kind].payload, sections[kind].count)
        for kind in tuple(SectionKind)[:10]
    }
    base = v1.parse_mtrd(v1.encode_mtrd(v1_sections))
    rep_section = sections[SectionKind.REPRESENTATIONS]
    rows = v1._parse_variable_entries(
        rep_section.payload, rep_section.count, "representation")
    candidates = tuple(_parse_candidate(row) for row in rows)
    ids = tuple(candidate.core_id() for candidate in candidates)
    if ids != tuple(sorted(set(ids))):
        raise v1.CatalogError(
            "schema-v2 representation candidate table is duplicate or noncanonical")
    _bind(base, candidates)
    return ParsedCatalog(MappingProxyType(sections), base, candidates)
