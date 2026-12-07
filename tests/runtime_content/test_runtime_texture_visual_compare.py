from __future__ import annotations

import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from runtime_texture_visual_compare import (  # noqa: E402
    VisualCompareError,
    compare,
    decode_png,
)


def _chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(
        ">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def _png(width: int, height: int, rgba: bytes) -> bytes:
    rows = b"".join(b"\0" + rgba[row * width * 4:(row + 1) * width * 4]
                    for row in range(height))
    return (b"\x89PNG\r\n\x1a\n" +
            _chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            _chunk(b"IDAT", zlib.compress(rows)) + _chunk(b"IEND", b""))


class RuntimeTextureVisualCompareTests(unittest.TestCase):
    def test_equal_content_distinct_crops_pass(self) -> None:
        first = bytes((10, 20, 30, 255, 80, 100, 120, 255,
                       150, 170, 190, 255, 220, 230, 240, 255))
        rgba = first + first
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "pair.png"
            path.write_bytes(_png(8, 1, rgba))
            report = compare(path, (0, 0, 4, 1), (4, 0, 4, 1))
            self.assertTrue(report["summary"]["passed"])
            self.assertEqual(report["summary"]["rgb_mae"], 0.0)

    def test_same_crop_rejects(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "pair.png"
            path.write_bytes(_png(1, 1, bytes((1, 2, 3, 255))))
            with self.assertRaisesRegex(VisualCompareError, "distinct"):
                compare(path, (0, 0, 1, 1), (0, 0, 1, 1))

    def test_png_crc_mutation_rejects(self) -> None:
        payload = bytearray(_png(1, 1, bytes((1, 2, 3, 255))))
        payload[-1] ^= 1
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "bad.png"
            path.write_bytes(payload)
            with self.assertRaisesRegex(VisualCompareError, "CRC"):
                decode_png(path)

    def test_out_of_bounds_crop_rejects(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "pair.png"
            path.write_bytes(_png(1, 1, bytes((1, 2, 3, 255))))
            with self.assertRaisesRegex(VisualCompareError, "outside"):
                compare(path, (0, 0, 1, 1), (1, 0, 1, 1))


if __name__ == "__main__":
    unittest.main()
