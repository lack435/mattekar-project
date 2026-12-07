"""Canonical asset keys, catalog specifications, and shared MTRD format values."""

from __future__ import annotations

import functools
import hashlib
import re
import struct
from dataclasses import dataclass
from enum import IntEnum
from typing import Iterable, Mapping


KEY_SCHEMA_VERSION = 1
CATALOG_SCHEMA_VERSION = 1
CATALOG_MAGIC = b"MTRD"

MAX_KEY_BYTES = 4096
MAX_KEY_DEPTH = 4
MAX_PROJECT_SLUG_BYTES = 64
MAX_LOCALE_BYTES = 35
MAX_QUALIFIERS = 16
MAX_CATALOG_BYTES = 512 * 1024 * 1024
MAX_STRING_BYTES = 4096
MAX_STRING_TABLE_BYTES = 256 * 1024 * 1024
MAX_DEPENDENCY_DEPTH = 64

MTRD_HEADER = struct.Struct("<4sHHQIIQQ24s")
MTRD_SECTION = struct.Struct("<HHIQQII")
MTRD_HEADER_BYTES = 64
MTRD_SECTION_COUNT = 10
MTRD_DIRECTORY_BYTES = MTRD_SECTION_COUNT * MTRD_SECTION.size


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


SECTION_STRIDES = {
    SectionKind.STRINGS: 0,
    SectionKind.KEYS: 0,
    SectionKind.RECORDS: 144,
    SectionKind.PATH_REFS: 4,
    SectionKind.BUNDLES: 72,
    SectionKind.MEMBERS: 8,
    SectionKind.DEPENDENCIES: 12,
    SectionKind.COMPATIBILITY: 48,
    SectionKind.COVERAGE: 12,
    SectionKind.COMPOSITE_PREIMAGES: 0,
}

SECTION_LIMITS = {
    SectionKind.STRINGS: 1_048_576,
    SectionKind.KEYS: 524_288,
    SectionKind.RECORDS: 524_288,
    SectionKind.PATH_REFS: 1_048_576,
    SectionKind.BUNDLES: 262_144,
    SectionKind.MEMBERS: 1_048_576,
    SectionKind.DEPENDENCIES: 1_048_576,
    SectionKind.COMPATIBILITY: 262_144,
    SectionKind.COVERAGE: 524_288,
    SectionKind.COMPOSITE_PREIMAGES: 262_144,
}

_PROJECT_SLUG = re.compile(r"[a-z0-9][a-z0-9.-]{0,63}\Z")
_HASH_DOMAIN = re.compile(r"[A-Za-z][A-Za-z0-9]{0,126}\Z")
_LOCALE = re.compile(
    r"[a-z]{2,3}(?:-[A-Z][a-z]{3})?(?:-(?:[A-Z]{2}|[0-9]{3}))?"
    r"(?:-[a-z0-9]{5,8}|-[0-9][a-z0-9]{3})*\Z"
)


class CatalogError(ValueError):
    """The candidate value cannot enter a v1 catalog."""


class Namespace(IntEnum):
    AC_PORTAL = 0
    AC_CELL = 1
    AC_HIGHRES = 2
    AC_LANGUAGE = 3
    AC_COMPOSITE = 4
    MATTEKAR = 5


class AssetKind(IntEnum):
    SETUP = 0
    GFX_OBJ = 1
    SURFACE = 2
    TEXTURE = 3
    ANIMATION = 4
    MOTION_BINDING = 5
    WAVE = 6
    ICON = 7
    EFFECT = 8
    TERRAIN_TYPE = 9
    ENVIRONMENT_PROFILE = 10
    WATER_BODY_CLASS = 11
    UI_ART = 12


class IdentityKind(IntEnum):
    DID32 = 0
    PROJECT_SLUG = 1
    COMPOSITE_DIGEST = 2


class QualifierTag(IntEnum):
    PLACEMENT_VARIANT = 0
    MATERIAL_SLOT = 1
    ANIMATION_STATE = 2
    LOCALE = 3
    EQUIPMENT_ROLE = 4
    EFFECT_HOOK = 5
    USAGE_ROLE = 6


class QualifierValueKind(IntEnum):
    UINT32 = 0
    KEY = 1
    ASCII_SLUG = 2


