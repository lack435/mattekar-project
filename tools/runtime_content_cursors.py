"""Independent validator for the ADR 0033 P3 runtime cursor corpus + manifest.

The cursors slice is the last per-player cook-blocker (see
ADR 0033). Unlike the by-DID brush families it carries 272
pre-scaled cursor variants (17 mappings x 4 platform DPI x 4 accessibility scale) whose
mip0 CPU pixels the runtime feeds to ICursor::CreateCursorFromRGBABuffer (ADR 0023). This
validator enforces the contract the runtime depends on, independently of the datpipe
producer:

  * the archive is a structurally valid runtime-content archive of Texture2D records only;
  * every cursor record is UNCOMPRESSED BGRA8 (pixel format 1) -- a block-compressed
    (BC1/BC3) record could not be read back as raw pixels for a hardware cursor;
  * the corpus is COMPLETE: the exact 17 mappings x 16 DPI/scale cross-product the cooked
    import (ue/Tools/import_assets.py:import_cursors) requires, with dense record ordinals
    0..N-1 all at archive variant 0, and a unique resolved cursor key per variant so the
    Milestone-B subsystem never silently folds or misses a state;
  * runtime-cursors.json binds each variant to a record and agrees with it on
    dimension/hotspot/role/mode/DPI/scale/classification and per-record payload hash; and
  * the semantic bindings are PROVENANCED: their canonical digest is the one folded into
    the archive content id, so a stale manifest (a hotspot/role/mode/DPI/scale edit with
    unchanged pixels) cannot validate against the same archive.
"""
from __future__ import annotations

import argparse
import dataclasses
import hashlib
import json
import re
import struct
from pathlib import Path

from runtime_content_archive import (
    ENTRY,
    ENTRY_BYTES,
    HEADER_BYTES,
    MAGIC,
    ArchiveError,
    validate_archive,
)

# ADR 0023 vocabularies. Roles mirror MattekarCursorSubsystem::ParseRole's known set;
# modes mirror ParseMode. Hidden is a visibility state, not a catalog artwork role, so a
# variant never carries it. The DPI/scale buckets mirror Cursors.LoadAndValidate.
ROLES = frozenset({
    "Arrow", "Action", "Text", "Drag",
    "ResizeHorizontal", "ResizeVertical", "ResizeNWSE", "ResizeNESW",
    "TargetNone", "TargetCompatible", "TargetUnavailable",
})
MODES = frozenset({"Default", "Spell", "Combat", "Busy"})
PLATFORM_DPI = (96, 120, 144, 192)
SCALE_PERCENT = (100, 125, 150, 200)
CLASSIFICATIONS = frozenset({"known", "authored_fallback"})
SCHEMA = "mattekar.datpipe.runtime-cursors.v1"
BGRA8 = 1
# The exact catalog cardinality the cooked path fixes (import_cursors + ADR 0023 P0): 17
# distinct source mappings, each rendered across the full 4x4 DPI/scale product = 272 variants.
EXPECTED_MAPPINGS = 17
DPI_SCALE_BUCKETS = len(PLATFORM_DPI) * len(SCALE_PERCENT)  # 16
EXPECTED_VARIANTS = EXPECTED_MAPPINGS * DPI_SCALE_BUCKETS   # 272
# Must match RuntimeContentArchive.ExportRuntimeCursors / WriteTextureCorpus identity framing.
IDENTITY_LABEL = b"AC-RUNTIME-CURSORS-V1\x00"
# Exactly ten characters, 0x + eight hex digits, matched with fullmatch so a trailing newline
# cannot slip through (mirrors MattekarCursorSubsystem::ParseDid's exact-length check).
_DID_RE = re.compile(r"0x[0-9A-Fa-f]{8}")


class CursorArchiveError(RuntimeError):
    """The runtime cursor corpus or its manifest violates the ADR 0023 runtime contract."""


@dataclasses.dataclass(frozen=True)
class _Record:
    kind: int
    source_id: int
    variant: int
    payload: bytes
    payload_hash: bytes
    pixel_format: int
    width: int
    height: int


@dataclasses.dataclass(frozen=True)
class CursorReport:
    archive: str
    manifest: str
    variant_count: int

    def as_dict(self) -> dict[str, object]:
        return dataclasses.asdict(self)


