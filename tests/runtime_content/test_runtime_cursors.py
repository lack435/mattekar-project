from __future__ import annotations

import copy
import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from runtime_content_archive import (  # noqa: E402
    ALIGNMENT,
    ENTRY,
    ENTRY_BYTES,
    GENERATOR_CONTRACTS,
    HEADER_BYTES,
    MAGIC,
)
from runtime_content_cursors import (  # noqa: E402
    EXPECTED_MAPPINGS,
    IDENTITY_LABEL,
    PLATFORM_DPI,
    SCALE_PERCENT,
    SCHEMA,
    CursorArchiveError,
    _bindings_digest,
    validate_runtime_cursors,
)


def _align(value: int) -> int:
    return (value + ALIGNMENT - 1) // ALIGNMENT * ALIGNMENT


def _actx_bgra8(width: int, height: int, seed: int) -> bytes:
    """A canonical uncompressed BGRA8 ACTX v2 payload with a full mip chain, matching the
    datpipe codec's header/table layout so runtime_content_archive validates it structurally."""
    dims: list[tuple[int, int]] = []
    w, h = width, height
    while True:
        dims.append((w, h))
        if w == 1 and h == 1:
            break
        w, h = max(1, w // 2), max(1, h // 2)
    data_offset = 64 + len(dims) * 16
    table = bytearray()
    data = bytearray()
    cursor = data_offset
    for mw, mh in dims:
        nbytes = mw * mh * 4
        table += struct.pack("<IIII", mw, mh, cursor, nbytes)
        data += bytes((seed + i) & 0xFF for i in range(nbytes))
        cursor += nbytes
    header = bytearray(64)
    header[:4] = b"ACTX"
    struct.pack_into(
        "<HHIIIIIIIIII", header, 4,
        2, 0, 64, 1, width, height, 0, len(dims), 16, 64, data_offset, len(data),
    )
    return bytes(header) + bytes(table) + bytes(data)


def _actx_bc(width: int, height: int, seed: int, pixel_format: int) -> bytes:
    """A structurally valid block-compressed ACTX v2 payload (BC1=2, BC3=3), so the
    structural validator accepts it and only the cursor BGRA8 gate rejects it."""
    block = 8 if pixel_format == 2 else 16
    dims: list[tuple[int, int]] = []
    w, h = width, height
    while True:
        dims.append((w, h))
        if w == 1 and h == 1:
            break
        w, h = max(1, w // 2), max(1, h // 2)
    data_offset = 64 + len(dims) * 16
    table = bytearray()
    data = bytearray()
    cursor = data_offset
    for mw, mh in dims:
        nbytes = ((mw + 3) // 4) * ((mh + 3) // 4) * block
        table += struct.pack("<IIII", mw, mh, cursor, nbytes)
        data += bytes((seed + i) & 0xFF for i in range(nbytes))
        cursor += nbytes
    header = bytearray(64)
    header[:4] = b"ACTX"
    struct.pack_into(
        "<HHIIIIIIIIII", header, 4,
        2, 0, 64, pixel_format, width, height, 0, len(dims), 16, 64, data_offset, len(data),
    )
    return bytes(header) + bytes(table) + bytes(data)


def _fold_identity(bindings_digest: bytes, records: list[tuple[int, int, int, bytes]]) -> bytes:
    """Recompute the archive content id the C# WriteTextureCorpus folds for cursors:
    SHA256(label + bindings digest + per-record (kind,id,variant,payload) in key order)."""
    identity = hashlib.sha256()
    identity.update(IDENTITY_LABEL)
    identity.update(bindings_digest)
    for kind, source_id, variant, payload in sorted(records):
        identity.update(struct.pack("<III", kind, source_id, variant))
        identity.update(payload)
    return identity.digest()


def _archive_bytes(records: list[tuple[int, int, int, bytes]], source_identity: bytes) -> bytes:
    records = sorted(records)
    index_offset = HEADER_BYTES
    index_bytes = len(records) * ENTRY_BYTES
    data_offset = _align(index_offset + index_bytes)
    offsets: list[int] = []
    cursor = data_offset
    for _, _, _, payload in records:
        cursor = _align(cursor)
        offsets.append(cursor)
        cursor += len(payload)
    output = bytearray(cursor)
    index = bytearray(index_bytes)
    for number, ((kind, source_id, variant, payload), offset) in enumerate(zip(records, offsets)):
        ENTRY.pack_into(
            index, number * ENTRY_BYTES,
            kind, 0, source_id, variant, 0, offset, len(payload), len(payload),
            ALIGNMENT, 0, hashlib.sha256(payload).digest(), bytes(16),
        )
        output[offset:offset + len(payload)] = payload
    output[index_offset:index_offset + index_bytes] = index
    header = memoryview(output)[:HEADER_BYTES]
    header[:8] = MAGIC
    struct.pack_into("<HHIII", header, 8, 1, 0, HEADER_BYTES, ENTRY_BYTES, 0)
    struct.pack_into(
        "<QQQQQQ", header, 24, len(output), index_offset, index_bytes,
        data_offset, len(output) - data_offset, len(records),
    )
    header[72:104] = source_identity
    header[104:136] = hashlib.sha256(GENERATOR_CONTRACTS[0]).digest()
    header[136:168] = hashlib.sha256(index).digest()
    header[168:200] = hashlib.sha256(output[data_offset:]).digest()
    header[200:232] = hashlib.sha256(header[:200]).digest()
    return bytes(output)


def _build_valid() -> tuple[list[tuple[int, int, int, bytes]], dict[str, object]]:
    """A complete, canonical 17-mapping x 16-bucket cursor corpus + manifest with the folded
    archive content id, mirroring what export-runtime-cursors emits."""
    records: list[tuple[int, int, int, bytes]] = []
    variants: list[dict[str, object]] = []
    ordinal = 0
    for i in range(EXPECTED_MAPPINGS):
        mapping = f"map{i}"
        did = f"0x{0x06000000 + i:08X}"  # distinct DID per mapping -> keys unique across buckets
        for dpi in PLATFORM_DPI:
            for scale in SCALE_PERCENT:
                payload = _actx_bgra8(32, 32, (ordinal * 7) & 0xFF)
                records.append((1, ordinal, 0, payload))
                variants.append({
                    "record": ordinal,
                    "mapping": mapping,
                    "source_did": did,
                    "role": "Arrow",
                    "mode": "Default",
                    "classification": "known",
                    "platform_dpi": dpi,
                    "accessibility_scale_percent": scale,
                    "width": 32,
                    "height": 32,
                    "hotspot": [0, 0],
                    "actx_sha256": hashlib.sha256(payload).hexdigest(),
                })
                ordinal += 1
    digest = _bindings_digest(variants, "map0")
    manifest = {
        "schema": SCHEMA,
        "generator": "datpipe",
        "fallback_mapping": "map0",
        "bindings_digest": digest.hex(),
        "variant_count": len(variants),
        "variants": variants,
    }
    return records, manifest


class RuntimeCursorsValidatorTest(unittest.TestCase):
    def setUp(self) -> None:
        self.records, self.manifest = _build_valid()

    def _run(self, manifest, records):
        # Rebuild the folded identity from whatever bindings the manifest currently declares, so a
        # test that legitimately regenerates both files stays valid, while a stale-manifest test
        # (mutated bindings, unchanged identity) is exercised by passing an explicit identity.
        digest = _bindings_digest(manifest["variants"], manifest["fallback_mapping"])
        return self._run_with_identity(manifest, records, _fold_identity(digest, records))

    def _run_with_identity(self, manifest, records, identity):
        with tempfile.TemporaryDirectory() as directory:
            archive = Path(directory) / "runtime-cursors.accontent"
            manifest_path = Path(directory) / "runtime-cursors.json"
            archive.write_bytes(_archive_bytes(records, identity))
            manifest_path.write_text(json.dumps(manifest), encoding="ascii")
            return validate_runtime_cursors(archive, manifest_path)

    def _reject(self, manifest, records=None):
        with self.assertRaises(CursorArchiveError):
            self._run(manifest, self.records if records is None else records)

    def _digest(self, manifest=None) -> bytes:
        manifest = manifest or self.manifest
        return _bindings_digest(manifest["variants"], manifest["fallback_mapping"])

    def _valid_identity(self) -> bytes:
        return _fold_identity(self._digest(), self.records)

    def test_valid_corpus_accepts(self) -> None:
        report = self._run(self.manifest, self.records)
        self.assertEqual(report.variant_count, 272)

    def test_block_compressed_record_rejected(self) -> None:
        # A BC1 record (pixel format 2) is structurally valid but not CPU-readable pixels.
        records = list(self.records)
        records[0] = (1, 0, 0, _actx_bc(32, 32, 7, 2))
        with self.assertRaises(CursorArchiveError):
            self._run_with_identity(self.manifest, records, self._fresh_identity(records))

    def _fresh_identity(self, records) -> bytes:
        return _fold_identity(self._digest(), records)

    def test_unknown_ordinal_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][5]["record"] = 999
        self._reject(manifest)

    def test_duplicate_ordinal_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][5]["record"] = manifest["variants"][4]["record"]
        self._reject(manifest)

    def test_variant_count_field_mismatch_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variant_count"] = 271
        self._reject(manifest)

    def test_short_corpus_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"] = manifest["variants"][:-1]
        manifest["variant_count"] = len(manifest["variants"])
        self._reject(manifest, records=self.records[:-1])

    def test_eighteenth_mapping_rejected(self) -> None:
        # Relabel one variant to an 18th mapping (distinct DID keeps keys unique): the exact
        # 17-mapping x 16-bucket cross-product must fail.
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["mapping"] = "map17"
        manifest["variants"][0]["source_did"] = "0x06009999"
        self._reject(manifest)

    def test_variant_one_record_rejected(self) -> None:
        records = list(self.records)
        kind, source_id, _variant, payload = records[0]
        records[0] = (kind, source_id, 1, payload)  # archive variant must be 0
        with self.assertRaises(CursorArchiveError):
            self._run_with_identity(self.manifest, records, self._fresh_identity(records))

    def test_duplicate_cursor_key_rejected(self) -> None:
        # Give two variants the same (did, role, mode, dpi, scale): the runtime catalog would fold
        # them into one state. Force it by making variant 1 share variant 0's DID/dpi/scale.
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][1]["source_did"] = manifest["variants"][0]["source_did"]
        manifest["variants"][1]["platform_dpi"] = manifest["variants"][0]["platform_dpi"]
        manifest["variants"][1]["accessibility_scale_percent"] = \
            manifest["variants"][0]["accessibility_scale_percent"]
        self._reject(manifest)

    def test_dimension_mismatch_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["width"] = 16
        self._reject(manifest)

    def test_hotspot_out_of_bounds_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["hotspot"] = [33, 0]
        self._reject(manifest)

    def test_bad_role_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["role"] = "Wiggle"
        self._reject(manifest)

    def test_bad_scale_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["accessibility_scale_percent"] = 175
        self._reject(manifest)

    def test_bad_source_did_rejected(self) -> None:
        for bad in ("0x1", "0xZZZZZZZZ", "0x00000000", "06004D68"):
            manifest = copy.deepcopy(self.manifest)
            manifest["variants"][0]["source_did"] = bad
            with self.subTest(source_did=bad):
                self._reject(manifest)

    def test_actx_hash_mismatch_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["actx_sha256"] = "00" * 32
        self._reject(manifest)

    def test_bad_schema_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["schema"] = "mattekar.datpipe.runtime-cursors.v2"
        self._reject(manifest)

    def test_fallback_not_a_mapping_rejected(self) -> None:
        manifest = copy.deepcopy(self.manifest)
        manifest["fallback_mapping"] = "nonexistent"
        self._reject(manifest)

    def test_extra_archive_record_rejected(self) -> None:
        records = list(self.records) + [(1, 272, 0, _actx_bgra8(16, 16, 3))]
        with self.assertRaises(CursorArchiveError):
            self._run_with_identity(self.manifest, records, self._fresh_identity(records))

    def test_stale_bindings_digest_rejected(self) -> None:
        # A hotspot edit (within bounds) with the recorded bindings_digest left stale: the
        # recomputed digest must not match.
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["hotspot"] = [2, 2]
        self._reject(manifest)

    def test_stale_manifest_against_archive_rejected(self) -> None:
        # A fully self-consistent manifest (bindings + digest recomputed) but paired with an
        # archive whose folded content id came from the ORIGINAL bindings: the folded-identity
        # bind must reject it.
        stale_identity = self._valid_identity()
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["hotspot"] = [2, 2]
        manifest["bindings_digest"] = self._digest(manifest).hex()
        with self.assertRaises(CursorArchiveError):
            self._run_with_identity(manifest, self.records, stale_identity)

    def test_did_trailing_newline_rejected(self) -> None:
        # ParseDid's exact-length check rejects a trailing newline; fullmatch must too.
        manifest = copy.deepcopy(self.manifest)
        manifest["variants"][0]["source_did"] = "0x06004D68\n"
        self._reject(manifest)

    def test_fallback_swap_rejected(self) -> None:
        # Swapping fallback_mapping to another existing mapping without regenerating provenance:
        # the fallback is folded into the bindings digest, so the recomputed digest must diverge.
        manifest = copy.deepcopy(self.manifest)
        manifest["fallback_mapping"] = "map1"  # existing, so it passes the mapping-presence check
        self._reject(manifest)

    def test_fallback_swap_against_archive_rejected(self) -> None:
        # A self-consistent manifest (fallback + digest regenerated) paired with an archive whose
        # folded content id came from the original fallback: the folded-identity bind must reject.
        stale_identity = self._valid_identity()
        manifest = copy.deepcopy(self.manifest)
        manifest["fallback_mapping"] = "map1"
        manifest["bindings_digest"] = self._digest(manifest).hex()
        with self.assertRaises(CursorArchiveError):
            self._run_with_identity(manifest, self.records, stale_identity)


if __name__ == "__main__":
    unittest.main()