class Rendition(IntEnum):
    CLASSIC = 0
    RESTORED = 1
    REMASTERED = 2


class PresentationFamily(IntEnum):
    WORLD_ART = 0
    CHARACTERS = 1
    ANIMATION = 2
    EFFECTS = 3
    INTERFACE_ART = 4
    AUDIO_SOURCES = 5
    ENVIRONMENT = 6
    WATER = 7


class PackRole(IntEnum):
    BASE = 0
    LOCAL = 1
    DEVELOPMENT = 2


class CoverageDisposition(IntEnum):
    ELIGIBLE = 0
    PRODUCED = 1
    EXCLUDED = 2
    FAILED = 3


class ProvenanceKind(IntEnum):
    DIRECT_DAT = 0
    DERIVED_DAT = 1
    PROJECT_AUTHORED = 2
    CLEAN_ROOM = 3


class ProvidesRelation(IntEnum):
    NONE = 0
    EQUIVALENT_PAYLOAD = 1
    BUNDLE_PART = 2


class BundleMemberKind(IntEnum):
    REQUIRED = 0
    OPTIONAL = 1


class FallbackDisposition(IntEnum):
    TERMINAL_MISSING = 0
    FALL_TO_LOWER = 1


_NAMESPACE_NAMES = {
    Namespace.AC_PORTAL: "ac.portal",
    Namespace.AC_CELL: "ac.cell",
    Namespace.AC_HIGHRES: "ac.highres",
    Namespace.AC_LANGUAGE: "ac.language",
    Namespace.AC_COMPOSITE: "ac.composite",
    Namespace.MATTEKAR: "mattekar",
}

_KIND_NAMES = {
    AssetKind.SETUP: "setup",
    AssetKind.GFX_OBJ: "gfx-obj",
    AssetKind.SURFACE: "surface",
    AssetKind.TEXTURE: "texture",
    AssetKind.ANIMATION: "animation",
    AssetKind.MOTION_BINDING: "motion-binding",
    AssetKind.WAVE: "wave",
    AssetKind.ICON: "icon",
    AssetKind.EFFECT: "effect",
    AssetKind.TERRAIN_TYPE: "terrain-type",
    AssetKind.ENVIRONMENT_PROFILE: "environment-profile",
    AssetKind.WATER_BODY_CLASS: "water-body-class",
    AssetKind.UI_ART: "ui-art",
}

_QUALIFIER_NAMES = {
    QualifierTag.PLACEMENT_VARIANT: "placement",
    QualifierTag.MATERIAL_SLOT: "material-slot",
    QualifierTag.ANIMATION_STATE: "state",
    QualifierTag.LOCALE: "locale",
    QualifierTag.EQUIPMENT_ROLE: "equipment-role",
    QualifierTag.EFFECT_HOOK: "effect-hook",
    QualifierTag.USAGE_ROLE: "usage-role",
}

_QUALIFIER_TYPES = {
    QualifierTag.PLACEMENT_VARIANT: QualifierValueKind.UINT32,
    QualifierTag.MATERIAL_SLOT: QualifierValueKind.ASCII_SLUG,
    QualifierTag.ANIMATION_STATE: QualifierValueKind.UINT32,
    QualifierTag.LOCALE: QualifierValueKind.ASCII_SLUG,
    QualifierTag.EQUIPMENT_ROLE: QualifierValueKind.ASCII_SLUG,
    QualifierTag.EFFECT_HOOK: QualifierValueKind.UINT32,
    QualifierTag.USAGE_ROLE: QualifierValueKind.ASCII_SLUG,
}

RECORD_STRUCT = struct.Struct("<32sIIBBBBIIHBBIIII32s32sII")
PATH_REF_STRUCT = struct.Struct("<I")
BUNDLE_STRUCT = struct.Struct("<32sIBBBBIIIIIIII")
MEMBER_STRUCT = struct.Struct("<IBBH")
DEPENDENCY_STRUCT = struct.Struct("<IBBHI")
COMPATIBILITY_STRUCT = struct.Struct("<32s8B8B")
COVERAGE_STRUCT = struct.Struct("<IBBBBI")

