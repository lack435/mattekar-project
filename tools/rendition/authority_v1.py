"""Canonical ADR 0028 v1 Base authority policy (`MattekarBaseAuthorityPolicyV1`).

A Base-only sidecar (`rendition_authority.json`) that selects, per semantic
target, which provider (Base, Local, or editor-only Development) is authoritative.
See docs/rendition-authority-v1.md for the frozen wire contract. The policy is also
a Base loose payload-artifact entry, so a changed policy changes the Base
`PackContentId` through the frozen `PayloadArtifactTableHash` chain.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from enum import IntEnum

from tools.rendition import catalog_v1 as catalog
from tools.rendition import strict_json


SCHEMA = "mattekar.rendition-authority.v1"
SIDECAR_NAME = "rendition_authority.json"
CHECKSUM_DOMAIN = "MattekarBaseAuthorityPolicyV1"
MAX_SCOPE_DEFAULTS = 4096
MAX_EXACT_OVERRIDES = 65_536

_AC_NAMESPACES = frozenset({
    catalog.Namespace.AC_PORTAL, catalog.Namespace.AC_CELL, catalog.Namespace.AC_HIGHRES,
    catalog.Namespace.AC_LANGUAGE, catalog.Namespace.AC_COMPOSITE,
})

_FIELDS = {
    "schema", "content_contract_revision", "scope_defaults", "exact_overrides",
    "policy_checksum",
}
_SCOPE_FIELDS = {"namespace", "kind", "family", "rendition", "mode"}
_EXACT_FIELDS = {"target_key", "family", "rendition", "mode"}


class AuthorityError(ValueError):
    """A Base authority policy is malformed or self-inconsistent."""


class AuthorityMode(IntEnum):
    BASE_ONLY = 0
    LOCAL_ONLY = 1
    PREFER_BASE_ALLOW_LOCAL = 2
    PREFER_LOCAL_ALLOW_BASE = 3
    DEVELOPMENT_ONLY = 4
    PREFER_DEVELOPMENT_ALLOW_BASE = 5
    PREFER_DEVELOPMENT_ALLOW_LOCAL = 6


EDITOR_ONLY_MODES = frozenset({
    AuthorityMode.DEVELOPMENT_ONLY, AuthorityMode.PREFER_DEVELOPMENT_ALLOW_BASE,
    AuthorityMode.PREFER_DEVELOPMENT_ALLOW_LOCAL,
})


def _error(message):
    raise AuthorityError(message)


@dataclass(frozen=True)
class ScopeDefault:
    namespace: catalog.Namespace
    family: catalog.PresentationFamily
    rendition: catalog.Rendition
    mode: AuthorityMode
    kind: catalog.AssetKind | None = None

    def _sort_key(self):
        return (int(self.namespace), 0 if self.kind is None else 1,
                0 if self.kind is None else int(self.kind), int(self.family),
                int(self.rendition), int(self.mode))

    def _row_bytes(self):
        has_kind = 0 if self.kind is None else 1
        kind = 0 if self.kind is None else int(self.kind)
        return bytes((int(self.namespace), has_kind, kind, int(self.family),
                      int(self.rendition), int(self.mode)))

    def _reject_coexistence(self):
        # ADR 2:199-201 reserved higher-rendition and Base/Dev-replacement of ac.* targets
        # for exact overrides only. ADR 0027 section 13: a KIND-qualified higher-rendition
        # ac.* scope default is equally specific (it names namespace+kind+family+rendition,
        # not a blanket ac.* wildcard) and scales to whole-family icon slices -- thousands of
        # per-target overrides otherwise exceed the policy byte bound. A blanket (kind-less)
        # higher-rendition ac.* scope remains forbidden.
        if (self.namespace in _AC_NAMESPACES and self.rendition != catalog.Rendition.CLASSIC
                and self.kind is None):
            _error("a higher-rendition ac.* scope default must be kind-qualified or an exact override")
        if (self.namespace in _AC_NAMESPACES and self.rendition == catalog.Rendition.CLASSIC
                and self.mode != AuthorityMode.LOCAL_ONLY):
            _error("a Base/Development replacement of an ac.* Classic target must be an exact override")

    def to_json(self):
        return {
            "namespace": int(self.namespace),
            "kind": None if self.kind is None else int(self.kind),
            "family": int(self.family),
            "rendition": int(self.rendition),
            "mode": int(self.mode),
        }


@dataclass(frozen=True)
class ExactOverride:
    target_key: catalog.AssetKey
    family: catalog.PresentationFamily
    rendition: catalog.Rendition
    mode: AuthorityMode

    def _key_bytes(self):
        return self.target_key.canonical_bytes()

    def _sort_key(self):
        return (self._key_bytes(), int(self.family), int(self.rendition), int(self.mode))

    def _identity(self):
        return (self._key_bytes(), int(self.family), int(self.rendition))

    def _row_bytes(self):
        key = self._key_bytes()
        return (struct.pack("<I", len(key)) + key +
                bytes((int(self.family), int(self.rendition), int(self.mode))))

    def to_json(self):
        return {
            "target_key": strict_json.key_to_json(self.target_key),
            "family": int(self.family),
            "rendition": int(self.rendition),
            "mode": int(self.mode),
        }


def _baseline_mode(namespace, rendition):
    if rendition == catalog.Rendition.CLASSIC and namespace in _AC_NAMESPACES:
        return AuthorityMode.LOCAL_ONLY
    if namespace == catalog.Namespace.MATTEKAR:
        return AuthorityMode.BASE_ONLY
    return None


def policy_checksum(revision, scope_defaults, exact_overrides):
    ordered_scope = sorted(scope_defaults, key=ScopeDefault._sort_key)
    ordered_exact = sorted(exact_overrides, key=ExactOverride._sort_key)
    fields = [
        SCHEMA.encode("ascii"),
        struct.pack("<I", revision),
        struct.pack("<I", len(ordered_scope)),
    ]
    fields.extend(row._row_bytes() for row in ordered_scope)
    fields.append(struct.pack("<I", len(ordered_exact)))
    fields.extend(row._row_bytes() for row in ordered_exact)
    return catalog.canonical_hash(CHECKSUM_DOMAIN, fields)


@dataclass(frozen=True)
class BaseAuthorityPolicy:
    value: dict[str, object]
    scope_defaults: tuple[ScopeDefault, ...]
    exact_overrides: tuple[ExactOverride, ...]

    @staticmethod
    def create(*, content_contract_revision, scope_defaults=(), exact_overrides=(),
               for_shipping=False):
        revision = strict_json.uint(content_contract_revision, "content contract revision")
        scope = tuple(scope_defaults)
        exact = tuple(exact_overrides)
        _validate(revision, scope, exact, for_shipping)
        value = {
            "schema": SCHEMA,
            "content_contract_revision": revision,
            "scope_defaults": [row.to_json() for row in sorted(scope, key=ScopeDefault._sort_key)],
            "exact_overrides": [row.to_json() for row in sorted(exact, key=ExactOverride._sort_key)],
            "policy_checksum": policy_checksum(revision, scope, exact).hex(),
        }
        return BaseAuthorityPolicy(value, scope, exact)

    def canonical_json(self):
        return strict_json.canonical_bytes(self.value, label="authority policy")

    def publish(self, path):
        strict_json.publish(path, self.value, label="authority policy")

    def resolve(self, key, family, rendition):
        """Return the authoritative AuthorityMode for a target, or None for deny."""
        family = catalog.PresentationFamily(family)
        rendition = catalog.Rendition(rendition)
        key_bytes = key.canonical_bytes()
        for override in self.exact_overrides:
            if (override._key_bytes() == key_bytes and override.family == family and
                    override.rendition == rendition):
                return override.mode
        for default in self.scope_defaults:
            if (default.namespace == key.namespace and default.family == family and
                    default.rendition == rendition and
                    (default.kind is None or default.kind == key.kind)):
                return default.mode
        return _baseline_mode(key.namespace, rendition)


def _validate(revision, scope, exact, for_shipping):
    if len(scope) > MAX_SCOPE_DEFAULTS:
        _error("scope-default count exceeds v1 bound")
    if len(exact) > MAX_EXACT_OVERRIDES:
        _error("exact-override count exceeds v1 bound")
    groups: dict[tuple[int, int, int], list[ScopeDefault]] = {}
    for default in scope:
        _require_enums(default.namespace, default.family, default.rendition, default.mode)
        if default.kind is not None and not isinstance(default.kind, catalog.AssetKind):
            _error("scope default has an unknown kind")
        default._reject_coexistence()
        if for_shipping and default.mode in EDITOR_ONLY_MODES:
            _error("editor-only mode is not allowed in a shipping policy")
        groups.setdefault(
            (int(default.namespace), int(default.family), int(default.rendition)), []
        ).append(default)
    for rows in groups.values():
        kinds = [row.kind for row in rows]
        if None in kinds and len(rows) > 1:
            _error("scope defaults overlap: a null-kind default cannot coexist with another")
        concrete = [int(kind) for kind in kinds if kind is not None]
        if len(concrete) != len(set(concrete)):
            _error("scope defaults overlap: duplicate namespace/kind/family/rendition")
    identities: set[tuple[bytes, int, int]] = set()
    for override in exact:
        _require_enums(override.target_key.namespace, override.family,
                       override.rendition, override.mode)
        override.target_key.canonical_bytes()
        if for_shipping and override.mode in EDITOR_ONLY_MODES:
            _error("editor-only mode is not allowed in a shipping policy")
        identity = override._identity()
        if identity in identities:
            _error("duplicate exact override target/family/rendition")
        identities.add(identity)


def _require_enums(namespace, family, rendition, mode):
    if (not isinstance(namespace, catalog.Namespace) or
            not isinstance(family, catalog.PresentationFamily) or
            not isinstance(rendition, catalog.Rendition) or
            not isinstance(mode, AuthorityMode)):
        _error("authority row contains an unknown enum")


def _scope_from_json(value):
    strict_json.require_members(value, _SCOPE_FIELDS, "authority scope default")
    kind_raw = value["kind"]
    if kind_raw is None:
        kind = None
    else:
        kind = strict_json.enum_value(kind_raw, catalog.AssetKind, "scope default kind")
    return ScopeDefault(
        namespace=strict_json.enum_value(value["namespace"], catalog.Namespace, "scope default namespace"),
        family=strict_json.enum_value(value["family"], catalog.PresentationFamily, "scope default family"),
        rendition=strict_json.enum_value(value["rendition"], catalog.Rendition, "scope default rendition"),
        mode=strict_json.enum_value(value["mode"], AuthorityMode, "scope default mode"),
        kind=kind,
    )


def _exact_from_json(value):
    strict_json.require_members(value, _EXACT_FIELDS, "authority exact override")
    return ExactOverride(
        target_key=strict_json.key_from_json(value["target_key"], "exact override target key"),
        family=strict_json.enum_value(value["family"], catalog.PresentationFamily, "exact override family"),
        rendition=strict_json.enum_value(value["rendition"], catalog.Rendition, "exact override rendition"),
        mode=strict_json.enum_value(value["mode"], AuthorityMode, "exact override mode"),
    )


def parse(data, *, for_shipping=False):
    try:
        value = strict_json.loads(data)
    except strict_json.StrictJsonError as exc:
        raise AuthorityError(str(exc)) from exc
    try:
        strict_json.require_members(value, _FIELDS, "authority policy")
        if value["schema"] != SCHEMA:
            _error("authority policy schema is unsupported")
        revision = strict_json.uint(value["content_contract_revision"], "content contract revision")
        if not isinstance(value["scope_defaults"], list) or not isinstance(value["exact_overrides"], list):
            _error("authority policy scope/override members are not arrays")
        scope = tuple(_scope_from_json(row) for row in value["scope_defaults"])
        exact = tuple(_exact_from_json(row) for row in value["exact_overrides"])
        declared = strict_json.hex32(value["policy_checksum"], "policy checksum")
    except strict_json.StrictJsonError as exc:
        raise AuthorityError(str(exc)) from exc
    if list(scope) != sorted(scope, key=ScopeDefault._sort_key):
        _error("scope defaults are not in canonical order")
    if list(exact) != sorted(exact, key=ExactOverride._sort_key):
        _error("exact overrides are not in canonical order")
    _validate(revision, scope, exact, for_shipping)
    if policy_checksum(revision, scope, exact) != declared:
        _error("authority policy checksum mismatch")
    return BaseAuthorityPolicy(value, scope, exact)