def _read_records(path: Path) -> tuple[dict[int, _Record], list[_Record], bytes]:
    """Parse the index, each record's payload, and its ACTX header. Returns records keyed by
    ordinal, the records in index (key-sorted) order, and the archive's stored source identity.
    The archive is assumed already structurally validated by validate_archive."""
    with path.open("rb") as file:
        header = file.read(HEADER_BYTES)
        if len(header) != HEADER_BYTES or header[:8] != MAGIC:
            raise CursorArchiveError("archive is not a runtime-content archive")
        source_identity = header[72:104]
        record_count = struct.unpack_from("<Q", header, 64)[0]
        index = file.read(record_count * ENTRY_BYTES)
        by_ordinal: dict[int, _Record] = {}
        ordered: list[_Record] = []
        for number in range(record_count):
            fields = ENTRY.unpack_from(index, number * ENTRY_BYTES)
            kind, _flags, source_id, variant, _codec, offset, stored_bytes = fields[:7]
            payload_hash = fields[10]
            if kind != 1:
                raise CursorArchiveError(
                    f"record {number} is kind {kind}, not a Texture2D cursor record")
            if variant != 0:
                raise CursorArchiveError(
                    f"record {number} (ordinal {source_id}) is at archive variant {variant}, not 0")
            file.seek(offset)
            payload = file.read(stored_bytes)
            if len(payload) < 24 or payload[:4] != b"ACTX":
                raise CursorArchiveError(f"record {number} is not an ACTX payload")
            pixel_format = struct.unpack_from("<I", payload, 12)[0]
            width = struct.unpack_from("<I", payload, 16)[0]
            height = struct.unpack_from("<I", payload, 20)[0]
            if source_id in by_ordinal:
                raise CursorArchiveError(f"archive has duplicate cursor ordinal {source_id}")
            record = _Record(kind, source_id, variant, payload, payload_hash,
                             pixel_format, width, height)
            by_ordinal[source_id] = record
            ordered.append(record)
        return by_ordinal, ordered, source_identity


def _source_did_value(text: object) -> int:
    if text is None:
        return 0
    if not (isinstance(text, str) and _DID_RE.fullmatch(text)):
        raise CursorArchiveError(f"malformed source_did {text!r}")
    return int(text[2:], 16)


def _pack_string(text: str) -> bytes:
    return struct.pack("<H", len(text.encode("ascii"))) + text.encode("ascii")


def _bindings_digest(variants: list[dict[str, object]], fallback_mapping: str) -> bytes:
    """Canonical digest of the ordered bindings plus the fallback mapping, byte-for-byte matching
    RuntimeContentArchive.ComputeCursorBindingsDigest. Bindings are hashed in ascending record order;
    the fallback mapping is appended once at the end (a fallback swap must change provenance)."""
    blob = bytearray()
    for variant in sorted(variants, key=lambda item: item["record"]):
        blob += struct.pack(
            "<IIIIII",
            variant["record"], _source_did_value(variant.get("source_did")),
            variant["platform_dpi"], variant["accessibility_scale_percent"],
            variant["width"], variant["height"],
        )
        blob += struct.pack("<ii", variant["hotspot"][0], variant["hotspot"][1])
        for text in (variant["role"], variant.get("mode") or "",
                     variant["classification"], variant["mapping"]):
            blob += _pack_string(text)
    blob += _pack_string(fallback_mapping)
    return hashlib.sha256(blob).digest()