assert RECORD_STRUCT.size == SECTION_STRIDES[SectionKind.RECORDS]
assert PATH_REF_STRUCT.size == SECTION_STRIDES[SectionKind.PATH_REFS]
assert BUNDLE_STRUCT.size == SECTION_STRIDES[SectionKind.BUNDLES]
assert MEMBER_STRUCT.size == SECTION_STRIDES[SectionKind.MEMBERS]
assert DEPENDENCY_STRUCT.size == SECTION_STRIDES[SectionKind.DEPENDENCIES]
assert COMPATIBILITY_STRUCT.size == SECTION_STRIDES[SectionKind.COMPATIBILITY]
assert COVERAGE_STRUCT.size == SECTION_STRIDES[SectionKind.COVERAGE]


def _bounded_ascii(value: str, label: str, maximum: int, pattern: re.Pattern[str]) -> bytes:
    try:
        encoded = value.encode("ascii")
    except UnicodeEncodeError as exc:
        raise CatalogError(f"{label} must be ASCII") from exc
    if len(encoded) > maximum or pattern.fullmatch(value) is None:
        raise CatalogError(f"invalid {label}: {value!r}")
    return encoded


def _u16_bytes(value: bytes, label: str) -> bytes:
    if len(value) > 0xFFFF:
        raise CatalogError(f"{label} exceeds uint16 length")
    return struct.pack("<H", len(value)) + value


@dataclass(frozen=True)
class AssetIdentity:
    kind: IdentityKind
    value: int | str | bytes

    @staticmethod
    def did32(value: int) -> "AssetIdentity":
        return AssetIdentity(IdentityKind.DID32, value)

    @staticmethod
    def project_slug(value: str) -> "AssetIdentity":
        return AssetIdentity(IdentityKind.PROJECT_SLUG, value)

    @staticmethod
    def composite_digest(value: bytes) -> "AssetIdentity":
        return AssetIdentity(IdentityKind.COMPOSITE_DIGEST, value)


@dataclass(frozen=True)
class AssetQualifier:
    tag: QualifierTag
    value: int | str | "AssetKey"


