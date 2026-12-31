from __future__ import annotations

import hashlib
import struct
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from runtime_content_archive import (  # noqa: E402
    ALIGNMENT,
    ArchiveError,
    ENTRY,
    ENTRY_BYTES,
    GENERATOR_CONTRACTS,
    HEADER_BYTES,
    MAGIC,
    read_payload,
    unpack_lz4_block,
    validate_archive,
)


def _align(value: int) -> int:
    return (value + ALIGNMENT - 1) // ALIGNMENT * ALIGNMENT


def _archive_bytes(records: list[tuple[int, int, int, bytes]]) -> bytearray:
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
            index,
            number * ENTRY_BYTES,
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
    header[72:104] = hashlib.sha256(b"source").digest()
    header[104:136] = hashlib.sha256(GENERATOR_CONTRACTS[0]).digest()
    header[136:168] = hashlib.sha256(index).digest()
    header[168:200] = hashlib.sha256(output[data_offset:]).digest()
    header[200:232] = hashlib.sha256(header[:200]).digest()
    return output


def _actx() -> bytes:
    payload = bytearray(48)
    payload[:4] = b"ACTX"
    struct.pack_into("<HHIIIIII", payload, 4, 1, 0, 32, 1, 2, 2, 1, 16)
    payload[32:] = bytes((0, 0, 255, 255, 0, 255, 0, 255,
                          255, 0, 0, 255, 255, 255, 255, 255))
    return bytes(payload)


