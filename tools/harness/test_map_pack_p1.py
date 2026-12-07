"""Offline contract tests for ADR 0026 P1A map-pack generation."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
from unittest import mock


REPO = Path(__file__).resolve().parents[2]
MAP_TOOLS = REPO / "tools" / "map"
sys.path.insert(0, str(MAP_TOOLS))

from make_synthetic_fixture import write_sources  # noqa: E402
from map_pack import (COMPONENTS, INVALID_ARTIFACT_EXIT_CODE, MAX_IDENTITY_BYTES, PACK_FORMAT,
                       PACK_HEADER, PACK_HEADER_BYTES, PACK_MAGIC,
                       TRANSIENT_IO_EXIT_CODE, MapPackError, _main, build_pack,
                       inspect_sources, validate_pack)  # noqa: E402


class MapPackP1Tests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.source = self.root / "source"
        write_sources(self.source)

    def tearDown(self) -> None:
        self.temp.cleanup()

    def build(self, name: str = "test") -> tuple[Path, Path]:
        pack = self.root / f"{name}.acmap"
        identity = self.root / f"{name}.identity.json"
        build_pack(self.source, pack, identity)
        return pack, identity

    def test_build_is_byte_deterministic_and_deep_validates(self) -> None:
        pack_a, identity_a = self.build("a")
        pack_b, identity_b = self.build("b")
        self.assertEqual(pack_a.read_bytes(), pack_b.read_bytes())
        result = validate_pack(pack_a, identity_a)
        self.assertTrue(result["deep_validation"])
        self.assertEqual(result["manifest"]["source_identity"]["sha256"],
                         inspect_sources(self.source)["sha256"])
        identity_a_value = json.loads(identity_a.read_text(encoding="ascii"))
        identity_b_value = json.loads(identity_b.read_text(encoding="ascii"))
        identity_a_value["pack"]["filename"] = "same.acmap"
        identity_b_value["pack"]["filename"] = "same.acmap"
        self.assertEqual(identity_a_value, identity_b_value)

    def test_committed_fixture_is_reproducible(self) -> None:
        fixture = REPO / "tests" / "fixtures" / "map"
        regenerated = self.root / "regenerated"
        write_sources(regenerated)
        pack = regenerated / "synthetic.acmap"
        identity = regenerated / "synthetic.identity.json"
        build_pack(regenerated, pack, identity)
        self.assertEqual((fixture / "synthetic.acmap").read_bytes(), pack.read_bytes())
        self.assertEqual((fixture / "synthetic.identity.json").read_bytes(), identity.read_bytes())

    def test_expected_source_fails_closed_on_same_size_mutation(self) -> None:
        expected = inspect_sources(self.source)
        expected_path = self.root / "expected.json"
        expected_path.write_text(json.dumps(expected), encoding="ascii")
        control = self.source / "terrain_control.bin"
        payload = bytearray(control.read_bytes())
        payload[14 + 4] ^= 0x01
        control.write_bytes(payload)
        with self.assertRaisesRegex(MapPackError, "map source identity mismatch"):
            build_pack(self.source, self.root / "bad.acmap", self.root / "bad.json",
                       expected_path)

    def test_expected_source_record_is_self_authenticating(self) -> None:
        expected = inspect_sources(self.source)
        expected["basis"]["record_sets"][0]["record_count"] += 1
        expected_path = self.root / "expected.json"
        expected_path.write_text(json.dumps(expected), encoding="ascii")
        with self.assertRaisesRegex(MapPackError, "basis SHA-256 mismatch"):
            build_pack(self.source, self.root / "bad.acmap", self.root / "bad.json",
                       expected_path)

    def test_manifest_corruption_and_truncation_are_rejected(self) -> None:
        pack, identity = self.build()
        corrupt = self.root / "corrupt.acmap"
        payload = bytearray(pack.read_bytes())
        payload[64] ^= 0x01
        corrupt.write_bytes(payload)
        with self.assertRaisesRegex(MapPackError, "manifest SHA-256"):
            validate_pack(corrupt)
        truncated = self.root / "truncated.acmap"
        truncated.write_bytes(pack.read_bytes()[:-1])
        with self.assertRaisesRegex(MapPackError, "header length"):
            validate_pack(truncated, identity)

    def test_component_corruption_is_rejected_before_decode(self) -> None:
        pack, _identity = self.build()
        corrupt = self.root / "component-corrupt.acmap"
        shutil.copyfile(pack, corrupt)
        payload = bytearray(corrupt.read_bytes())
        payload[-1] ^= 0x80
        corrupt.write_bytes(payload)
        with self.assertRaisesRegex(MapPackError, "SHA-256 mismatch"):
            validate_pack(corrupt)

    def test_identity_binds_exact_pack_bytes(self) -> None:
        pack, identity = self.build()
        record = json.loads(identity.read_text(encoding="ascii"))
        self.assertEqual(record["pack"]["bytes"], pack.stat().st_size)
        self.assertEqual(record["pack"]["sha256"], hashlib.sha256(pack.read_bytes()).hexdigest())

    def test_identity_source_metadata_cannot_diverge_from_pack(self) -> None:
        pack, identity = self.build()
        record = json.loads(identity.read_text(encoding="ascii"))
        record["source_identity"]["world"]["placement_count"] += 1
        identity.write_text(json.dumps(record), encoding="ascii")
        with self.assertRaisesRegex(MapPackError, "source record does not match"):
            validate_pack(pack, identity)

    def test_identity_format_cannot_diverge_from_pack(self) -> None:
        pack, identity = self.build()
        record = json.loads(identity.read_text(encoding="ascii"))
        record["pack"]["format"] = 999
        identity.write_text(json.dumps(record), encoding="ascii")
        with self.assertRaisesRegex(MapPackError, "format mismatch"):
            validate_pack(pack, identity, deep=False)

    def test_untrusted_json_is_bounded_and_recursion_fails_closed(self) -> None:
        nested = b"[" * 20_000 + b"0" + b"]" * 20_000
        pack = self.root / "nested.acmap"
        pack.write_bytes(PACK_HEADER.pack(
            PACK_MAGIC, PACK_FORMAT, PACK_HEADER_BYTES, len(nested), len(COMPONENTS), 0,
            PACK_HEADER_BYTES + len(nested), hashlib.sha256(nested).digest()) + nested)
        with self.assertRaisesRegex(MapPackError, "manifest JSON invalid"):
            validate_pack(pack)

        valid_pack, identity = self.build("bounded")
        identity.write_bytes(b" " * (MAX_IDENTITY_BYTES + 1))
        with self.assertRaisesRegex(MapPackError, "exceeds"):
            validate_pack(valid_pack, identity, deep=False)

        # The expected production source re-encodes its whole basis for the digest, unchecked
        # keys included. Python 3.12 fails to parse this nesting; 3.15 parses it, and the
        # canonical encode must then fail as a validation error, not a RecursionError (#5278).
        expected_path = self.root / "expected.json"
        expected_text = json.dumps(inspect_sources(self.source)).encode("ascii")
        self.assertIn(b'"basis": {', expected_text)
        expected_path.write_bytes(expected_text.replace(
            b'"basis": {', b'"basis": {"aaa_extra": ' + nested + b", ", 1))
        with self.assertRaises(MapPackError):
            build_pack(self.source, self.root / "nested-source.acmap",
                       self.root / "nested-source.json", expected_path)

    def test_wrong_source_dimensions_preserve_last_good_pair(self) -> None:
        pack, identity = self.build("stable")
        original_pack = pack.read_bytes()
        original_identity = identity.read_bytes()
        world = self.source / "terrain_world.bin"
        payload = bytearray(world.read_bytes())
        struct.pack_into("<f", payload, 10, 12.0)
        world.write_bytes(payload)
        with self.assertRaisesRegex(MapPackError, "invalid dimensions"):
            build_pack(self.source, pack, identity)
        self.assertEqual(original_pack, pack.read_bytes())
        self.assertEqual(original_identity, identity.read_bytes())

    def test_pair_publish_failure_rolls_back_both_outputs(self) -> None:
        pack, identity = self.build("rollback")
        original_pack = pack.read_bytes()
        original_identity = identity.read_bytes()
        control = self.source / "terrain_control.bin"
        payload = bytearray(control.read_bytes())
        payload[14 + 4] ^= 0x01
        control.write_bytes(payload)
        real_replace = __import__("os").replace
        publish_calls = 0

        def fail_identity_publish(source, destination):
            nonlocal publish_calls
            if Path(destination) in (pack, identity):
                publish_calls += 1
                if publish_calls == 2:
                    raise OSError("injected identity publish failure")
            return real_replace(source, destination)

        with mock.patch("map_pack.os.replace", side_effect=fail_identity_publish):
            with self.assertRaisesRegex(MapPackError, "cannot publish"):
                build_pack(self.source, pack, identity)
        self.assertEqual(original_pack, pack.read_bytes())
        self.assertEqual(original_identity, identity.read_bytes())

    def test_control_stream_with_trailing_bytes_is_rejected(self) -> None:
        control = self.source / "terrain_control.bin"
        payload = bytearray(control.read_bytes())
        entry = 14 + 3 * 20
        compressed_bytes = struct.unpack_from("<I", payload, entry + 8)[0]
        struct.pack_into("<I", payload, entry + 8, compressed_bytes + 1)
        payload.append(0x58)
        control.write_bytes(payload)
        with self.assertRaisesRegex(MapPackError, "decoded"):
            build_pack(self.source, self.root / "bad.acmap", self.root / "bad.json")

    def test_unreferenced_component_bytes_are_rejected(self) -> None:
        control = self.source / "terrain_control.bin"
        control.write_bytes(control.read_bytes() + b"x")
        with self.assertRaisesRegex(MapPackError, "trailing bytes"):
            inspect_sources(self.source)

        write_sources(self.source)
        placements = self.source / "landblock_objects.bin"
        placements.write_bytes(placements.read_bytes() + b"x")
        with self.assertRaisesRegex(MapPackError, "trailing bytes"):
            inspect_sources(self.source)

    def write_footprints(self, records: list[tuple[int, list[tuple[int, int]]]],
                         trailing: bytes = b"") -> None:
        payload = bytearray(struct.pack("<4sII", b"ACMF", 1, len(records)))
        for model_id, vertices in records:
            payload += struct.pack("<IH", model_id, len(vertices))
            for x, y in vertices:
                payload += struct.pack("<hh", x, y)
        (self.source / "building_footprints.bin").write_bytes(bytes(payload) + trailing)

    def test_footprints_enter_the_source_identity(self) -> None:
        square = [(-16, -16), (16, -16), (16, 16), (-16, 16)]
        self.write_footprints([(0x01000005, square), (0x02000001, square)])
        before = inspect_sources(self.source)
        footprints = before["basis"]["record_sets"][3]
        self.assertEqual("building-model-footprints", footprints["domain"])
        self.assertEqual(2, footprints["record_count"])
        expected = hashlib.sha256(b"ACMF-NORMALIZED-RECORDS-V1" + bytes(1))
        for model_id in (0x01000005, 0x02000001):
            record = struct.pack("<H", 4) + b"".join(struct.pack("<hh", x, y) for x, y in square)
            expected.update(struct.pack("<II", model_id, len(record)) + record)
        self.assertEqual(expected.hexdigest(), footprints["sha256"])
        self.write_footprints([(0x01000005, square), (0x02000001, square[1:] + square[:1])])
        self.assertNotEqual(before["sha256"], inspect_sources(self.source)["sha256"])

    def test_invalid_footprints_are_rejected(self) -> None:
        triangle = [(0, 0), (16, 0), (0, 16)]
        cases = {
            "unique and sorted": ([(0x02000002, triangle), (0x02000001, triangle)], b""),
            "repeated": ([(0x02000001, triangle), (0x02000001, triangle)], b""),
            "vertex count": ([(0x02000001, triangle[:2])], b""),
            "neither": ([(0x03000001, triangle)], b""),
            "trailing bytes": ([(0x02000001, triangle)], b"\x00"),
        }
        for message, (records, trailing) in cases.items():
            with self.subTest(message):
                self.write_footprints(records, trailing)
                pattern = "unique and sorted" if message == "repeated" else message
                with self.assertRaisesRegex(MapPackError, pattern):
                    inspect_sources(self.source)
        self.write_footprints([(0x02000001, [(0, 0)] * 33)])
        with self.assertRaisesRegex(MapPackError, "vertex count"):
            inspect_sources(self.source)
        self.write_footprints([(0x02000001, triangle)])
        footprints = self.source / "building_footprints.bin"
        footprints.write_bytes(footprints.read_bytes()[:-1])
        with self.assertRaisesRegex(MapPackError, "truncated"):
            inspect_sources(self.source)

    def test_cli_distinguishes_invalid_bytes_from_transient_io(self) -> None:
        argv = ["map_pack.py", "validate", str(self.root / "pack.acmap")]
        with mock.patch.object(sys, "argv", argv), \
                mock.patch("map_pack.validate_pack", side_effect=MapPackError("bad bytes")):
            with self.assertRaises(SystemExit) as invalid:
                _main()
        self.assertEqual(invalid.exception.code, INVALID_ARTIFACT_EXIT_CODE)

        with mock.patch.object(sys, "argv", argv), \
                mock.patch("map_pack.validate_pack", side_effect=OSError("disk unavailable")):
            with self.assertRaises(SystemExit) as transient:
                _main()
        self.assertEqual(transient.exception.code, TRANSIENT_IO_EXIT_CODE)

        with mock.patch.object(sys, "argv", argv), \
                mock.patch("map_pack.validate_pack", side_effect=RuntimeError("bug")):
            with self.assertRaisesRegex(RuntimeError, "bug"):
                _main()


if __name__ == "__main__":
    unittest.main()