@dataclass(frozen=True)
class AssetKey:
    namespace: Namespace
    kind: AssetKind
    identity: AssetIdentity
    qualifiers: tuple[AssetQualifier, ...] = ()
    language_locale: str | None = None

    def canonical_bytes(self, *, _depth: int = 0) -> bytes:
        # A catalog build serializes the same keys again for every record that names them (a
        # million calls in one build), and a frozen key's bytes never change, so a top-level
        # result is kept on the key. Only depth 0 is kept: the nesting limit makes the same key
        # valid at one depth and not another, so a nested call always recomputes. A key built
        # with a mutable qualifiers list is never cached, and a failure is never cached.
        if _depth == 0:
            cached = self.__dict__.get("_canonical")
            if cached is not None:
                return cached
        value = self._canonical_bytes(_depth)
        if _depth == 0 and self.cacheable():
            object.__setattr__(self, "_canonical", value)
        return value

    def cacheable(self) -> bool:
        """Whether nothing this key holds can change after construction: its qualifiers are a
        tuple, and so are those of any key nested in them. Identity values are int, str or
        bytes, all immutable, or canonical_bytes rejects them."""
        return type(self.qualifiers) is tuple and all(
            not isinstance(qualifier.value, AssetKey) or qualifier.value.cacheable()
            for qualifier in self.qualifiers)

    def _canonical_bytes(self, _depth: int) -> bytes:
        if (not isinstance(self.namespace, Namespace) or
                not isinstance(self.kind, AssetKind) or
                not isinstance(self.identity.kind, IdentityKind)):
            raise CatalogError("asset key contains an unknown enum")
        if _depth >= MAX_KEY_DEPTH:
            raise CatalogError("asset-key nesting exceeds v1 depth")
        if len(self.qualifiers) > MAX_QUALIFIERS:
            raise CatalogError("asset key has too many qualifiers")
        if self.namespace == Namespace.AC_LANGUAGE:
            if self.language_locale is None:
                raise CatalogError("language namespace requires a locale")
            locale = _bounded_ascii(
                self.language_locale, "language locale", MAX_LOCALE_BYTES, _LOCALE
            )
        elif self.language_locale is not None:
            raise CatalogError("only the language namespace carries a locale")
        else:
            locale = b""

        if self.namespace == Namespace.AC_COMPOSITE:
            if self.identity.kind != IdentityKind.COMPOSITE_DIGEST:
                raise CatalogError("ac.composite requires CompositeDigest identity")
        elif self.identity.kind == IdentityKind.COMPOSITE_DIGEST:
            raise CatalogError("CompositeDigest identity requires ac.composite namespace")
        if self.namespace == Namespace.MATTEKAR:
            if self.identity.kind != IdentityKind.PROJECT_SLUG:
                raise CatalogError("mattekar namespace requires ProjectSlug identity")
        elif self.identity.kind == IdentityKind.PROJECT_SLUG:
            raise CatalogError("ProjectSlug identity requires mattekar namespace")

        ordered = sorted(self.qualifiers, key=lambda item: int(item.tag))
        if list(self.qualifiers) != ordered:
            raise CatalogError("qualifiers are not in canonical tag order")
        if len({item.tag for item in ordered}) != len(ordered):
            raise CatalogError("duplicate qualifier tag")

        out = bytearray(struct.pack(
            "<HBBBBH", KEY_SCHEMA_VERSION, int(self.namespace), int(self.kind),
            int(self.identity.kind), 0, len(ordered)
        ))
        out += _u16_bytes(locale, "language locale")
        if self.identity.kind == IdentityKind.DID32:
            if not isinstance(self.identity.value, int) or not 0 <= self.identity.value <= 0xFFFFFFFF:
                raise CatalogError("Did32 identity is outside uint32")
            out += struct.pack("<I", self.identity.value)
        elif self.identity.kind == IdentityKind.PROJECT_SLUG:
            if not isinstance(self.identity.value, str):
                raise CatalogError("ProjectSlug identity must be text")
            out += _u16_bytes(_bounded_ascii(
                self.identity.value, "project slug", MAX_PROJECT_SLUG_BYTES, _PROJECT_SLUG
            ), "project slug")
        elif self.identity.kind == IdentityKind.COMPOSITE_DIGEST:
            if not isinstance(self.identity.value, bytes) or len(self.identity.value) != 32:
                raise CatalogError("CompositeDigest identity must be 32 bytes")
            out += self.identity.value
        else:
            raise CatalogError("unknown identity kind")

        for qualifier in ordered:
            if not isinstance(qualifier.tag, QualifierTag):
                raise CatalogError("unknown qualifier tag")
            expected = _QUALIFIER_TYPES.get(qualifier.tag)
            if expected is None:
                raise CatalogError("unknown qualifier tag")
            out += struct.pack("<HBB", int(qualifier.tag), int(expected), 0)
            if expected == QualifierValueKind.UINT32:
                if not isinstance(qualifier.value, int) or not 0 <= qualifier.value <= 0xFFFFFFFF:
                    raise CatalogError("uint32 qualifier is outside range")
                out += struct.pack("<I", qualifier.value)
            elif expected == QualifierValueKind.ASCII_SLUG:
                if not isinstance(qualifier.value, str):
                    raise CatalogError("slug qualifier must be text")
                limit = MAX_LOCALE_BYTES if qualifier.tag == QualifierTag.LOCALE else MAX_PROJECT_SLUG_BYTES
                pattern = _LOCALE if qualifier.tag == QualifierTag.LOCALE else _PROJECT_SLUG
                out += _u16_bytes(_bounded_ascii(
                    qualifier.value, "qualifier slug", limit, pattern
                ), "qualifier slug")
            elif expected == QualifierValueKind.KEY:
                if not isinstance(qualifier.value, AssetKey):
                    raise CatalogError("key qualifier must contain an AssetKey")
                out += struct.pack("<I", len(qualifier.value.canonical_bytes(_depth=_depth + 1)))
                out += qualifier.value.canonical_bytes(_depth=_depth + 1)
        if len(out) > MAX_KEY_BYTES:
            raise CatalogError("canonical asset key exceeds v1 byte bound")
        return bytes(out)

    def diagnostic(self) -> str:
        namespace = _NAMESPACE_NAMES[self.namespace]
        if self.namespace == Namespace.AC_LANGUAGE:
            namespace += "." + str(self.language_locale)
        if self.identity.kind == IdentityKind.DID32:
            identity = f"0x{int(self.identity.value):08X}"
        elif self.identity.kind == IdentityKind.PROJECT_SLUG:
            identity = str(self.identity.value)
        else:
            identity = bytes(self.identity.value).hex()
        parts = [namespace, _KIND_NAMES[self.kind], identity]
        for qualifier in self.qualifiers:
            parts.append(_QUALIFIER_NAMES[qualifier.tag])
            if isinstance(qualifier.value, int):
                parts.append(str(qualifier.value))
            elif isinstance(qualifier.value, AssetKey):
                parts.append(qualifier.value.diagnostic())
            else:
                parts.append(qualifier.value)
        return "/".join(parts)

    @staticmethod
    def from_canonical(data: bytes, *, _depth: int = 0) -> "AssetKey":
        if _depth >= MAX_KEY_DEPTH:
            raise CatalogError("asset-key nesting exceeds v1 depth")
        if len(data) > MAX_KEY_BYTES or len(data) < 10:
            raise CatalogError("canonical asset-key byte length is invalid")
        offset = 0

        def take(size: int) -> bytes:
            nonlocal offset
            end = offset + size
            if size < 0 or end < offset or end > len(data):
                raise CatalogError("truncated canonical asset key")
            result = data[offset:end]
            offset = end
            return result

        schema, namespace_raw, kind_raw, identity_raw, reserved, qualifier_count = struct.unpack(
            "<HBBBBH", take(8)
        )
        if schema != KEY_SCHEMA_VERSION or reserved != 0:
            raise CatalogError("unsupported or noncanonical asset-key prefix")
        if qualifier_count > MAX_QUALIFIERS:
            raise CatalogError("asset key has too many qualifiers")
        try:
            namespace = Namespace(namespace_raw)
            kind = AssetKind(kind_raw)
            identity_kind = IdentityKind(identity_raw)
        except ValueError as exc:
            raise CatalogError("unknown asset-key enum") from exc
        locale_bytes = take(struct.unpack("<H", take(2))[0])
        try:
            locale = locale_bytes.decode("ascii")
        except UnicodeDecodeError as exc:
            raise CatalogError("language locale must be ASCII") from exc
        language_locale = locale if locale else None
        if identity_kind == IdentityKind.DID32:
            identity = AssetIdentity.did32(struct.unpack("<I", take(4))[0])
        elif identity_kind == IdentityKind.PROJECT_SLUG:
            slug_bytes = take(struct.unpack("<H", take(2))[0])
            try:
                identity = AssetIdentity.project_slug(slug_bytes.decode("ascii"))
            except UnicodeDecodeError as exc:
                raise CatalogError("project slug must be ASCII") from exc
        else:
            identity = AssetIdentity.composite_digest(take(32))
        qualifiers: list[AssetQualifier] = []
        for _ in range(qualifier_count):
            tag_raw, value_kind_raw, qualifier_reserved = struct.unpack("<HBB", take(4))
            try:
                tag = QualifierTag(tag_raw)
                value_kind = QualifierValueKind(value_kind_raw)
            except ValueError as exc:
                raise CatalogError("unknown qualifier enum") from exc
            if qualifier_reserved != 0 or _QUALIFIER_TYPES.get(tag) != value_kind:
                raise CatalogError("qualifier type or reserved byte is invalid")
            if value_kind == QualifierValueKind.UINT32:
                value: int | str | AssetKey = struct.unpack("<I", take(4))[0]
            elif value_kind == QualifierValueKind.ASCII_SLUG:
                value_bytes = take(struct.unpack("<H", take(2))[0])
                try:
                    value = value_bytes.decode("ascii")
                except UnicodeDecodeError as exc:
                    raise CatalogError("qualifier slug must be ASCII") from exc
            else:
                nested = take(struct.unpack("<I", take(4))[0])
                value = AssetKey.from_canonical(nested, _depth=_depth + 1)
            qualifiers.append(AssetQualifier(tag, value))
        if offset != len(data):
            raise CatalogError("asset key has trailing bytes")
        result = AssetKey(namespace, kind, identity, tuple(qualifiers), language_locale)
        if result.canonical_bytes(_depth=_depth) != data:
            raise CatalogError("asset key is not canonical")
        return result