def validate_runtime_cursors(archive_path: Path, manifest_path: Path) -> CursorReport:
    # 1. The archive must be a structurally valid runtime-content archive of textures only.
    report = validate_archive(archive_path)
    if set(report.kinds) != {"texture2d"}:
        raise CursorArchiveError(
            f"cursor archive holds non-texture kinds: {sorted(report.kinds)}")

    records, ordered, source_identity = _read_records(archive_path)
    for record in records.values():
        if record.pixel_format != BGRA8:
            raise CursorArchiveError(
                f"cursor record {record.source_id} is pixel format {record.pixel_format}, "
                "not uncompressed BGRA8 -- a hardware cursor needs CPU-readable pixels")

    # 2. Load the manifest and check its shape and exact cardinality.
    try:
        manifest = json.loads(manifest_path.read_text(encoding="ascii"))
    except (OSError, ValueError) as exc:
        raise CursorArchiveError(f"cannot read cursor manifest: {exc}") from exc
    if manifest.get("schema") != SCHEMA:
        raise CursorArchiveError(f"cursor manifest schema is {manifest.get('schema')!r}")
    variants = manifest.get("variants")
    if not isinstance(variants, list) or not variants:
        raise CursorArchiveError("cursor manifest has no variants")
    if manifest.get("variant_count") != len(variants):
        raise CursorArchiveError("cursor manifest variant_count disagrees with its variants")
    if len(variants) != len(records):
        raise CursorArchiveError(
            f"manifest lists {len(variants)} variants but the archive has {len(records)} records")
    if len(variants) != EXPECTED_VARIANTS:
        raise CursorArchiveError(
            f"cursor corpus has {len(variants)} variants, not the required {EXPECTED_VARIANTS}")

    fallback = manifest.get("fallback_mapping")
    if not isinstance(fallback, str) or not fallback:
        raise CursorArchiveError("cursor manifest is missing its fallback_mapping")

    # 3. Each variant must bind a distinct in-range ordinal and agree with its record.
    seen: set[int] = set()
    cursor_keys: set[tuple[object, ...]] = set()
    buckets_by_mapping: dict[str, set[tuple[int, int]]] = {}
    for index, variant in enumerate(variants):
        ordinal = variant.get("record")
        if not isinstance(ordinal, int) or ordinal not in records:
            raise CursorArchiveError(
                f"variant {index} names record {ordinal!r}, absent from the archive")
        if ordinal in seen:
            raise CursorArchiveError(f"variant record ordinal {ordinal} is used twice")
        seen.add(ordinal)
        record = records[ordinal]

        mapping = variant.get("mapping")
        if not isinstance(mapping, str) or not mapping:
            raise CursorArchiveError(f"variant {index} has no mapping key")

        role = variant.get("role")
        if role not in ROLES:
            raise CursorArchiveError(f"variant {index} has an invalid role {role!r}")
        mode = variant.get("mode")
        if mode is not None and mode not in MODES:
            raise CursorArchiveError(f"variant {index} has an invalid mode {mode!r}")
        if variant.get("classification") not in CLASSIFICATIONS:
            raise CursorArchiveError(f"variant {index} has an invalid classification")
        dpi = variant.get("platform_dpi")
        scale = variant.get("accessibility_scale_percent")
        if dpi not in PLATFORM_DPI:
            raise CursorArchiveError(f"variant {index} has an invalid platform_dpi {dpi!r}")
        if scale not in SCALE_PERCENT:
            raise CursorArchiveError(f"variant {index} has an invalid accessibility scale {scale!r}")

        source_did = variant.get("source_did")
        if source_did is not None and not (
                isinstance(source_did, str) and _DID_RE.fullmatch(source_did)
                and int(source_did[2:], 16) != 0):
            raise CursorArchiveError(
                f"variant {index} source_did {source_did!r} is not a nonzero 0xXXXXXXXX DID")

        # The subsystem's catalog is keyed by (SourceDid, Role, Mode, Dpi, ScalePercent); a
        # duplicate would make two records resolve to one cursor state (the cooked LoadCatalog
        # rejects it). A source-less lease resolves by (Role, Mode) alone, so key on did-or-0.
        key = (_source_did_value(source_did), role, mode, dpi, scale)
        if key in cursor_keys:
            raise CursorArchiveError(
                f"variant {index} duplicates cursor key {key} of another variant")
        cursor_keys.add(key)
        buckets_by_mapping.setdefault(mapping, set()).add((dpi, scale))

        width = variant.get("width")
        height = variant.get("height")
        if (width, height) != (record.width, record.height):
            raise CursorArchiveError(
                f"variant {index} says {width}x{height}, record {ordinal} is "
                f"{record.width}x{record.height}")
        hotspot = variant.get("hotspot")
        if (not isinstance(hotspot, list) or len(hotspot) != 2 or
                not all(isinstance(value, int) for value in hotspot)):
            raise CursorArchiveError(f"variant {index} has a malformed hotspot")
        if not (0 <= hotspot[0] <= width and 0 <= hotspot[1] <= height):
            raise CursorArchiveError(
                f"variant {index} hotspot {hotspot} is outside its {width}x{height} frame")

        digest = variant.get("actx_sha256")
        if not isinstance(digest, str) or bytes.fromhex(digest) != record.payload_hash:
            raise CursorArchiveError(
                f"variant {index} actx_sha256 does not match record {ordinal}")

    # 4. Dense ordinals 0..N-1, and the exact mapping x DPI/scale cross-product.
    if seen != set(range(len(records))):
        raise CursorArchiveError("cursor record ordinals are not the dense range 0..N-1")
    if len(buckets_by_mapping) != EXPECTED_MAPPINGS:
        raise CursorArchiveError(
            f"cursor corpus has {len(buckets_by_mapping)} mappings, not {EXPECTED_MAPPINGS}")
    full_product = {(dpi, scale) for dpi in PLATFORM_DPI for scale in SCALE_PERCENT}
    for mapping, buckets in buckets_by_mapping.items():
        if buckets != full_product:
            raise CursorArchiveError(
                f"mapping {mapping!r} is not present at every DPI/scale bucket")
    if fallback not in buckets_by_mapping:
        raise CursorArchiveError(
            f"fallback_mapping {fallback!r} is not one of the manifest's mappings")

    # 5. Provenance: the manifest bindings + fallback must be the ones folded into the content id.
    expected_digest = _bindings_digest(variants, fallback)
    recorded_digest = manifest.get("bindings_digest")
    if not isinstance(recorded_digest, str) or bytes.fromhex(recorded_digest) != expected_digest:
        raise CursorArchiveError("manifest bindings_digest does not match its variants")
    identity = hashlib.sha256()
    identity.update(IDENTITY_LABEL)
    identity.update(expected_digest)
    for record in ordered:
        identity.update(struct.pack("<III", record.kind, record.source_id, record.variant))
        identity.update(record.payload)
    if identity.digest() != source_identity:
        raise CursorArchiveError(
            "archive content id does not fold the manifest bindings -- the manifest is stale "
            "or does not belong to this archive")

    return CursorReport(str(archive_path.resolve()), str(manifest_path.resolve()), len(variants))


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="runtime-cursors.accontent")
    parser.add_argument("manifest", type=Path, help="runtime-cursors.json")
    args = parser.parse_args()
    try:
        report = validate_runtime_cursors(args.archive, args.manifest)
    except (CursorArchiveError, ArchiveError) as exc:
        parser.error(str(exc))
    print(json.dumps(report.as_dict(), indent=2, sort_keys=True, ensure_ascii=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
