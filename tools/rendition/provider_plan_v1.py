"""ADR 0028 P0 provider binding and immutable plan identities.

This module is the executable reference for the read-only P0 contract in
``docs/rendition-provider-plan-v1.md``.  It deliberately owns no mounts, cache,
subsystem, settings, or activation state.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from enum import IntEnum
from typing import Iterable

from tools.rendition import authority_v1 as authority
from tools.rendition import catalog_v1 as catalog
from tools.rendition import strict_json


FIXTURE_SCHEMA = "mattekar.rendition-provider-plan-fixture.v1"
MAX_ACCEPTED_PACKS = len(catalog.PackRole)
MAX_RESOLVED_DEPENDENCIES = catalog.SECTION_LIMITS[catalog.SectionKind.DEPENDENCIES]
MAX_PLAN_ASSIGNMENTS = catalog.SECTION_LIMITS[catalog.SectionKind.RECORDS]
MAX_PLAN_REASONS = catalog.SECTION_LIMITS[catalog.SectionKind.COVERAGE]
MAX_PLAN_CHAIN = 3 ** len(catalog.PresentationFamily)
MAX_RESOLUTION_CASES = 1024


class ProviderPlanError(ValueError):
    """Provider or plan input is malformed, ambiguous, or noncanonical."""


class PlanReason(IntEnum):
    EXACT = 0
    EXPLICIT_TUPLE = 1
    COMMON_LOWER = 2
    ABSENT_TARGET = 3
    TERMINAL_MISSING = 4
    AUTHORITY_DENIED = 5
    DEPENDENCY_UNAVAILABLE = 6
    HIGHER_ONLY = 7


def _error(message):
    raise ProviderPlanError(message)


def _hash32(value, label):
    if not isinstance(value, bytes) or len(value) != 32:
        _error(f"{label} must be 32 bytes")
    return value


def _slug_bytes(value, label):
    try:
        strict_json.slug(value, label)
    except strict_json.StrictJsonError as exc:
        raise ProviderPlanError(str(exc)) from exc
    return value.encode("ascii")


def _counted(value):
    return struct.pack("<I", len(value)) + value


def _vector(value, label):
    try:
        value = tuple(value)
    except TypeError as exc:
        raise ProviderPlanError(f"{label} is not a vector") from exc
    if len(value) != len(catalog.PresentationFamily):
        _error(f"{label} must contain all eight presentation families")
    if any(not isinstance(item, catalog.Rendition) for item in value):
        _error(f"{label} contains an unknown rendition")
    return value


def _enum_byte(value, enum_type, label):
    if not isinstance(value, enum_type):
        _error(f"{label} is an unknown enum")
    return int(value)


@dataclass(frozen=True)
class AcceptedPack:
    role: catalog.PackRole
    pack_id: str
    content_id: bytes

    def sort_key(self):
        return (_enum_byte(self.role, catalog.PackRole, "pack role"),
                _slug_bytes(self.pack_id, "pack id"),
                _hash32(self.content_id, "PackContentId"))

    def row_bytes(self):
        pack_id = _slug_bytes(self.pack_id, "pack id")
        return bytes((_enum_byte(self.role, catalog.PackRole, "pack role"),)) + \
            _counted(pack_id) + _hash32(
            self.content_id, "PackContentId")


def catalog_snapshot_id(content_contract_revision, packs: Iterable[AcceptedPack]):
    if not isinstance(content_contract_revision, int) or isinstance(content_contract_revision, bool) \
            or not 0 <= content_contract_revision <= 0xFFFFFFFF:
        _error("content-contract revision is outside uint32")
    rows = tuple(sorted(packs, key=AcceptedPack.sort_key))
    if len(rows) > MAX_ACCEPTED_PACKS:
        _error("accepted-pack count exceeds v1 bound")
    identities = [row.sort_key() for row in rows]
    if len(identities) != len(set(identities)):
        _error("duplicate accepted pack")
    roles = [row.role for row in rows]
    if roles.count(catalog.PackRole.BASE) != 1 or len(roles) != len(set(roles)):
        _error("snapshot requires one Base and at most one pack per active role")
    fields = [struct.pack("<I", content_contract_revision), struct.pack("<I", len(rows))]
    fields.extend(row.row_bytes() for row in rows)
    return catalog.canonical_hash("MattekarCatalogSnapshotV1", fields)


@dataclass(frozen=True)
class ResolvedDependency:
    label: str
    bundle_key: catalog.AssetKey
    rendition: catalog.Rendition
    pack_content_id: bytes
    provider_candidate_id: bytes

    def sort_key(self):
        return (
            _slug_bytes(self.label, "dependency label"),
            self.bundle_key.canonical_bytes(),
            _enum_byte(self.rendition, catalog.Rendition, "dependency rendition"),
            _hash32(self.pack_content_id, "dependency PackContentId"),
            _hash32(self.provider_candidate_id, "dependency ProviderCandidateId"),
        )

    def row_bytes(self):
        label, key, rendition, pack_id, provider_id = self.sort_key()
        return _counted(label) + _counted(key) + bytes((rendition,)) + pack_id + provider_id


def provider_candidate_id(candidate_core_id, pack_content_id,
                          resolved_dependencies: Iterable[ResolvedDependency] = ()):
    candidate_core_id = _hash32(candidate_core_id, "CandidateCoreId")
    pack_content_id = _hash32(pack_content_id, "provider PackContentId")
    rows = tuple(sorted(resolved_dependencies, key=ResolvedDependency.sort_key))
    if len(rows) > MAX_RESOLVED_DEPENDENCIES:
        _error("resolved-dependency count exceeds v1 bound")
    identities = [row.sort_key() for row in rows]
    if len(identities) != len(set(identities)):
        _error("duplicate resolved dependency")
    fields = [candidate_core_id, pack_content_id, struct.pack("<I", len(rows))]
    fields.extend(row.row_bytes() for row in rows)
    return catalog.canonical_hash("MattekarProviderCandidateV1", fields)


@dataclass(frozen=True)
class TargetAssignment:
    family: catalog.PresentationFamily
    target_key: catalog.AssetKey
    provider_candidate_id: bytes

    def sort_key(self):
        return (_enum_byte(self.family, catalog.PresentationFamily, "assignment family"),
                self.target_key.canonical_bytes())

    def row_bytes(self):
        key = self.target_key.canonical_bytes()
        return bytes((_enum_byte(
            self.family, catalog.PresentationFamily, "assignment family"),)) + \
            _counted(key) + _hash32(
            self.provider_candidate_id, "assignment ProviderCandidateId")


@dataclass(frozen=True)
class ReasonRow:
    family: catalog.PresentationFamily
    target_key: catalog.AssetKey
    reason: PlanReason

    def sort_key(self):
        return (
            _enum_byte(self.family, catalog.PresentationFamily, "reason family"),
            self.target_key.canonical_bytes(),
            _enum_byte(self.reason, PlanReason, "plan reason"),
        )

    def identity(self):
        return (_enum_byte(self.family, catalog.PresentationFamily, "reason family"),
                self.target_key.canonical_bytes())

    def row_bytes(self):
        key = self.target_key.canonical_bytes()
        return bytes((_enum_byte(
            self.family, catalog.PresentationFamily, "reason family"),)) + \
            _counted(key) + bytes((_enum_byte(self.reason, PlanReason, "plan reason"),))


def plan_hash(snapshot_id, requested, effective, selected_tuple_id,
              assignments: Iterable[TargetAssignment], reasons: Iterable[ReasonRow]):
    snapshot_id = _hash32(snapshot_id, "CatalogSnapshotId")
    requested = _vector(requested, "requested family vector")
    effective = _vector(effective, "effective family vector")
    if any(actual > wanted for wanted, actual in zip(requested, effective)):
        _error("effective family vector promotes above the request")
    if selected_tuple_id is None:
        tuple_field = b"\0"
    else:
        tuple_field = b"\1" + _hash32(selected_tuple_id, "compatibility tuple id")
    assignments = tuple(sorted(assignments, key=TargetAssignment.sort_key))
    reasons = tuple(sorted(reasons, key=ReasonRow.sort_key))
    if len(assignments) > MAX_PLAN_ASSIGNMENTS:
        _error("plan-assignment count exceeds v1 bound")
    if len(reasons) > MAX_PLAN_REASONS:
        _error("plan-reason count exceeds v1 bound")
    assignment_keys = [row.sort_key() for row in assignments]
    if len(assignment_keys) != len(set(assignment_keys)):
        _error("duplicate plan assignment")
    reason_keys = [row.identity() for row in reasons]
    if len(reason_keys) != len(set(reason_keys)):
        _error("duplicate plan reason target")
    fields = [
        snapshot_id,
        bytes(int(item) for item in requested),
        bytes(int(item) for item in effective),
        tuple_field,
        struct.pack("<I", len(assignments)),
    ]
    fields.extend(row.row_bytes() for row in assignments)
    fields.append(struct.pack("<I", len(reasons)))
    fields.extend(row.row_bytes() for row in reasons)
    return catalog.canonical_hash("MattekarPlanV1", fields)


def plan_chain_id(plan_hashes: Iterable[bytes]):
    rows = tuple(plan_hashes)
    if not rows or len(rows) > MAX_PLAN_CHAIN:
        _error("fallback-chain length is outside v1 bounds")
    if any(not isinstance(row, bytes) or len(row) != 32 for row in rows):
        _error("fallback chain contains a malformed PlanHash")
    if len(rows) != len(set(rows)):
        _error("fallback chain contains a duplicate PlanHash")
    return catalog.canonical_hash(
        "MattekarPlanChainV1", (struct.pack("<I", len(rows)), *rows))


_ROLE_ORDER = {
    authority.AuthorityMode.BASE_ONLY: (catalog.PackRole.BASE,),
    authority.AuthorityMode.LOCAL_ONLY: (catalog.PackRole.LOCAL,),
    authority.AuthorityMode.PREFER_BASE_ALLOW_LOCAL:
        (catalog.PackRole.BASE, catalog.PackRole.LOCAL),
    authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE:
        (catalog.PackRole.LOCAL, catalog.PackRole.BASE),
    authority.AuthorityMode.DEVELOPMENT_ONLY: (catalog.PackRole.DEVELOPMENT,),
    authority.AuthorityMode.PREFER_DEVELOPMENT_ALLOW_BASE:
        (catalog.PackRole.DEVELOPMENT, catalog.PackRole.BASE),
    authority.AuthorityMode.PREFER_DEVELOPMENT_ALLOW_LOCAL:
        (catalog.PackRole.DEVELOPMENT, catalog.PackRole.LOCAL),
}


@dataclass(frozen=True)
class CandidateTarget:
    family: catalog.PresentationFamily
    target_key: catalog.AssetKey

    def sort_key(self):
        return (_enum_byte(self.family, catalog.PresentationFamily, "candidate target family"),
                self.target_key.canonical_bytes())


@dataclass(frozen=True)
class ProviderChoice:
    candidate_core_id: bytes
    pack: AcceptedPack
    bundle_key: catalog.AssetKey
    rendition: catalog.Rendition
    family_mask: int
    targets: tuple[CandidateTarget, ...]
    dependency_family_masks: tuple[int, ...] = ()
    compatibility: tuple[catalog.CompatibilitySpec, ...] = ()

    def validate(self):
        _hash32(self.candidate_core_id, "CandidateCoreId")
        self.pack.row_bytes()
        self.bundle_key.canonical_bytes()
        if not isinstance(self.rendition, catalog.Rendition):
            _error("provider choice has an unknown rendition")
        if not 0 < self.family_mask <= 0xFF:
            _error("provider choice has an invalid family mask")
        ordered = tuple(sorted(self.targets, key=CandidateTarget.sort_key))
        if not ordered or ordered != self.targets or len(ordered) != len(set(ordered)):
            _error("provider targets are empty, duplicate, or noncanonical")
        derived_mask = derive_family_mask(
            ordered, self.dependency_family_masks, self.compatibility)
        if derived_mask != self.family_mask:
            _error("provider family mask does not match its transitive closure")


def derive_family_mask(targets, dependency_family_masks=(), compatibility=()):
    """Derive a candidate mask from expanded targets and validated dependency masks."""
    derived_mask = 0
    for target in targets:
        if not isinstance(target, CandidateTarget):
            _error("provider target is malformed")
        derived_mask |= 1 << _enum_byte(
            target.family, catalog.PresentationFamily, "candidate target family")
    for dependency_mask in dependency_family_masks:
        if not isinstance(dependency_mask, int) or isinstance(dependency_mask, bool) or \
                not 0 < dependency_mask <= 0xFF:
            _error("provider dependency family mask is invalid")
        derived_mask |= dependency_mask
    for row in compatibility:
        row.validate()
        for family, (requested, effective) in enumerate(
                zip(row.requested, row.effective)):
            if (requested != catalog.Rendition.CLASSIC or
                    effective != catalog.Rendition.CLASSIC):
                derived_mask |= 1 << family
    return derived_mask


def _choose_role(modes, roles):
    modes = tuple(modes)
    roles = tuple(roles)
    if any(not isinstance(mode, authority.AuthorityMode) for mode in modes):
        _error("provider tie contains an unknown authority mode")
    if any(not isinstance(role, catalog.PackRole) for role in roles):
        _error("provider tie contains an unknown pack role")
    ranked = []
    for role in roles:
        rank = []
        for mode in modes:
            allowed_roles = _ROLE_ORDER.get(mode, ())
            if role not in allowed_roles:
                break
            rank.append(allowed_roles.index(role))
        else:
            ranked.append((tuple(rank), role))
    winners = [
        role for rank, role in ranked
        if all(all(left <= right for left, right in zip(rank, other_rank))
               for other_rank, _other in ranked)
    ]
    return winners[0] if len(winners) == 1 else None


def choose_provider(choices: Iterable[ProviderChoice], policy):
    """Choose one authorized provider for one logical bundle/rendition tie.

    Every provider must expose the same target/family closure.  Authority ranks
    are evaluated in canonical target order.  Two candidates at the same role
    and rank are ambiguous and reject instead of using input or mount order.
    """
    choices = tuple(choices)
    if not choices:
        _error("provider tie is empty")
    for choice in choices:
        choice.validate()
    first = choices[0]
    identity = (first.bundle_key.canonical_bytes(), first.rendition,
                first.family_mask, first.targets)
    if any((row.bundle_key.canonical_bytes(), row.rendition,
            row.family_mask, row.targets) != identity for row in choices[1:]):
        _error("provider tie candidates do not expose one logical closure")

    modes = tuple(policy.resolve(
        target.target_key, target.family, first.rendition) for target in first.targets)
    selected_role = _choose_role(modes, (choice.pack.role for choice in choices))
    if selected_role is None:
        any_allowed = any(all(
            choice.pack.role in _ROLE_ORDER.get(mode, ()) for mode in modes)
            for choice in choices)
        if not any_allowed:
            _error("no provider is authorized for the logical candidate")
        _error("provider tie has conflicting preferences or remains ambiguous")
    winners = [choice for choice in choices if choice.pack.role == selected_role]
    if len(winners) != 1:
        _error("provider tie has conflicting preferences or remains ambiguous")
    return winners[0]


def resolve_effective_vector(requested, family_mask, available_vectors, compatible_tuples=()):
    """Resolve one component without upward promotion.

    Exact requested vectors win, followed by certified tuples in canonical
    effective-vector order, then the highest common uniform rendition no higher
    than the component's lowest request.  ``available_vectors`` contains complete
    eight-family vectors; callers use Classic values for nonparticipating rows.
    """
    requested = _vector(requested, "requested family vector")
    if not isinstance(family_mask, int) or isinstance(family_mask, bool) or not 0 < family_mask <= 0xFF:
        _error("component family mask is invalid")
    participating = [
        family for family in catalog.PresentationFamily
        if family_mask & (1 << int(family))
    ]
    available = {_vector(row, "available family vector") for row in available_vectors}
    tuples = []
    for row in compatible_tuples:
        row.validate()
        for family, (tuple_requested, tuple_effective) in enumerate(
                zip(row.requested, row.effective)):
            if (tuple_requested != catalog.Rendition.CLASSIC or
                    tuple_effective != catalog.Rendition.CLASSIC) and not (
                    family_mask & (1 << family)):
                _error("compatibility tuple hides a family outside the component mask")
        if row.requested == requested and row.effective in available:
            tuples.append(row)
    if requested in available:
        return requested, None, PlanReason.EXACT
    if tuples:
        tuples.sort(key=lambda row: tuple(-int(value) for value in row.effective))
        selected = tuples[0]
        return selected.effective, selected.core_id(), PlanReason.EXPLICIT_TUPLE
    ceiling = min(requested[int(family)] for family in participating)
    for rendition in reversed(tuple(catalog.Rendition)):
        if rendition > ceiling:
            continue
        vector_row = list(requested)
        for family in participating:
            vector_row[int(family)] = rendition
        vector = tuple(vector_row)
        if vector in available:
            return vector, None, PlanReason.COMMON_LOWER
    return None, None, PlanReason.TERMINAL_MISSING


_FIXTURE_FIELDS = {
    "schema", "content_contract_revision", "packs", "catalog_snapshot_id",
    "provider_candidates", "requested", "effective", "selected_tuple_id",
    "assignments", "reasons", "plan_hash", "fallback_chain", "plan_chain_id",
    "provider_cases", "resolution_cases",
}
_PACK_FIELDS = {"role", "pack_id", "content_id"}
_PROVIDER_FIELDS = {
    "candidate_core_id", "pack_content_id", "dependencies", "provider_candidate_id",
}
_DEPENDENCY_FIELDS = {
    "label", "bundle_key", "rendition", "pack_content_id", "provider_candidate_id",
}
_ASSIGNMENT_FIELDS = {"family", "target_key", "provider_candidate_id"}
_REASON_FIELDS = {"family", "target_key", "reason"}
_RESOLUTION_FIELDS = {
    "family_mask", "requested", "available", "compatibility", "expected_effective",
    "expected_tuple_id", "expected_reason",
}
_COMPATIBILITY_FIELDS = {"requested", "effective"}
_PROVIDER_CASE_FIELDS = {
    "family_mask", "targets", "dependency_family_masks", "compatibility", "choices",
    "expected_role",
}
_PROVIDER_TARGET_FIELDS = {"family", "mode", "target_key"}
_PROVIDER_CHOICE_FIELDS = {"role", "closure_id"}


def _fixture_array(value, label, maximum):
    if not isinstance(value, list) or len(value) > maximum:
        _error(f"fixture {label} is not a bounded array")
    return value


def _fixture_vector(value, label):
    rows = _fixture_array(value, label, len(catalog.PresentationFamily))
    if len(rows) != len(catalog.PresentationFamily):
        _error(f"fixture {label} must contain all eight presentation families")
    return tuple(strict_json.enum_value(item, catalog.Rendition, label) for item in rows)


def parse_fixture(data):
    """Validate one shared Python/native identity fixture and recompute every id."""
    try:
        value = strict_json.loads(data)
        strict_json.require_members(value, _FIXTURE_FIELDS, "provider-plan fixture")
        if value["schema"] != FIXTURE_SCHEMA:
            _error("provider-plan fixture schema is unsupported")
        revision = strict_json.uint(
            value["content_contract_revision"], "content-contract revision")
        packs = []
        for row in _fixture_array(value["packs"], "packs", MAX_ACCEPTED_PACKS):
            strict_json.require_members(row, _PACK_FIELDS, "accepted pack")
            packs.append(AcceptedPack(
                strict_json.enum_value(row["role"], catalog.PackRole, "pack role"),
                strict_json.slug(row["pack_id"], "pack id"),
                strict_json.hex32(row["content_id"], "pack content id"),
            ))
        declared_snapshot = strict_json.hex32(
            value["catalog_snapshot_id"], "catalog snapshot id")
        if catalog_snapshot_id(revision, packs) != declared_snapshot:
            _error("CatalogSnapshotId mismatch")
        accepted_content_ids = {row.content_id for row in packs}

        provider_ids = []
        for row in _fixture_array(
                value["provider_candidates"], "provider candidates",
                catalog.SECTION_LIMITS[catalog.SectionKind.BUNDLES]):
            strict_json.require_members(row, _PROVIDER_FIELDS, "provider candidate")
            dependencies = []
            for dependency in _fixture_array(
                    row["dependencies"], "resolved dependencies", MAX_RESOLVED_DEPENDENCIES):
                strict_json.require_members(
                    dependency, _DEPENDENCY_FIELDS, "resolved dependency")
                dependencies.append(ResolvedDependency(
                    strict_json.slug(dependency["label"], "dependency label"),
                    strict_json.key_from_json(dependency["bundle_key"], "dependency bundle key"),
                    strict_json.enum_value(
                        dependency["rendition"], catalog.Rendition, "dependency rendition"),
                    strict_json.hex32(
                        dependency["pack_content_id"], "dependency pack content id"),
                    strict_json.hex32(
                        dependency["provider_candidate_id"],
                        "dependency provider candidate id"),
                ))
            provider_pack_content_id = strict_json.hex32(
                row["pack_content_id"], "provider pack content id")
            if provider_pack_content_id not in accepted_content_ids or any(
                    dependency.pack_content_id not in accepted_content_ids
                    for dependency in dependencies):
                _error("provider candidate references a pack outside the snapshot")
            computed = provider_candidate_id(
                strict_json.hex32(row["candidate_core_id"], "candidate core id"),
                provider_pack_content_id,
                dependencies,
            )
            declared = strict_json.hex32(
                row["provider_candidate_id"], "provider candidate id")
            if computed != declared:
                _error("ProviderCandidateId mismatch")
            provider_ids.append(computed)

        requested = _fixture_vector(value["requested"], "requested rendition")
        effective = _fixture_vector(value["effective"], "effective rendition")
        selected_tuple_id = value["selected_tuple_id"]
        if selected_tuple_id is not None:
            selected_tuple_id = strict_json.hex32(
                selected_tuple_id, "selected tuple id")
        assignments = []
        for row in _fixture_array(
                value["assignments"], "assignments", MAX_PLAN_ASSIGNMENTS):
            strict_json.require_members(row, _ASSIGNMENT_FIELDS, "plan assignment")
            assignments.append(TargetAssignment(
                strict_json.enum_value(row["family"], catalog.PresentationFamily,
                                       "assignment family"),
                strict_json.key_from_json(row["target_key"], "assignment target key"),
                strict_json.hex32(row["provider_candidate_id"],
                                  "assignment provider candidate id"),
            ))
        provider_id_set = set(provider_ids)
        if any(row.provider_candidate_id not in provider_id_set for row in assignments):
            _error("plan assignment references an unknown ProviderCandidateId")
        reasons = []
        for row in _fixture_array(value["reasons"], "reasons", MAX_PLAN_REASONS):
            strict_json.require_members(row, _REASON_FIELDS, "plan reason")
            reasons.append(ReasonRow(
                strict_json.enum_value(row["family"], catalog.PresentationFamily,
                                       "reason family"),
                strict_json.key_from_json(row["target_key"], "reason target key"),
                strict_json.enum_value(row["reason"], PlanReason, "plan reason"),
            ))
        computed_plan = plan_hash(
            declared_snapshot, requested, effective, selected_tuple_id, assignments, reasons)
        declared_plan = strict_json.hex32(value["plan_hash"], "plan hash")
        if computed_plan != declared_plan:
            _error("PlanHash mismatch")
        chain = [strict_json.hex32(item, "fallback PlanHash") for item in
                 _fixture_array(value["fallback_chain"], "fallback chain", MAX_PLAN_CHAIN)]
        declared_chain = strict_json.hex32(value["plan_chain_id"], "plan chain id")
        if plan_chain_id(chain) != declared_chain:
            _error("PlanChainId mismatch")

        for case in _fixture_array(
                value["resolution_cases"], "resolution cases", MAX_RESOLUTION_CASES):
            strict_json.require_members(case, _RESOLUTION_FIELDS, "resolution case")
            family_mask = strict_json.uint(case["family_mask"], "family mask", 0xFF)
            requested_case = _fixture_vector(
                case["requested"], "resolution requested rendition")
            available = tuple(_fixture_vector(
                row, "resolution available rendition") for row in
                _fixture_array(case["available"], "available vectors", MAX_PLAN_CHAIN))
            compatibility = []
            for row in _fixture_array(
                    case["compatibility"], "compatibility tuples",
                    catalog.SECTION_LIMITS[catalog.SectionKind.COMPATIBILITY]):
                strict_json.require_members(
                    row, _COMPATIBILITY_FIELDS, "resolution compatibility tuple")
                compatibility.append(catalog.CompatibilitySpec(
                    _fixture_vector(row["requested"], "compatibility requested rendition"),
                    _fixture_vector(row["effective"], "compatibility effective rendition"),
                ))
            expected_effective = case["expected_effective"]
            if expected_effective is not None:
                expected_effective = _fixture_vector(
                    expected_effective, "expected effective rendition")
            expected_tuple_id = case["expected_tuple_id"]
            if expected_tuple_id is not None:
                expected_tuple_id = strict_json.hex32(
                    expected_tuple_id, "expected tuple id")
            expected_reason = strict_json.enum_value(
                case["expected_reason"], PlanReason, "expected plan reason")
            actual = resolve_effective_vector(
                requested_case, family_mask, available, compatibility)
            if actual != (expected_effective, expected_tuple_id, expected_reason):
                _error("resolution case result mismatch")

        for case in _fixture_array(value["provider_cases"], "provider cases", 256):
            strict_json.require_members(case, _PROVIDER_CASE_FIELDS, "provider case")
            family_mask = strict_json.uint(case["family_mask"], "provider family mask", 0xFF)
            targets = []
            modes = []
            for row in _fixture_array(case["targets"], "provider targets", 256):
                strict_json.require_members(row, _PROVIDER_TARGET_FIELDS, "provider target")
                family = strict_json.enum_value(
                    row["family"], catalog.PresentationFamily, "provider target family")
                mode = strict_json.enum_value(
                    row["mode"], authority.AuthorityMode, "provider target authority mode")
                target_key = strict_json.key_from_json(
                    row["target_key"], "provider case target key")
                targets.append(CandidateTarget(family, target_key))
                modes.append(mode)
            dependency_masks = tuple(strict_json.uint(
                row, "dependency family mask", 0xFF) for row in
                _fixture_array(case["dependency_family_masks"], "dependency masks", 256))
            compatibility = []
            for row in _fixture_array(
                    case["compatibility"], "provider compatibility", 256):
                strict_json.require_members(
                    row, _COMPATIBILITY_FIELDS, "provider compatibility tuple")
                compatibility.append(catalog.CompatibilitySpec(
                    _fixture_vector(row["requested"], "provider compatibility requested"),
                    _fixture_vector(row["effective"], "provider compatibility effective"),
                ))
            roles = []
            closure_ids = []
            for row in _fixture_array(case["choices"], "provider choices", 16):
                strict_json.require_members(row, _PROVIDER_CHOICE_FIELDS, "provider choice")
                roles.append(strict_json.enum_value(
                    row["role"], catalog.PackRole, "provider choice role"))
                closure_ids.append(strict_json.hex32(
                    row["closure_id"], "provider choice closure id"))
            expected_role = case["expected_role"]
            if expected_role is not None:
                expected_role = strict_json.enum_value(
                    expected_role, catalog.PackRole, "expected provider role")
            try:
                ordered_targets = tuple(sorted(targets, key=CandidateTarget.sort_key))
                targets_valid = bool(targets) and tuple(targets) == ordered_targets and \
                    len(ordered_targets) == len(set(ordered_targets))
                choices_valid = len(set(closure_ids)) <= 1
                derived_mask = derive_family_mask(targets, dependency_masks, compatibility)
                actual_role = _choose_role(modes, roles) if (
                    family_mask != 0 and targets_valid and choices_valid and
                    derived_mask == family_mask) else None
            except (ProviderPlanError, catalog.CatalogError):
                actual_role = None
            if actual_role != expected_role:
                _error("provider case result mismatch")
    except (strict_json.StrictJsonError, catalog.CatalogError) as exc:
        raise ProviderPlanError(str(exc)) from exc
    return {
        "catalog_snapshot_id": declared_snapshot,
        "provider_candidate_ids": tuple(sorted(provider_ids)),
        "plan_hash": declared_plan,
        "plan_chain_id": declared_chain,
    }