def composite_preimage(
    recipe_id: str,
    recipe_revision: int,
    components: Iterable[AssetKey],
    parameters: Iterable[tuple[str, str]],
) -> bytes:
    recipe = _bounded_ascii(recipe_id, "composite recipe", MAX_PROJECT_SLUG_BYTES, _PROJECT_SLUG)
    if not 0 <= recipe_revision <= 0xFFFFFFFF:
        raise CatalogError("composite recipe revision is outside uint32")
    component_bytes = [key.canonical_bytes() for key in components]
    parameter_rows = sorted(parameters)
    if len({name for name, _ in parameter_rows}) != len(parameter_rows):
        raise CatalogError("duplicate composite parameter")
    out = bytearray(b"MattekarCompositeKeyV1\0")
    out += _u16_bytes(recipe, "composite recipe")
    out += struct.pack("<II", recipe_revision, len(component_bytes))
    for value in component_bytes:
        out += struct.pack("<I", len(value)) + value
    out += struct.pack("<I", len(parameter_rows))
    for name, value in parameter_rows:
        name_bytes = _bounded_ascii(name, "parameter name", MAX_PROJECT_SLUG_BYTES, _PROJECT_SLUG)
        value_bytes = _bounded_ascii(value, "parameter value", MAX_PROJECT_SLUG_BYTES, _PROJECT_SLUG)
        out += _u16_bytes(name_bytes, "parameter name")
        out += _u16_bytes(value_bytes, "parameter value")
    return bytes(out)