def _actx_v2(width: int = 8, height: int = 4, pixel_format: int = 2) -> bytes:
    dimensions: list[tuple[int, int]] = []
    mip_width, mip_height = width, height
    while True:
        dimensions.append((mip_width, mip_height))
        if mip_width == 1 and mip_height == 1:
            break
        mip_width = max(1, mip_width // 2)
        mip_height = max(1, mip_height // 2)
    data_offset = 64 + len(dimensions) * 16
    encoded: list[bytes] = []
    for mip_width, mip_height in dimensions:
        if pixel_format == 1:
            mip_bytes = mip_width * mip_height * 4
        else:
            block_bytes = 8 if pixel_format == 2 else 16
            mip_bytes = ((mip_width + 3) // 4) * ((mip_height + 3) // 4) * block_bytes
        encoded.append(bytes(mip_bytes))
    payload = bytearray(data_offset + sum(map(len, encoded)))
    payload[:4] = b"ACTX"
    struct.pack_into("<HHIIIIIIIIII", payload, 4, 2, 0, 64, pixel_format,
                     width, height, 1, len(dimensions), 16, 64,
                     data_offset, len(payload) - data_offset)
    cursor = data_offset
    for index, ((mip_width, mip_height), mip) in enumerate(zip(dimensions, encoded)):
        struct.pack_into("<IIII", payload, 64 + index * 16,
                         mip_width, mip_height, cursor, len(mip))
        payload[cursor:cursor + len(mip)] = mip
        cursor += len(mip)
    return bytes(payload)


def _acsm() -> bytes:
    payload = bytearray(64 + 16 + 32 * 3 + 12)
    payload[:4] = b"ACSM"
    struct.pack_into("<HHIIIIIIIII", payload, 4, 1, 0, 64, 16, 32, 3, 3, 1,
                     64, 80, 176)
    struct.pack_into("<IIII", payload, 64, 0x08000001, 0, 3, 0)
    for number, position in enumerate(((0, 0, 0), (100, 0, 0), (0, 100, 0))):
        offset = 80 + number * 32
        struct.pack_into("<8f", payload, offset, *position, 0, 0, 1,
                         1 if number == 1 else 0, 1 if number == 2 else 0)
    struct.pack_into("<III", payload, 176, 0, 1, 2)
    return bytes(payload)


def _acmb(blend_mode: int = 2) -> bytes:
    payload = bytearray(64)
    payload[:4] = b"ACMB"
    struct.pack_into(
        "<HHIIIIIIfffI", payload, 4,
        1, 0, 64, 0x08000001, 0x314,
        0x05000002, 0x04000003, 0,
        0.25, 0.5, 0.75, blend_mode,
      )
    struct.pack_into("<I", payload, 48, 1)
    return bytes(payload)


def _acrg() -> bytes:
    payload = bytearray(128)
    payload[:4] = b"ACRG"
    struct.pack_into("<HHIIIIII", payload, 4, 1, 0, 64, 64, 1, 64, 0x02000001, 0)
    struct.pack_into("<II3f3f4f", payload, 64, 0x01000002, 0,
                     1, 1, 1, 0, 0, 0, 0, 0, 0, 1)
    return bytes(payload)


def _acan() -> bytes:
    payload = bytearray(136)
    payload[:4] = b"ACAN"
    struct.pack_into("<HHIIIIIIIIf", payload, 4, 1, 0, 64, 28, 1, 2,
                     0x003D0005, 1, 64, 80, 1.0)
    struct.pack_into("<2f", payload, 64, 0.0, 1.0)
    struct.pack_into("<3f4f", payload, 80, 0, 0, 0, 0, 0, 0, 1)
    struct.pack_into("<3f4f", payload, 108, 10, 0, 0, 0, 0, 0, 1)
    return bytes(payload)


def _acan_v2_clip(animation_id: int = 0x03000001) -> bytes:
    payload = bytearray(64 + 2 * 28)
    payload[:4] = b"ACAN"
    struct.pack_into("<HHIIIIII", payload, 4, 2, 0, 64, 1, 28,
                     animation_id, 1, 2)
    struct.pack_into("<I", payload, 32, 64)
    struct.pack_into("<3f4f", payload, 64, 0, 0, 0, 0, 0, 0, 1)
    struct.pack_into("<3f4f", payload, 92, 10, 0, 0, 0, 0, 0, 1)
    return bytes(payload)


def _acan_v2_cycle(
    setup_id: int = 0x02000001, motion_key: int = 0x003D0005,
    animation_id: int = 0x03000001,
) -> bytes:
    payload = bytearray(96)
    payload[:4] = b"ACAN"
    struct.pack_into("<HHIIIIIIII", payload, 4, 2, 0, 64, 2, 32,
                     setup_id, 0x09000001, motion_key, 1, 64)
    struct.pack_into("<fI", payload, 40, 2.0 / 30.0, 1)
    struct.pack_into("<IIIIfffI", payload, 64, animation_id, 0, 1, 2,
                     30.0, 0.0, 2.0 / 30.0, 0)
    return bytes(payload)


def _acan_v3_default_cycle() -> bytes:
    payload = bytearray(_acan_v2_cycle(motion_key=0xFFFF0004))
    struct.pack_into("<H", payload, 4, 3)
    struct.pack_into("<I", payload, 24, 0)
    struct.pack_into("<3fI", payload, 48, 0, 0, 0.5, 1)
    return bytes(payload)


def _acwv(
    wave_id: int = 0x0A000001, sample_rate: int = 22050,
    channels: int = 1, frames: int = 4,
) -> bytes:
    data_bytes = frames * channels * 2
    payload = bytearray(64 + data_bytes)
    payload[:4] = b"ACWV"
    struct.pack_into("<HHII", payload, 4, 1, 0, 64, sample_rate)
    struct.pack_into("<HH", payload, 16, channels, 16)
    struct.pack_into("<IIII", payload, 20, frames, wave_id, 64, data_bytes)
    for sample in range(frames * channels):
        struct.pack_into("<h", payload, 64 + sample * 2, sample * 1000 - 16000)
    return bytes(payload)


def _acur(reason: int = 1) -> bytes:
    payload = bytearray(32)
    payload[:4] = b"ACUR"
    struct.pack_into("<HHIII", payload, 4, 1, 0, 32, 2, reason)
    return bytes(payload)


class RuntimeContentArchiveTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "fixture.accontent"

    @staticmethod
    def valid_bytes() -> bytearray:
        return _archive_bytes([
            (2, 0x01000002, 7, _acsm()),
            (1, 0x06000001, 0, _actx()),
        ])

    def write(self, data: bytearray) -> Path:
        self.path.write_bytes(data)
        return self.path

    def test_valid_archive_reports_canonical_inventory(self) -> None:
        data = self.valid_bytes()
        report = validate_archive(self.write(data))
        self.assertEqual(report.record_count, 2)
        self.assertEqual(report.kinds, {"static-mesh": 1, "texture2d": 1})
        self.assertEqual(report.file_bytes, len(data))

    def test_explicit_unsupported_static_mesh_reason_validates(self) -> None:
        data = _archive_bytes([(11, 0x01001646, 0, _acur())])
        report = validate_archive(self.write(data))
        self.assertEqual(report.kinds, {"unsupported": 1})

    def test_explicit_unsupported_reason_is_bounded(self) -> None:
        data = _archive_bytes([(11, 0x01001646, 0, _acur(reason=99))])
        with self.assertRaisesRegex(ArchiveError, "ACUR reason"):
            validate_archive(self.write(data))

    def test_datpipe_fixture_matches_cross_language_contract(self) -> None:
        fixture = ROOT / "tests" / "runtime_content" / "fixtures" / "synthetic.accontent"
        fixture_bytes = fixture.read_bytes()
        report = validate_archive(fixture)
        self.assertEqual(report.record_count, 5)
        self.assertEqual(
            report.kinds, {"static-mesh": 1, "texture2d": 3, "unsupported": 1})
        variants = [
            ENTRY.unpack_from(fixture_bytes, HEADER_BYTES + index * ENTRY_BYTES)[3]
            for index in range(report.record_count)
            if ENTRY.unpack_from(fixture_bytes, HEADER_BYTES + index * ENTRY_BYTES)[0] == 1
        ]
        self.assertEqual(variants, [0, 0x04000003, 0x84000003])

    def test_packed_records_read_as_the_plain_ones(self) -> None:
        # The same records in both minor versions: 1.0 stores them as they are, 1.1 as LZ4 blocks where that is smaller.
        folder = ROOT / "tests" / "runtime_content" / "fixtures"
        payloads, codecs = [], []
        for name in ("synthetic.accontent", "synthetic-packed.accontent"):
            report = validate_archive(folder / name)
            with (folder / name).open("rb") as stream:
                stream.seek(HEADER_BYTES)
                index = stream.read(report.record_count * ENTRY_BYTES)
                entries = list(ENTRY.iter_unpack(index))
                payloads.append([(entry[0], entry[2], entry[3], read_payload(stream, entry)) for entry in entries])
            codecs.append({entry[4] for entry in entries})
        self.assertEqual(payloads[0], payloads[1])
        self.assertEqual(codecs, [{0}, {0, 1}])

    def test_lz4_block_with_long_runs_and_overlapping_match(self) -> None:
        # 20 literals (15 + 5), then a match of 19 + 255 + 1 bytes at offset 1, then 5 literals.
        literals = bytes(range(20))
        block = b"\xff\x05" + literals + b"\x01\x00\xff\x01" + b"\x50tails"
        self.assertEqual(unpack_lz4_block(block, 20 + 275 + 5), literals + b"\x13" * 275 + b"tails")
        for broken, size in ((block[:-3], 300), (block, 299), (b"\x10a\x02\x00", 5)):
            with self.subTest(size=size, length=len(broken)), self.assertRaises(ArchiveError):
                unpack_lz4_block(broken, size)

    def test_actx_v2_full_mip_chain_validates(self) -> None:
        for pixel_format in (1, 2, 3):
            with self.subTest(pixel_format=pixel_format):
                payload = _actx_v2(pixel_format=pixel_format)
                data = _archive_bytes([(1, 0x06000001, 0, payload)])
                report = validate_archive(self.write(data))
                self.assertEqual(report.kinds, {"texture2d": 1})

    def test_standalone_ui_texture_corpus_validates(self) -> None:
        # ADR 0033 P3 Interface Art: the spell-icon corpus (export-runtime-spell-icons) is a
        # standalone UI-texture corpus -- many Texture2D records at variant 0 with NO ACMB/ACSM
        # bound closure, unlike every prior runtime corpus where textures appear only as a bound
        # mesh dependency. This locks that texture-only shape as a valid archive.
        source_ids = [0x06000001, 0x06000002, 0x06001000, 0x0600FFFF]
        data = _archive_bytes(
            [(1, source_id, 0, _actx_v2()) for source_id in source_ids]
        )
        report = validate_archive(self.write(data))
        self.assertEqual(report.record_count, len(source_ids))
        self.assertEqual(report.kinds, {"texture2d": len(source_ids)})

    def test_actx_v2_rejects_noncanonical_mip_offset(self) -> None:
        payload = bytearray(_actx_v2())
        struct.pack_into("<I", payload, 64 + 8, 1)
        data = _archive_bytes([(1, 0x06000001, 0, bytes(payload))])
        with self.assertRaisesRegex(ArchiveError, "mip table"):
            validate_archive(self.write(data))

    def test_actx_v2_rejects_reserved_bytes(self) -> None:
        payload = bytearray(_actx_v2())
        payload[48] = 1
        data = _archive_bytes([(1, 0x06000001, 0, bytes(payload))])
        with self.assertRaisesRegex(ArchiveError, "reserved"):
            validate_archive(self.write(data))

    def test_acwv_valid_mono_and_stereo_validate(self) -> None:
        for channels in (1, 2):
            with self.subTest(channels=channels):
                payload = _acwv(channels=channels, frames=8)
                data = _archive_bytes([(6, 0x0A000001, 0, payload)])
                report = validate_archive(self.write(data))
                self.assertEqual(report.kinds, {"sound": 1})

    def test_acwv_rejects_bad_fourcc(self) -> None:
        payload = bytearray(_acwv())
        payload[:4] = b"ACXV"
        data = _archive_bytes([(6, 0x0A000001, 0, bytes(payload))])
        with self.assertRaisesRegex(ArchiveError, "ACWV header"):
            validate_archive(self.write(data))

    def test_acwv_rejects_unsupported_channels_and_bits(self) -> None:
        cases = (
            ("<H", 16, 3, "audio format"),          # 3 channels
            ("<H", 16, 0, "audio format"),          # 0 channels
            ("<H", 18, 8, "structure"),             # 8-bit stored (record is always 16)
        )
        for fmt, offset, value, message in cases:
            with self.subTest(offset=offset, value=value):
                payload = bytearray(_acwv())
                struct.pack_into(fmt, payload, offset, value)
                data = _archive_bytes([(6, 0x0A000001, 0, bytes(payload))])
                with self.assertRaisesRegex(ArchiveError, message):
                    validate_archive(self.write(data))

    def test_acwv_rejects_wave_id_prefix(self) -> None:
        payload = _acwv(wave_id=0x02000001)
        data = _archive_bytes([(6, 0x02000001, 0, payload)])
        with self.assertRaisesRegex(ArchiveError, "identity or frame count"):
            validate_archive(self.write(data))

    def test_acwv_rejects_key_mismatch(self) -> None:
        # Header wave id must equal the index record key (source id).
        payload = _acwv(wave_id=0x0A000002)
        data = _archive_bytes([(6, 0x0A000001, 0, payload)])
        with self.assertRaisesRegex(ArchiveError, "does not match the record key"):
            validate_archive(self.write(data))

    def test_acwv_rejects_over_cap_frame_count(self) -> None:
        # The frame-count bound is checked before the extent, so a lying header (huge frame_count
        # over a small payload) is rejected on the bound, not the extent. Mirrors the producer cap.
        from runtime_content_archive import MAX_SOUND_FRAME_COUNT

        payload = bytearray(_acwv(frames=4))
        struct.pack_into("<I", payload, 20, MAX_SOUND_FRAME_COUNT + 1)
        data = _archive_bytes([(6, 0x0A000001, 0, bytes(payload))])
        with self.assertRaisesRegex(ArchiveError, "identity or frame count"):
            validate_archive(self.write(data))

    def test_acwv_rejects_extent_mismatch(self) -> None:
        payload = bytearray(_acwv(frames=8))
        struct.pack_into("<I", payload, 20, 9)  # frame_count lies about the payload
        data = _archive_bytes([(6, 0x0A000001, 0, bytes(payload))])
        with self.assertRaisesRegex(ArchiveError, "extent"):
            validate_archive(self.write(data))

    def test_acwv_rejects_reserved_bytes(self) -> None:
        payload = bytearray(_acwv())
        payload[36] = 1
        data = _archive_bytes([(6, 0x0A000001, 0, bytes(payload))])
        with self.assertRaisesRegex(ArchiveError, "reserved"):
            validate_archive(self.write(data))

    def test_header_contract_rejects_mutation(self) -> None:
        for offset, value, message in (
            (0, 0, "magic"),
            (10, 3, "version"),
            (10, 2, "generator contract"),
            (10, 1, "generator contract"),
            (20, 1, "flags"),
            (232, 1, "reserved"),
        ):
            with self.subTest(offset=offset):
                data = self.valid_bytes()
                data[offset] = value
                if offset < 200:
                    data[200:232] = hashlib.sha256(data[:200]).digest()
                with self.assertRaisesRegex(ArchiveError, message):
                    validate_archive(self.write(data))

    def test_index_hash_rejects_mutation(self) -> None:
        data = self.valid_bytes()
        data[HEADER_BYTES + 4] ^= 1
        with self.assertRaisesRegex(ArchiveError, "index SHA-256"):
            validate_archive(self.write(data))

    def test_source_identity_mutation_rejects_without_rehash(self) -> None:
        data = self.valid_bytes()
        data[72] ^= 1
        with self.assertRaisesRegex(ArchiveError, "header SHA-256"):
            validate_archive(self.write(data))

    def test_data_hash_rejects_mutation(self) -> None:
        data = self.valid_bytes()
        data[-1] ^= 1
        with self.assertRaisesRegex(ArchiveError, "data SHA-256"):
            validate_archive(self.write(data))

    def test_entry_reserved_bytes_reject_even_with_rehashed_index(self) -> None:
        data = self.valid_bytes()
        data[HEADER_BYTES + 80] = 1
        index_bytes = 2 * ENTRY_BYTES
        data[136:168] = hashlib.sha256(
            data[HEADER_BYTES:HEADER_BYTES + index_bytes]
        ).digest()
        data[200:232] = hashlib.sha256(data[:200]).digest()
        with self.assertRaisesRegex(ArchiveError, "entry 0 reserved"):
            validate_archive(self.write(data))

    def test_duplicate_keys_reject_even_with_valid_hashes(self) -> None:
        data = _archive_bytes([
            (1, 0x06000001, 0, _actx()),
            (1, 0x06000001, 0, _actx()),
        ])
        with self.assertRaisesRegex(ArchiveError, "duplicated or not strictly sorted"):
            validate_archive(self.write(data))

    def test_truncation_rejects(self) -> None:
        with self.assertRaisesRegex(ArchiveError, "file size"):
            validate_archive(self.write(self.valid_bytes()[:-1]))

    def test_rigid_rig_and_animation_payloads_validate_independently(self) -> None:
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, _acan()),
            (7, 0x02000001, 0, _acrg()),
        ])
        report = validate_archive(self.write(data))
        self.assertEqual(report.kinds, {"animation": 1, "skeleton": 1})

    def test_rigid_animation_rejects_non_unit_rotation(self) -> None:
        animation = bytearray(_acan())
        struct.pack_into("<f", animation, 104, 2.0)
        data = _archive_bytes([(4, 0x02000001, 0x003D0005, bytes(animation))])
        with self.assertRaisesRegex(ArchiveError, "non-unit rotation"):
            validate_archive(self.write(data))

    def test_acan_v2_shared_clip_and_cycle_validate(self) -> None:
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, _acan_v2_cycle()),
            (4, 0x03000001, 0, _acan_v2_clip()),
            (7, 0x02000001, 0, _acrg()),
        ])
        report = validate_archive(self.write(data))
        self.assertEqual(report.kinds, {"animation": 2, "skeleton": 1})

    def test_acan_v2_shared_clip_rejects_key_disagreement(self) -> None:
        data = _archive_bytes([(4, 0x03000002, 0, _acan_v2_clip())])
        with self.assertRaisesRegex(ArchiveError, "shared clip identity"):
            validate_archive(self.write(data))

    def test_acan_v2_nonlooping_cycle_validates(self) -> None:
        cycle = bytearray(_acan_v2_cycle())
        struct.pack_into("<I", cycle, 44, 0)
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, bytes(cycle)),
            (4, 0x03000001, 0, _acan_v2_clip()),
        ])
        self.assertEqual(validate_archive(self.write(data)).kinds, {"animation": 2})

    def test_acan_default_cycle_with_and_without_static_omega_validates(self) -> None:
        for version, omega in ((2, False), (3, False), (3, True)):
            with self.subTest(version=version, omega=omega):
                cycle = bytearray(_acan_v3_default_cycle())
                struct.pack_into("<H", cycle, 4, version)
                if not omega:
                    cycle[48:64] = bytes(16)
                data = _archive_bytes([
                    (4, 0x02000001, 0xFFFF0004, bytes(cycle)),
                    (4, 0x03000001, 0, _acan_v2_clip()),
                ])
                self.assertEqual(validate_archive(self.write(data)).kinds, {"animation": 2})

    def test_acan_v3_rejects_malformed_static_omega(self) -> None:
        for field, offset, value, message in (
            ("<I", 60, 2, "control flags"),
            ("<I", 60, 0, "unused angular velocity"),
            ("<f", 56, 0.0, "nearly zero"),
            ("<f", 56, 1.0e-4, "nearly zero"),
            ("<f", 48, float("nan"), "non-finite"),
            ("<f", 52, float("inf"), "non-finite"),
        ):
            with self.subTest(offset=offset, value=value):
                cycle = bytearray(_acan_v3_default_cycle())
                struct.pack_into(field, cycle, offset, value)
                data = _archive_bytes([
                    (4, 0x02000001, 0xFFFF0004, bytes(cycle)),
                    (4, 0x03000001, 0, _acan_v2_clip()),
                ])
                with self.assertRaisesRegex(ArchiveError, message):
                    validate_archive(self.write(data))

    def test_acan_shared_cycle_keeps_version_flags_and_identity_strict(self) -> None:
        for version in (2, 3):
            for field, offset, value, message in (
                ("<H", 4, 4, "structure"),
                ("<H", 6, 1, "structure"),
                ("<I", 12, 3, "structure"),
                ("<I", 44, 2, "structure"),
                ("<I", 20, 0x02000002, "identity"),
                ("<I", 24, 0x08000001, "identity"),
                ("<I", 28, 0x003D0005, "identity"),
            ):
                with self.subTest(version=version, offset=offset, value=value):
                    cycle = bytearray(_acan_v3_default_cycle())
                    struct.pack_into("<H", cycle, 4, version)
                    if version == 2:
                        cycle[48:64] = bytes(16)
                    struct.pack_into(field, cycle, offset, value)
                    # Match the index key to isolate table 0's forbidden ordinary route.
                    key = struct.unpack_from("<I", cycle, 28)[0]
                    data = _archive_bytes([
                        (4, 0x02000001, key, bytes(cycle)),
                        (4, 0x03000001, 0, _acan_v2_clip()),
                    ])
                    with self.assertRaisesRegex(ArchiveError, message):
                        validate_archive(self.write(data))

    def test_acan_v3_does_not_extend_shared_clip_version(self) -> None:
        clip = bytearray(_acan_v2_clip())
        struct.pack_into("<H", clip, 4, 3)
        data = _archive_bytes([(4, 0x03000001, 0, bytes(clip))])
        with self.assertRaisesRegex(ArchiveError, "structure"):
            validate_archive(self.write(data))

    def test_acan_v3_cycle_still_requires_shared_clip(self) -> None:
        data = _archive_bytes([(4, 0x02000001, 0xFFFF0004, _acan_v3_default_cycle())])
        with self.assertRaisesRegex(ArchiveError, "missing shared clip"):
            validate_archive(self.write(data))

    def test_acan_v2_cycle_rejects_noncanonical_timing(self) -> None:
        cycle = bytearray(_acan_v2_cycle())
        struct.pack_into("<f", cycle, 84, 0.25)
        data = _archive_bytes([(4, 0x02000001, 0x003D0005, bytes(cycle))])
        with self.assertRaisesRegex(ArchiveError, "timing"):
            validate_archive(self.write(data))

    def test_acan_v2_cycle_rejects_tolerated_negative_duration(self) -> None:
        cycle = bytearray(_acan_v2_cycle())
        struct.pack_into("<f", cycle, 40, 2.0e-8)
        struct.pack_into("<f", cycle, 80, 1.0e8)
        struct.pack_into("<f", cycle, 88, -1.0e-8)
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, bytes(cycle)),
            (4, 0x03000001, 0, _acan_v2_clip()),
        ])
        with self.assertRaisesRegex(ArchiveError, "descriptor is invalid"):
            validate_archive(self.write(data))

    def test_acan_v2_cycle_reports_float32_duration_overflow(self) -> None:
        cycle = bytearray(_acan_v2_cycle())
        struct.pack_into("<I", cycle, 80, 1)
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, bytes(cycle)),
            (4, 0x03000001, 0, _acan_v2_clip()),
        ])
        with self.assertRaisesRegex(ArchiveError, "float32 calculation overflow"):
            validate_archive(self.write(data))

    def test_acan_v2_cycle_rejects_unreachable_float32_interval(self) -> None:
        cycle = bytearray(128)
        cycle[:4] = b"ACAN"
        struct.pack_into("<HHIIIIIIII", cycle, 4, 2, 0, 64, 2, 32,
                         0x02000001, 0x09000001, 0x003D0005, 2, 64)
        struct.pack_into("<fI", cycle, 40, 1.0, 1)
        struct.pack_into("<IIIIfffI", cycle, 64, 0x03000001,
                         0, 1, 2, 2.0, 0.0, 1.0, 0)
        struct.pack_into("<IIIIfffI", cycle, 96, 0x03000001,
                         0, 0, 1, 1.0e8, 1.0, 1.0e-8, 2)
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, bytes(cycle)),
            (4, 0x03000001, 0, _acan_v2_clip()),
        ])
        with self.assertRaisesRegex(ArchiveError, "does not advance float32 time"):
            validate_archive(self.write(data))

    def test_acan_v2_cycle_rejects_missing_shared_clip(self) -> None:
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, _acan_v2_cycle()),
        ])
        with self.assertRaisesRegex(ArchiveError, "missing shared clip"):
            validate_archive(self.write(data))

    def test_acan_v2_cycle_rejects_range_outside_shared_clip(self) -> None:
        cycle = bytearray(_acan_v2_cycle())
        struct.pack_into("<II", cycle, 68, 0, 2)
        struct.pack_into("<I", cycle, 76, 3)
        struct.pack_into("<f", cycle, 88, 3.0 / 30.0)
        struct.pack_into("<f", cycle, 40, 3.0 / 30.0)
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, bytes(cycle)),
            (4, 0x03000001, 0, _acan_v2_clip()),
        ])
        with self.assertRaisesRegex(ArchiveError, "range exceeds"):
            validate_archive(self.write(data))

    def test_acan_v2_cycle_uses_producer_float32_cursor_accumulation(self) -> None:
        segment_count = 64
        cycle = bytearray(64 + segment_count * 32)
        cycle[:4] = b"ACAN"
        struct.pack_into("<HHIIIIIIII", cycle, 4, 2, 0, 64, 2, 32,
                         0x02000001, 0x09000001, 0x003D0005,
                         segment_count, 64)
        cursor = 0.0
        duration = struct.unpack("<f", struct.pack("<f", 2.0 / 30.0))[0]
        for index in range(segment_count):
            offset = 64 + index * 32
            struct.pack_into("<IIIIfffI", cycle, offset, 0x03000001,
                             0, 1, 2, 30.0, cursor, duration, 0)
            cursor = struct.unpack("<f", struct.pack("<f", cursor + duration))[0]
        struct.pack_into("<fI", cycle, 40, cursor, 1)
        data = _archive_bytes([
            (4, 0x02000001, 0x003D0005, bytes(cycle)),
            (4, 0x03000001, 0, _acan_v2_clip()),
        ])
        self.assertEqual(validate_archive(self.write(data)).kinds, {"animation": 2})

    def test_material_binding_payload_validates_independently(self) -> None:
        data = _archive_bytes([(5, 0x08000001, 0, _acmb())])
        report = validate_archive(self.write(data))
        self.assertEqual(report.kinds, {"material-binding": 1})

    def test_material_binding_rejects_noncanonical_blend(self) -> None:
        data = _archive_bytes([(5, 0x08000001, 0, _acmb(blend_mode=0))])
        with self.assertRaisesRegex(ArchiveError, "blend mode"):
            validate_archive(self.write(data))

    def test_material_binding_rejects_key_disagreement(self) -> None:
        data = _archive_bytes([(5, 0x08000002, 0, _acmb())])
        with self.assertRaisesRegex(ArchiveError, "surface identity"):
            validate_archive(self.write(data))

    def test_material_binding_fail_closed_matrix(self) -> None:
        cases = []

        def mutated(offset: int, value: bytes) -> bytes:
            payload = bytearray(_acmb())
            payload[offset:offset + len(value)] = value
            return bytes(payload)

        cases.extend((
            ("header", b"BAD!" + _acmb()[4:]),
            ("header", _acmb()[:-1]),
            ("surface flags", mutated(16, struct.pack("<I", 0x08000314))),
            ("surface flags", mutated(16, struct.pack("<I", 0x310))),
            ("surface flags", mutated(16, struct.pack("<I", 0x317))),
            ("dependencies", mutated(20, struct.pack("<I", 0x07000002))),
            ("dependencies", mutated(24, struct.pack("<I", 0x03000003))),
            ("blend mode", mutated(44, struct.pack("<I", 4))),
            ("texture flags", mutated(48, struct.pack("<I", 0))),
            ("reserved bytes", mutated(52, b"\x01")),
            ("non-finite", mutated(32, struct.pack("<f", float("nan")))),
        ))
        solid = bytearray(_acmb(blend_mode=0))
        struct.pack_into("<I", solid, 16, 1)
        struct.pack_into("<I", solid, 48, 0)
        cases.append(("dependencies", bytes(solid)))
        for diagnostic, payload in cases:
            with self.subTest(diagnostic=diagnostic):
                data = _archive_bytes([(5, 0x08000001, 0, payload)])
                with self.assertRaisesRegex(ArchiveError, diagnostic):
                    validate_archive(self.write(data))

    def test_high_bit_texture_variant_sorts_and_validates(self) -> None:
        data = _archive_bytes([
            (1, 0x06000001, 0x84000003, _actx_v2()),
            (1, 0x06000001, 0x04000003, _actx_v2()),
        ])
        report = validate_archive(self.write(data))
        self.assertEqual(report.record_count, 2)
        first = ENTRY.unpack_from(data, HEADER_BYTES)
        second = ENTRY.unpack_from(data, HEADER_BYTES + ENTRY_BYTES)
        self.assertEqual((first[3], second[3]), (0x04000003, 0x84000003))

    def test_an_archive_that_shares_records_reads_them_from_its_base(self) -> None:
        fixtures = ROOT / "tests" / "runtime_content" / "fixtures"
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "runtime-shared.accontent"
            path.write_bytes((fixtures / "synthetic-shared.accontent").read_bytes())
            base = Path(directory) / "shared" / "2f94ea4198777039.accontent"
            base.parent.mkdir()
            with self.assertRaisesRegex(ArchiveError, "No such file"):
                validate_archive(path)
            packed = (fixtures / "synthetic-packed.accontent").read_bytes()
            base.write_bytes(packed)
            shared, full = validate_archive(path), validate_archive(base)
            self.assertEqual((shared.record_count, shared.kinds), (full.record_count, full.kinds))
            data_offset = struct.unpack_from("<Q", packed, 48)[0]
            base.write_bytes(packed[:data_offset] + bytes(len(packed) - data_offset))
            with self.assertRaises(ArchiveError):
                validate_archive(path)


if __name__ == "__main__":
    unittest.main()
