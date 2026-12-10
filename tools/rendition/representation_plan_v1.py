"""ADR 0033 P0 representation policy and deterministic route planning.

The production rendition resolver remains cooked-only in P0.  This module is the
portable executable contract for the schema-v2 planning seam that P1 will consume.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from enum import IntEnum, IntFlag
from typing import Iterable

from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1 as catalog
from tools.rendition import strict_json


CONTENT_CONTRACT_REVISION = 8
POLICY_SCHEMA = "mattekar.representation-policy.v1"
SIDECAR_NAME = "rendition_representation_policy.json"
MAX_ROUTES_PER_CANDIDATE = 2
MAX_RECORDS_PER_ROUTE = 262_144
MAX_DEPENDENCIES_PER_RECORD = 1_048_576
MAX_POLICY_SCOPES = 4_096
MAX_POLICY_EXACT = 262_144
MAX_PLAN_ASSIGNMENTS = 524_288
MAX_PLAN_REASONS = 524_288


class RepresentationPlanError(ValueError):
    """A representation contract value is malformed, ambiguous, or ineligible."""


class RepresentationKind(IntEnum):
    COOKED_OBJECT = 0
    RUNTIME_ARCHIVE = 1


class RepresentationPreference(IntEnum):
    COOKED_ONLY = 0
    PREFER_RUNTIME_ALLOW_COOKED = 1


class ArchiveRecordKind(IntEnum):
    ACTX_V2 = 0
    ACMB_V1 = 1
    ACSM_V1 = 2
    ACAN_V1 = 3
    ACAN_V2 = 4
    ACRG_V1 = 5
    ACWV_V1 = 6


class PresentationObjectKind(IntEnum):
    TEXTURE = 0
    MATERIAL_BINDING = 1
    STATIC_MESH = 2
    RIGID_ANIMATION = 3
    SKELETAL_MESH = 4
    SOUND = 5


class FeatureLevel(IntEnum):
    ES3_1 = 0
    SM5 = 1
    SM6 = 2


class DynamicGIMode(IntEnum):
    NONE = 0
    SCREEN_SPACE = 1
    LUMEN = 2


class ReflectionMode(IntEnum):
    NONE = 0
    SCREEN_SPACE = 1
    LUMEN = 2


class LumenMode(IntEnum):
    DISABLED = 0
    SOFTWARE = 1
    HARDWARE = 2


class RendererCapability(IntFlag):
    NONE = 0
    DISTANCE_FIELDS = 1 << 0
    LUMEN_CARDS = 1 << 1
    SOFTWARE_LUMEN = 1 << 2
    GLOBAL_DISTANCE_FIELD = 1 << 3
    RAY_TRACING_GEOMETRY = 1 << 4


class RouteFallbackReason(IntEnum):
    SELECTED = 0
    POLICY_COOKED_ONLY = 1
    RUNTIME_RECORD_INELIGIBLE = 2
    PARTICIPANT_CAPABILITY_MISSING = 3
    RENDERER_UNSUPPORTED = 4
    TRANSACTION_UNAVAILABLE = 5
    COOKED_FALLBACK = 6
    TERMINAL_MISSING = 7
    RUNTIME_BUDGET_PRESSURE = 8
    RUNTIME_CONSTRUCTION_FAILURE = 9
    RUNTIME_ARCHIVE_UNAVAILABLE = 10
    RUNTIME_SOURCE_UNSUPPORTED = 11


def _error(message: str):
    raise RepresentationPlanError(message)


def _hash32(value: bytes, label: str) -> bytes:
    if not isinstance(value, bytes) or len(value) != 32:
        _error(f"{label} must be 32 bytes")
    return value


def _u32(value: int, label: str) -> bytes:
    if not isinstance(value, int) or isinstance(value, bool) or not 0 <= value <= 0xFFFFFFFF:
        _error(f"{label} is outside uint32")
    return struct.pack("<I", value)


def _counted(value: bytes) -> bytes:
    return _u32(len(value), "field byte count") + value


def _enum(value, enum_type, label: str) -> int:
    if not isinstance(value, enum_type):
        _error(f"{label} is an unknown enum")
    return int(value)


def _enum_mask(value: RendererCapability, label: str) -> int:
    if not isinstance(value, RendererCapability):
        _error(f"{label} is not a renderer-capability mask")
    known = int(
        RendererCapability.DISTANCE_FIELDS |
        RendererCapability.LUMEN_CARDS |
        RendererCapability.SOFTWARE_LUMEN |
        RendererCapability.GLOBAL_DISTANCE_FIELD |
        RendererCapability.RAY_TRACING_GEOMETRY
    )
    if int(value) & ~known:
        _error(f"{label} contains an unknown bit")
    return int(value)


@dataclass(frozen=True)
class ExactArchiveArtifact:
    pack_content_id: bytes
    pack_role: catalog.PackRole
    relative_path: str
    byte_count: int
    sha256: bytes

    def canonical_bytes(self) -> bytes:
        pack_id = _hash32(self.pack_content_id, "archive PackContentId")
        if self.pack_role != catalog.PackRole.LOCAL:
            _error("runtime archive artifact must belong to the active Local pack")
        try:
            path = artifact.normalized_relative_name(self.relative_path)
        except artifact.ArtifactError as exc:
            raise RepresentationPlanError(str(exc)) from exc
        if not path.lower().endswith(".accontent"):
            _error("runtime archive path must end in .accontent")
        if not isinstance(self.byte_count, int) or isinstance(self.byte_count, bool) or \
                not 0 <= self.byte_count <= 0xFFFFFFFFFFFFFFFF:
            _error("archive byte count is outside uint64")
        digest = _hash32(self.sha256, "archive SHA-256")
        return bytes((int(self.pack_role),)) + pack_id + _counted(path.encode("ascii")) + \
            struct.pack("<Q", self.byte_count) + digest


@dataclass(frozen=True)
class RuntimeRecordReference:
    artifact: ExactArchiveArtifact
    archive_contract: str
    archive_version: int
    record_kind: ArchiveRecordKind
    semantic_record_key: catalog.AssetKey
    object_kind: PresentationObjectKind
    dependency_keys: tuple[catalog.AssetKey, ...] = ()

    def canonical_bytes(self) -> bytes:
        artifact_bytes = self.artifact.canonical_bytes()
        try:
            contract = strict_json.slug(self.archive_contract, "archive contract").encode("ascii")
        except strict_json.StrictJsonError as exc:
            raise RepresentationPlanError(str(exc)) from exc
        version = _u32(self.archive_version, "archive version")
        kind = _enum(self.record_kind, ArchiveRecordKind, "archive record kind")
        object_kind = _enum(self.object_kind, PresentationObjectKind, "presentation object kind")
        key = self.semantic_record_key.canonical_bytes()
        dependencies = tuple(sorted(
            (dependency.canonical_bytes() for dependency in self.dependency_keys)))
        if len(dependencies) > MAX_DEPENDENCIES_PER_RECORD:
            _error("runtime record dependency count exceeds its bound")
        if len(dependencies) != len(set(dependencies)):
            _error("runtime record dependencies are duplicate")
        fields = [artifact_bytes, _counted(contract), version, bytes((kind, object_kind)),
                  _counted(key), _u32(len(dependencies), "dependency count")]
        fields.extend(_counted(dependency) for dependency in dependencies)
        return b"".join(fields)

    def is_initially_eligible(self) -> bool:
        pair = (self.record_kind, self.archive_contract, self.archive_version, self.object_kind)
        return pair in {
            (ArchiveRecordKind.ACTX_V2, "actx", 2, PresentationObjectKind.TEXTURE),
            (ArchiveRecordKind.ACMB_V1, "acmb", 1, PresentationObjectKind.MATERIAL_BINDING),
            (ArchiveRecordKind.ACSM_V1, "acsm", 1, PresentationObjectKind.STATIC_MESH),
            (ArchiveRecordKind.ACAN_V2, "acan", 2,
             PresentationObjectKind.RIGID_ANIMATION),
            # ADR 0033 P3: the ACRG rig record stands for the runtime-assembled skeletal mesh.
            (ArchiveRecordKind.ACRG_V1, "acrg", 1, PresentationObjectKind.SKELETAL_MESH),
            # ADR 0033 P3: the ACWV wave record stands for a runtime-built USoundWave.
            (ArchiveRecordKind.ACWV_V1, "acwv", 1, PresentationObjectKind.SOUND),
        }


@dataclass(frozen=True)
class RepresentationRecordV2:
    semantic_core_id: bytes
    representation: RepresentationKind
    cooked_object_path: str | None = None
    runtime: RuntimeRecordReference | None = None
    provided_renderer_capabilities: RendererCapability = RendererCapability.NONE

    def _has_immutable_cooked_identity(self) -> bool:
        return (type(self.representation) is RepresentationKind
                and self.representation == RepresentationKind.COOKED_OBJECT
                and self.runtime is None
                and type(self.semantic_core_id) is bytes and type(self.cooked_object_path) is str
                and type(self.provided_renderer_capabilities) is RendererCapability)

    def core_id(self) -> bytes:
        # Catalog parsing and canonical serialization both ask for this validated identity.
        cached = self.__dict__.get("_cached_core_id")
        if cached is not None:
            return cached
        semantic = _hash32(self.semantic_core_id, "semantic record core id")
        representation = _enum(self.representation, RepresentationKind, "representation kind")
        renderer = _enum_mask(self.provided_renderer_capabilities, "provided renderer capabilities")
        if self.representation == RepresentationKind.COOKED_OBJECT:
            if self.runtime is not None or not isinstance(self.cooked_object_path, str):
                _error("cooked record requires only a cooked object path")
            try:
                path = self.cooked_object_path.encode("ascii")
            except UnicodeEncodeError as exc:
                raise RepresentationPlanError("cooked object path must be ASCII") from exc
            if not path.startswith((b"/Game/", b"/AcBridge/")):
                _error("cooked object path is outside approved roots")
            payload = _counted(path)
        else:
            if self.cooked_object_path is not None or self.runtime is None:
                _error("runtime record requires only an archive reference")
            payload = self.runtime.canonical_bytes()
        identity = catalog.canonical_hash(
            "MattekarRecordCoreV2",
            (semantic, bytes((representation,)), struct.pack("<I", renderer), payload),
        )
        # Runtime references can contain mutable dependency or qualifier lists.
        if self._has_immutable_cooked_identity():
            object.__setattr__(self, "_cached_core_id", identity)
        return identity


@dataclass(frozen=True)
class RepresentationRoute:
    representation: RepresentationKind
    records: tuple[RepresentationRecordV2, ...]

    def validate(self) -> None:
        _enum(self.representation, RepresentationKind, "representation kind")
        if not self.records or len(self.records) > MAX_RECORDS_PER_ROUTE:
            _error("representation route record count is outside bounds")
        record_kinds = tuple(record.representation for record in self.records)
        if self.representation == RepresentationKind.COOKED_OBJECT and any(
                kind != RepresentationKind.COOKED_OBJECT for kind in record_kinds):
            _error("cooked route contains a runtime record")
        if self.representation == RepresentationKind.RUNTIME_ARCHIVE and \
                RepresentationKind.RUNTIME_ARCHIVE not in record_kinds:
            _error("runtime route contains no runtime record")
        ids = tuple(record.core_id() for record in self.records)
        if ids != tuple(sorted(set(ids))):
            _error("representation route records are duplicate or noncanonical")

    def route_id(self) -> bytes:
        cached = self.__dict__.get("_cached_route_id")
        if cached is not None:
            return cached
        self.validate()
        ids = tuple(record.core_id() for record in self.records)
        identity = catalog.canonical_hash(
            "MattekarRepresentationRouteV1",
            (bytes((int(self.representation),)), _u32(len(ids), "route record count"), *ids),
        )
        if (type(self.representation) is RepresentationKind and type(self.records) is tuple
                and all(type(record) is RepresentationRecordV2 and record._has_immutable_cooked_identity()
                        for record in self.records)):
            object.__setattr__(self, "_cached_route_id", identity)
        return identity

    def provided_capabilities(self) -> RendererCapability:
        self.validate()
        if self.representation == RepresentationKind.COOKED_OBJECT:
            return RendererCapability(
                RendererCapability.DISTANCE_FIELDS |
                RendererCapability.LUMEN_CARDS |
                RendererCapability.SOFTWARE_LUMEN |
                RendererCapability.GLOBAL_DISTANCE_FIELD |
                RendererCapability.RAY_TRACING_GEOMETRY
            )
        provided = RendererCapability(0x1F)
        for record in self.records:
            if record.representation == RepresentationKind.COOKED_OBJECT:
                continue
            if record.runtime is not None and record.runtime.object_kind in (
                    PresentationObjectKind.STATIC_MESH,
                    PresentationObjectKind.SKELETAL_MESH):
                provided &= record.provided_renderer_capabilities
        return provided

    def initially_eligible(self) -> bool:
        runtime_records = tuple(record for record in self.records
                                if record.representation == RepresentationKind.RUNTIME_ARCHIVE)
        return self.representation == RepresentationKind.RUNTIME_ARCHIVE and \
            bool(runtime_records) and all(
                record.runtime is not None and record.runtime.is_initially_eligible()
                for record in runtime_records)


@dataclass(frozen=True)
class CandidateRepresentationsV2:
    semantic_candidate_core_id: bytes
    routes: tuple[RepresentationRoute, ...]

    def validate(self) -> None:
        _hash32(self.semantic_candidate_core_id, "semantic candidate core id")
        if not self.routes or len(self.routes) > MAX_ROUTES_PER_CANDIDATE:
            _error("candidate representation-route count is outside bounds")
        kinds = tuple(route.representation for route in self.routes)
        if len(kinds) != len(set(kinds)):
            _error("candidate contains duplicate representation kinds")
        ids = tuple(route.route_id() for route in self.routes)
        if len(ids) != len(set(ids)):
            _error("candidate contains duplicate representation route identities")
        if RepresentationKind.RUNTIME_ARCHIVE in kinds and \
                RepresentationKind.COOKED_OBJECT not in kinds:
            _error("runtime candidate requires an equivalent cooked route in P0-P2")
        if len(kinds) == 2 and kinds != (
                RepresentationKind.RUNTIME_ARCHIVE, RepresentationKind.COOKED_OBJECT):
            _error("candidate representation routes are not in runtime/cooked order")

    def core_id(self) -> bytes:
        self.validate()
        rows = tuple(
            bytes((int(route.representation),)) + route.route_id()
            for route in self.routes
        )
        return catalog.canonical_hash(
            "MattekarCandidateCoreV2",
            (self.semantic_candidate_core_id, _u32(len(rows), "candidate route count"), *rows),
        )

    def route(self, kind: RepresentationKind) -> RepresentationRoute | None:
        return next((route for route in self.routes if route.representation == kind), None)


@dataclass(frozen=True)
class RepresentationPolicyScope:
    namespace: catalog.Namespace
    family: catalog.PresentationFamily
    rendition: catalog.Rendition
    preference: RepresentationPreference
    semantic_kind: catalog.AssetKind | None = None

    def sort_key(self):
        return (
            _enum(self.namespace, catalog.Namespace, "policy namespace"),
            self.semantic_kind is not None,
            -1 if self.semantic_kind is None else _enum(
                self.semantic_kind, catalog.AssetKind, "policy semantic kind"),
            _enum(self.family, catalog.PresentationFamily, "policy family"),
            _enum(self.rendition, catalog.Rendition, "policy rendition"),
        )

    def validate(self):
        self.sort_key()
        preference = _enum(self.preference, RepresentationPreference, "representation preference")
        if preference == RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED and self.family not in {
                catalog.PresentationFamily.WORLD_ART,
                catalog.PresentationFamily.CHARACTERS,
                catalog.PresentationFamily.ANIMATION,
                catalog.PresentationFamily.AUDIO_SOURCES}:
            _error("runtime preference is outside the allowed presentation families")


@dataclass(frozen=True)
class RepresentationPolicyExact:
    target_key: catalog.AssetKey
    family: catalog.PresentationFamily
    rendition: catalog.Rendition
    preference: RepresentationPreference

    def sort_key(self):
        return (self.target_key.canonical_bytes(),
                _enum(self.family, catalog.PresentationFamily, "policy family"),
                _enum(self.rendition, catalog.Rendition, "policy rendition"))

    def validate(self):
        self.sort_key()
        preference = _enum(self.preference, RepresentationPreference, "representation preference")
        if preference == RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED and self.family not in {
                catalog.PresentationFamily.WORLD_ART,
                catalog.PresentationFamily.CHARACTERS,
                catalog.PresentationFamily.ANIMATION,
                catalog.PresentationFamily.AUDIO_SOURCES}:
            _error("runtime preference is outside the allowed presentation families")


@dataclass(frozen=True)
class RepresentationPolicyV1:
    content_contract_revision: int
    scopes: tuple[RepresentationPolicyScope, ...] = ()
    exact: tuple[RepresentationPolicyExact, ...] = ()

    def validate(self):
        if self.content_contract_revision != CONTENT_CONTRACT_REVISION:
            _error("representation policy requires content-contract revision 8")
        if len(self.scopes) > MAX_POLICY_SCOPES or len(self.exact) > MAX_POLICY_EXACT:
            _error("representation policy exceeds its row bounds")
        for row in self.scopes:
            row.validate()
        for row in self.exact:
            row.validate()
        scope_keys = tuple(row.sort_key() for row in self.scopes)
        exact_keys = tuple(row.sort_key() for row in self.exact)
        if scope_keys != tuple(sorted(set(scope_keys))):
            _error("representation policy scopes are duplicate or noncanonical")
        if exact_keys != tuple(sorted(set(exact_keys))):
            _error("representation policy exact rows are duplicate or noncanonical")

    def canonical_json(self) -> bytes:
        self.validate()
        value = {
            "schema": POLICY_SCHEMA,
            "content_contract_revision": self.content_contract_revision,
            "scopes": [{
                "namespace": int(row.namespace),
                "semantic_kind": None if row.semantic_kind is None else int(row.semantic_kind),
                "family": int(row.family),
                "rendition": int(row.rendition),
                "preference": int(row.preference),
            } for row in self.scopes],
            "exact": [{
                "target_key": strict_json.key_to_json(row.target_key),
                "family": int(row.family),
                "rendition": int(row.rendition),
                "preference": int(row.preference),
            } for row in self.exact],
        }
        return strict_json.canonical_bytes(value, label="representation policy")

    def resolve(self, target: catalog.AssetKey, family: catalog.PresentationFamily,
                rendition: catalog.Rendition) -> RepresentationPreference:
        self.validate()
        target_bytes = target.canonical_bytes()
        for row in self.exact:
            if row.target_key.canonical_bytes() == target_bytes and \
                    row.family == family and row.rendition == rendition:
                return row.preference
        matches = [row for row in self.scopes if
                   row.namespace == target.namespace and row.family == family and
                   row.rendition == rendition and
                   (row.semantic_kind is None or row.semantic_kind == target.kind)]
        if not matches:
            return RepresentationPreference.COOKED_ONLY
        matches.sort(key=lambda row: row.semantic_kind is not None, reverse=True)
        return matches[0].preference


_POLICY_FIELDS = {"schema", "content_contract_revision", "scopes", "exact"}
_POLICY_SCOPE_FIELDS = {
    "namespace", "semantic_kind", "family", "rendition", "preference",
}
_POLICY_EXACT_FIELDS = {"target_key", "family", "rendition", "preference"}


def parse_policy(data: bytes) -> RepresentationPolicyV1:
    """Parse one strict closed-schema Base-owned RepresentationPolicyV1 table."""
    try:
        value = strict_json.loads(data)
        strict_json.require_members(value, _POLICY_FIELDS, "representation policy")
        if value["schema"] != POLICY_SCHEMA:
            _error("representation policy schema is unknown")
        revision = strict_json.uint(
            value["content_contract_revision"], "content-contract revision")
        if not isinstance(value["scopes"], list) or len(value["scopes"]) > MAX_POLICY_SCOPES:
            _error("representation policy scopes are not a bounded array")
        if not isinstance(value["exact"], list) or len(value["exact"]) > MAX_POLICY_EXACT:
            _error("representation policy exact rows are not a bounded array")
        scopes = []
        for item in value["scopes"]:
            strict_json.require_members(item, _POLICY_SCOPE_FIELDS, "representation policy scope")
            semantic_kind = item["semantic_kind"]
            scopes.append(RepresentationPolicyScope(
                strict_json.enum_value(item["namespace"], catalog.Namespace, "policy namespace"),
                strict_json.enum_value(item["family"], catalog.PresentationFamily, "policy family"),
                strict_json.enum_value(item["rendition"], catalog.Rendition, "policy rendition"),
                strict_json.enum_value(
                    item["preference"], RepresentationPreference, "representation preference"),
                None if semantic_kind is None else strict_json.enum_value(
                    semantic_kind, catalog.AssetKind, "policy semantic kind"),
            ))
        exact = []
        for item in value["exact"]:
            strict_json.require_members(item, _POLICY_EXACT_FIELDS, "representation policy exact row")
            exact.append(RepresentationPolicyExact(
                strict_json.key_from_json(item["target_key"], "policy target key"),
                strict_json.enum_value(item["family"], catalog.PresentationFamily, "policy family"),
                strict_json.enum_value(item["rendition"], catalog.Rendition, "policy rendition"),
                strict_json.enum_value(
                    item["preference"], RepresentationPreference, "representation preference"),
            ))
        result = RepresentationPolicyV1(revision, tuple(scopes), tuple(exact))
        result.validate()
        return result
    except RepresentationPlanError:
        raise
    except (strict_json.StrictJsonError, catalog.CatalogError) as exc:
        raise RepresentationPlanError(str(exc)) from exc


@dataclass(frozen=True)
class RendererCapabilityV1:
    feature_level: FeatureLevel
    platform_supports_distance_fields: bool
    platform_supports_hardware_ray_tracing: bool
    distance_fields_enabled: bool
    dynamic_gi_mode: DynamicGIMode
    reflection_mode: ReflectionMode
    lumen_mode: LumenMode
    hardware_ray_tracing_enabled: bool
    route_requires_ray_tracing_geometry: bool

    def validate(self):
        _enum(self.feature_level, FeatureLevel, "RHI feature level")
        _enum(self.dynamic_gi_mode, DynamicGIMode, "dynamic GI mode")
        _enum(self.reflection_mode, ReflectionMode, "reflection mode")
        _enum(self.lumen_mode, LumenMode, "Lumen mode")
        bools = (
            self.platform_supports_distance_fields,
            self.platform_supports_hardware_ray_tracing,
            self.distance_fields_enabled,
            self.hardware_ray_tracing_enabled,
            self.route_requires_ray_tracing_geometry,
        )
        if any(type(value) is not bool for value in bools):
            _error("renderer capability switches must be booleans")
        if self.distance_fields_enabled and not self.platform_supports_distance_fields:
            _error("distance fields are enabled on an unsupported platform")
        if self.hardware_ray_tracing_enabled and not self.platform_supports_hardware_ray_tracing:
            _error("hardware ray tracing is enabled on an unsupported platform")
        lumen_active = self.dynamic_gi_mode == DynamicGIMode.LUMEN or \
            self.reflection_mode == ReflectionMode.LUMEN
        if lumen_active != (self.lumen_mode != LumenMode.DISABLED):
            _error("Lumen mode disagrees with the active GI/reflection choices")
        if self.lumen_mode == LumenMode.HARDWARE and not self.hardware_ray_tracing_enabled:
            _error("hardware Lumen requires hardware ray tracing")

    def required_capabilities(self) -> RendererCapability:
        self.validate()
        required = RendererCapability.NONE
        if self.distance_fields_enabled:
            required |= RendererCapability.DISTANCE_FIELDS
        if self.lumen_mode != LumenMode.DISABLED:
            required |= RendererCapability.LUMEN_CARDS
        if self.lumen_mode == LumenMode.SOFTWARE:
            required |= RendererCapability.SOFTWARE_LUMEN | RendererCapability.GLOBAL_DISTANCE_FIELD
        if self.route_requires_ray_tracing_geometry:
            required |= RendererCapability.RAY_TRACING_GEOMETRY
        return required

    def canonical_bytes(self) -> bytes:
        self.validate()
        return bytes((
            int(self.feature_level),
            self.platform_supports_distance_fields,
            self.platform_supports_hardware_ray_tracing,
            self.distance_fields_enabled,
            int(self.dynamic_gi_mode),
            int(self.reflection_mode),
            int(self.lumen_mode),
            self.hardware_ray_tracing_enabled,
            self.route_requires_ray_tracing_geometry,
        ))


@dataclass(frozen=True)
class RouteSelection:
    route: RepresentationRoute | None
    reason: RouteFallbackReason
    attempted_runtime_route_id: bytes | None = None
    runtime_failure: RouteFallbackReason | None = None


def select_route(candidate: CandidateRepresentationsV2, policy: RepresentationPolicyV1,
                 target: catalog.AssetKey, family: catalog.PresentationFamily,
                 rendition: catalog.Rendition, renderer: RendererCapabilityV1,
                 *, participant_has_runtime_cache_v1: bool,
                 unavailable_route_ids: Iterable[bytes] = ()) -> RouteSelection:
    """Select one complete route without probing files, packages, or cache liveness."""
    candidate.validate()
    renderer.validate()
    if type(participant_has_runtime_cache_v1) is not bool:
        _error("participant runtime-cache capability must be boolean")
    unavailable = frozenset(_hash32(value, "unavailable route id")
                            for value in unavailable_route_ids)
    runtime = candidate.route(RepresentationKind.RUNTIME_ARCHIVE)
    cooked = candidate.route(RepresentationKind.COOKED_OBJECT)
    preference = policy.resolve(target, family, rendition)
    failure = RouteFallbackReason.POLICY_COOKED_ONLY
    runtime_id = runtime.route_id() if runtime is not None else None
    if preference == RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED and runtime is not None:
        if not participant_has_runtime_cache_v1:
            failure = RouteFallbackReason.PARTICIPANT_CAPABILITY_MISSING
        elif not runtime.initially_eligible():
            failure = RouteFallbackReason.RUNTIME_RECORD_INELIGIBLE
        elif runtime_id in unavailable:
            failure = RouteFallbackReason.TRANSACTION_UNAVAILABLE
        elif renderer.required_capabilities() & ~runtime.provided_capabilities():
            failure = RouteFallbackReason.RENDERER_UNSUPPORTED
        else:
            return RouteSelection(runtime, RouteFallbackReason.SELECTED, runtime_id, None)
    if cooked is not None and cooked.route_id() not in unavailable:
        return RouteSelection(cooked, RouteFallbackReason.COOKED_FALLBACK, runtime_id, failure)
    return RouteSelection(None, RouteFallbackReason.TERMINAL_MISSING, runtime_id, failure)


@dataclass(frozen=True)
class TargetAssignmentV2:
    family: catalog.PresentationFamily
    target_key: catalog.AssetKey
    provider_candidate_id: bytes
    representation_route_id: bytes

    def sort_key(self):
        return (_enum(self.family, catalog.PresentationFamily, "assignment family"),
                self.target_key.canonical_bytes())

    def canonical_bytes(self) -> bytes:
        key = self.target_key.canonical_bytes()
        return bytes((int(self.family),)) + _counted(key) + \
            _hash32(self.provider_candidate_id, "assignment ProviderCandidateId") + \
            _hash32(self.representation_route_id, "assignment RepresentationRouteId")


@dataclass(frozen=True)
class RepresentationReasonRowV2:
    family: catalog.PresentationFamily
    target_key: catalog.AssetKey
    reason: RouteFallbackReason

    def sort_key(self):
        return (_enum(self.family, catalog.PresentationFamily, "reason family"),
                self.target_key.canonical_bytes(),
                _enum(self.reason, RouteFallbackReason, "representation plan reason"))

    def identity(self):
        return (_enum(self.family, catalog.PresentationFamily, "reason family"),
                self.target_key.canonical_bytes())

    def row_bytes(self):
        key = self.target_key.canonical_bytes()
        return bytes((_enum(self.family, catalog.PresentationFamily, "reason family"),)) + \
            _counted(key) + bytes((_enum(
                self.reason, RouteFallbackReason, "representation plan reason"),))


def plan_hash_v2(snapshot_id: bytes, requested, effective, selected_tuple_id: bytes | None,
                  assignments: Iterable[TargetAssignmentV2],
                  reasons: Iterable[RepresentationReasonRowV2]) -> bytes:
    snapshot = _hash32(snapshot_id, "CatalogSnapshotId")
    requested = tuple(requested)
    effective = tuple(effective)
    if len(requested) != len(catalog.PresentationFamily) or \
            len(effective) != len(catalog.PresentationFamily) or \
            any(not isinstance(value, catalog.Rendition) for value in requested + effective):
        _error("plan vectors must contain all eight rendition values")
    if any(actual > wanted for wanted, actual in zip(requested, effective)):
        _error("effective family vector promotes above the request")
    if selected_tuple_id is None:
        tuple_field = b"\0"
    else:
        tuple_field = b"\1" + _hash32(selected_tuple_id, "compatibility tuple id")
    rows = tuple(sorted(assignments, key=TargetAssignmentV2.sort_key))
    if len(rows) > MAX_PLAN_ASSIGNMENTS:
        _error("v2 plan assignment count exceeds its bound")
    keys = tuple(row.sort_key() for row in rows)
    if len(keys) != len(set(keys)):
        _error("duplicate v2 plan assignment")
    reason_rows = tuple(sorted(reasons, key=lambda row: row.sort_key()))
    if len(reason_rows) > MAX_PLAN_REASONS:
        _error("v2 plan reason count exceeds its bound")
    reason_keys = tuple(row.identity() for row in reason_rows)
    if len(reason_keys) != len(set(reason_keys)):
        _error("duplicate v2 plan reason target")
    return catalog.canonical_hash(
        "MattekarPlanV2",
        (snapshot, bytes(int(value) for value in requested),
         bytes(int(value) for value in effective), tuple_field,
         _u32(len(rows), "assignment count"),
         *(row.canonical_bytes() for row in rows),
         _u32(len(reason_rows), "reason count"),
         *(row.row_bytes() for row in reason_rows)),
    )


def plan_chain_id_v2(plan_hashes: Iterable[bytes]) -> bytes:
    rows = tuple(_hash32(value, "PlanHash") for value in plan_hashes)
    if not rows or len(rows) > 6_561 or len(rows) != len(set(rows)):
        _error("v2 fallback chain is empty, duplicate, or excessive")
    return catalog.canonical_hash(
        "MattekarPlanChainV2", (_u32(len(rows), "plan count"), *rows))