def composite_key(
    kind: AssetKind,
    recipe_id: str,
    recipe_revision: int,
    components: Iterable[AssetKey],
    parameters: Iterable[tuple[str, str]] = (),
) -> tuple[AssetKey, bytes]:
    preimage = composite_preimage(recipe_id, recipe_revision, components, parameters)
    digest = hashlib.sha256(preimage).digest()
    return AssetKey(
        Namespace.AC_COMPOSITE,
        kind,
        AssetIdentity.composite_digest(digest),
    ), preimage


@functools.lru_cache(maxsize=None)
def _hash_domain_bytes(domain: str) -> bytes:
    """A hash domain's validated bytes. The few domains are fixed strings, and a catalog build
    hashes hundreds of thousands of times; a rejected domain raises and is not cached."""
    return _bounded_ascii(domain, "hash domain", 127, _HASH_DOMAIN)


def canonical_hash(domain: str, fields: Iterable[bytes]) -> bytes:
    domain_bytes = _hash_domain_bytes(domain)
    digest = hashlib.sha256()
    digest.update(domain_bytes)
    digest.update(b"\0")
    rows = list(fields)
    digest.update(struct.pack("<I", len(rows)))
    for field in rows:
        digest.update(struct.pack("<I", len(field)))
        digest.update(field)
    return digest.digest()


@dataclass(frozen=True)
class CatalogSection:
    kind: SectionKind
    payload: bytes
    count: int


@dataclass(frozen=True)
class ParsedCatalog:
    sections: Mapping[SectionKind, CatalogSection]
    strings: tuple[str, ...]
    keys: tuple[AssetKey, ...]


def _ascii_field(value: str, label: str, maximum: int = MAX_STRING_BYTES) -> bytes:
    try:
        encoded = value.encode("ascii")
    except UnicodeEncodeError as exc:
        raise CatalogError(f"{label} must be ASCII") from exc
    if not encoded or len(encoded) > maximum or b"\0" in encoded:
        raise CatalogError(f"{label} is empty, excessive, or contains NUL")
    return encoded


@dataclass(frozen=True)
class RecordSpec:
    payload_key: AssetKey
    target_key: AssetKey
    family: PresentationFamily
    rendition: Rendition
    expected_class: str
    paths: tuple[str, ...]
    bundle_key: AssetKey
    source_hash: bytes
    authoring_hash: bytes
    recipe_id: str
    recipe_revision: int
    provenance: ProvenanceKind
    license_id: str
    coverage: CoverageDisposition = CoverageDisposition.PRODUCED
    relation: ProvidesRelation = ProvidesRelation.NONE
    coverage_role: int = 0
    provides_contract: str = "none"
    provides_contract_revision: int = 0

    def _immutable(self) -> bool:
        """Whether every field is of an immutable type, so a result computed from them may be
        kept on the record (the annotations allow a list or bytearray to slip in, and a key
        may hold a mutable qualifiers list)."""
        return (type(self.paths) is tuple and type(self.source_hash) is bytes
                and type(self.authoring_hash) is bytes and self.payload_key.cacheable()
                and self.target_key.cacheable() and self.bundle_key.cacheable())

    def validate(self) -> None:
        # A catalog build validates the same record again for every lookup; a frozen record
        # that passed once passes again. Failures are never remembered.
        if self.__dict__.get("_valid"):
            return
        self._validate()
        if self._immutable():
            object.__setattr__(self, "_valid", True)

    def _validate(self) -> None:
        if (not isinstance(self.family, PresentationFamily) or
                not isinstance(self.rendition, Rendition) or
                not isinstance(self.coverage, CoverageDisposition) or
                not isinstance(self.provenance, ProvenanceKind) or
                not isinstance(self.relation, ProvidesRelation)):
            raise CatalogError("asset record contains an unknown enum")
        self.payload_key.canonical_bytes()
        self.target_key.canonical_bytes()
        self.bundle_key.canonical_bytes()
        if not self.paths:
            raise CatalogError("asset record requires at least one path")
        if tuple(sorted(set(self.paths))) != self.paths:
            raise CatalogError("asset-record paths must be unique and sorted")
        for path in self.paths:
            raw = _ascii_field(path, "soft object path")
            if not (raw.startswith(b"/Game/") or raw.startswith(b"/AcBridge/")):
                raise CatalogError("soft object path is outside approved roots")
        _ascii_field(self.expected_class, "expected class")
        _ascii_field(self.recipe_id, "recipe id")
        _ascii_field(self.license_id, "license id")
        _ascii_field(self.provides_contract, "provides contract")
        if len(self.source_hash) != 32 or len(self.authoring_hash) != 32:
            raise CatalogError("record hashes must be 32 bytes")
        if not 0 <= self.recipe_revision <= 0xFFFFFFFF:
            raise CatalogError("recipe revision is outside uint32")
        if not 0 <= self.provides_contract_revision <= 0xFFFFFFFF:
            raise CatalogError("provides revision is outside uint32")
        if not 0 <= self.coverage_role <= 0xFF:
            raise CatalogError("coverage role is outside uint8")
        if self.relation == ProvidesRelation.NONE and self.payload_key != self.target_key:
            raise CatalogError("different payload/target keys require a Provides relation")
        if self.relation != ProvidesRelation.NONE and self.payload_key == self.target_key:
            raise CatalogError("Provides relation cannot alias a key to itself")

    def core_id(self) -> bytes:
        cached = self.__dict__.get("_core_id")
        if cached is not None:
            return cached
        value = self._core_id()
        if self._immutable():
            object.__setattr__(self, "_core_id", value)
        return value

    def _core_id(self) -> bytes:
        self.validate()
        fields = [
            self.payload_key.canonical_bytes(),
            self.target_key.canonical_bytes(),
            bytes((int(self.family), int(self.rendition), int(self.coverage),
                   int(self.provenance), int(self.relation), self.coverage_role)),
            _ascii_field(self.expected_class, "expected class"),
            self.bundle_key.canonical_bytes(),
            _ascii_field(self.recipe_id, "recipe id"),
            struct.pack("<I", self.recipe_revision),
            _ascii_field(self.license_id, "license id"),
            self.source_hash,
            self.authoring_hash,
            _ascii_field(self.provides_contract, "provides contract"),
            struct.pack("<I", self.provides_contract_revision),
        ]
        fields.extend(_ascii_field(path, "soft object path") for path in self.paths)
        return canonical_hash("MattekarRecordCoreV1", fields)


@dataclass(frozen=True)
class BundleMemberSpec:
    record_core_id: bytes
    kind: BundleMemberKind = BundleMemberKind.REQUIRED
    coverage_role: int = 0


@dataclass(frozen=True)
class DependencySpec:
    bundle_key: AssetKey
    minimum_rendition: Rendition
    maximum_rendition: Rendition
    label: str

    def validate(self) -> None:
        if (not isinstance(self.minimum_rendition, Rendition) or
                not isinstance(self.maximum_rendition, Rendition)):
            raise CatalogError("dependency contains an unknown rendition")
        self.bundle_key.canonical_bytes()
        _ascii_field(self.label, "dependency label")
        if self.minimum_rendition > self.maximum_rendition:
            raise CatalogError("dependency rendition range is inverted")

    def canonical_bytes(self) -> bytes:
        self.validate()
        key = self.bundle_key.canonical_bytes()
        label = _ascii_field(self.label, "dependency label")
        return (
            struct.pack("<I", len(key)) + key +
            bytes((int(self.minimum_rendition), int(self.maximum_rendition))) +
            struct.pack("<I", len(label)) + label
        )


@dataclass(frozen=True)
class CompatibilitySpec:
    requested: tuple[Rendition, ...]
    effective: tuple[Rendition, ...]

    def validate(self) -> None:
        if len(self.requested) != len(PresentationFamily) or len(self.effective) != len(PresentationFamily):
            raise CatalogError("compatibility tuple must contain all eight families")
        if any(not isinstance(value, Rendition) for value in self.requested + self.effective):
            raise CatalogError("compatibility tuple contains an unknown rendition")
        if any(effective > requested for requested, effective in zip(self.requested, self.effective)):
            raise CatalogError("compatibility tuple promotes a family above its request")

    def canonical_bytes(self) -> bytes:
        self.validate()
        return bytes(int(value) for value in self.requested + self.effective)

    def core_id(self) -> bytes:
        return canonical_hash("MattekarCompatibilityTupleV1", (self.canonical_bytes(),))


@dataclass(frozen=True)
class BundleSpec:
    key: AssetKey
    rendition: Rendition
    family_mask: int
    members: tuple[BundleMemberSpec, ...]
    recipe_id: str
    recipe_revision: int
    coverage: CoverageDisposition = CoverageDisposition.PRODUCED
    fallback: FallbackDisposition = FallbackDisposition.FALL_TO_LOWER
    dependencies: tuple[DependencySpec, ...] = ()
    compatibility: tuple[CompatibilitySpec, ...] = ()

    def validate(self) -> None:
        if (not isinstance(self.rendition, Rendition) or
                not isinstance(self.coverage, CoverageDisposition) or
                not isinstance(self.fallback, FallbackDisposition)):
            raise CatalogError("bundle contains an unknown enum")
        self.key.canonical_bytes()
        _ascii_field(self.recipe_id, "bundle recipe")
        if not self.members:
            raise CatalogError("bundle candidate requires members")
        if not 0 < self.family_mask <= 0xFF:
            raise CatalogError("bundle family mask is invalid")
        if not 0 <= self.recipe_revision <= 0xFFFFFFFF:
            raise CatalogError("bundle recipe revision is outside uint32")
        ids = [member.record_core_id for member in self.members]
        if any(len(value) != 32 for value in ids) or len(set(ids)) != len(ids):
            raise CatalogError("bundle members have invalid or duplicate record ids")
        if tuple(sorted(self.members, key=lambda row: (int(row.kind), row.record_core_id))) != self.members:
            raise CatalogError("bundle members are not canonical")
        if any(not 0 <= member.coverage_role <= 0xFF for member in self.members):
            raise CatalogError("bundle member coverage role is outside uint8")
        for dependency in self.dependencies:
            dependency.validate()
        dependency_bytes = [dependency.canonical_bytes() for dependency in self.dependencies]
        if dependency_bytes != sorted(set(dependency_bytes)):
            raise CatalogError("bundle dependencies are duplicate or noncanonical")
        for compatibility in self.compatibility:
            compatibility.validate()
        compatibility_ids = [row.core_id() for row in self.compatibility]
        if compatibility_ids != sorted(set(compatibility_ids)):
            raise CatalogError("compatibility tuples are duplicate or noncanonical")

    def core_id(self) -> bytes:
        self.validate()
        fields = [
            self.key.canonical_bytes(),
            bytes((int(self.rendition), self.family_mask, int(self.coverage), int(self.fallback))),
            _ascii_field(self.recipe_id, "bundle recipe"),
            struct.pack("<I", self.recipe_revision),
        ]
        fields.extend(
            bytes((int(member.kind), member.coverage_role)) + member.record_core_id
            for member in self.members
        )
        fields.extend(dependency.canonical_bytes() for dependency in self.dependencies)
        fields.extend(
            compatibility.core_id() + compatibility.canonical_bytes()
            for compatibility in self.compatibility
        )
        return canonical_hash("MattekarCandidateCoreV1", fields)


@dataclass(frozen=True)
class CatalogBuildResult:
    data: bytes
    catalog_hash: bytes
    record_count: int
    bundle_count: int
    path_reference_count: int
