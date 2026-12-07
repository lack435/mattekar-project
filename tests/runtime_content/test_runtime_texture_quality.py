from __future__ import annotations

import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from runtime_texture_quality import (  # noqa: E402
    Mip,
    QualityError,
    SAMPLE_CONTRACT,
    build_reference_mips,
    decode_actx,
    score_bundle,
    _LINEAR_SCALE,
    _measure,
    _SRGB_TO_LINEAR_Q24,
)


def _actx(width: int, height: int, pixel_format: int, levels: list[bytes], srgb: bool = True) -> bytes:
    dimensions: list[tuple[int, int]] = []
    mip_width, mip_height = width, height
    while True:
        dimensions.append((mip_width, mip_height))
        if (mip_width, mip_height) == (1, 1):
            break
        mip_width = max(1, mip_width // 2)
        mip_height = max(1, mip_height // 2)
    data_offset = 64 + len(dimensions) * 16
    payload = bytearray(data_offset + sum(map(len, levels)))
    payload[:4] = b"ACTX"
    struct.pack_into("<HHIIIIIIIIII", payload, 4, 2, 0, 64, pixel_format,
                     width, height, int(srgb), len(dimensions), 16, 64,
                     data_offset, len(payload) - data_offset)
    cursor = data_offset
    for index, ((mip_width, mip_height), level) in enumerate(zip(dimensions, levels)):
        struct.pack_into("<IIII", payload, 64 + index * 16,
                         mip_width, mip_height, cursor, len(level))
        payload[cursor:cursor + len(level)] = level
        cursor += len(level)
    return bytes(payload)


class RuntimeTextureQualityTests(unittest.TestCase):
    def test_independent_bc1_golden_block_decode(self) -> None:
        block = bytes((0x00, 0xF8, 0x00, 0x00, 0, 0, 0x55, 0x55))
        texture = decode_actx(_actx(4, 4, 2, [block, block, block]))
        base = texture.mips[0].bgra8
        self.assertEqual(base[:8], bytes((0, 0, 255, 255, 0, 0, 255, 255)))
        self.assertEqual(base[8 * 4:8 * 4 + 4], bytes((0, 0, 0, 255)))

    def test_independent_bc3_golden_block_decode(self) -> None:
        block = bytes((
            0xFF, 0x00, 0, 0, 0, 0x49, 0x92, 0x24,
            0x00, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x55, 0x55,
        ))
        texture = decode_actx(_actx(4, 4, 3, [block, block, block]))
        alphas = texture.mips[0].bgra8[3::4]
        self.assertEqual(alphas[:8], bytes((255,) * 8))
        self.assertEqual(alphas[8:], bytes((0,) * 8))

    def test_reference_filter_is_srgb_and_alpha_weighted(self) -> None:
        source = bytes((0, 0, 0, 255, 255, 255, 255, 255))
        mip = build_reference_mips(2, 1, source, srgb=True)[1]
        self.assertEqual(mip.bgra8, bytes((188, 188, 188, 255)))
        transparent_white = bytes((0, 0, 0, 255, 255, 255, 255, 0))
        mip = build_reference_mips(2, 1, transparent_white, srgb=True)[1]
        self.assertEqual(mip.bgra8, bytes((0, 0, 0, 128)))

    def test_checked_in_srgb_table_matches_the_specification(self) -> None:
        self.assertEqual(len(_SRGB_TO_LINEAR_Q24), 256)
        for encoded, actual in enumerate(_SRGB_TO_LINEAR_Q24):
            value = encoded / 255.0
            linear = value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4
            self.assertEqual(actual, int(linear * _LINEAR_SCALE + 0.5))

    def test_integer_reference_is_a_lossless_bgra8_control(self) -> None:
        source = bytes(
            channel
            for pixel in range(15)
            for channel in (pixel * 13 % 256, pixel * 29 % 256,
                            pixel * 47 % 256, pixel * 61 % 256)
        )
        reference = build_reference_mips(3, 5, source, srgb=True)
        payload = _actx(3, 5, 1, [mip.bgra8 for mip in reference])
        decoded = decode_actx(payload)
        metrics = _measure(reference, decoded.mips)
        self.assertEqual(metrics["rgb_unweighted_psnr_db"], 99.0)
        self.assertEqual(metrics["alpha_mae"], 0.0)
        self.assertEqual(metrics["small_mip_alpha_coverage_texel_delta"], 0)

    def test_fully_transparent_rgb_is_excluded_not_perfect(self) -> None:
        mip = Mip(1, 1, bytes((0, 0, 0, 0)))
        metrics = _measure((mip,), (mip,))
        self.assertIsNone(metrics["rgb_alpha_weighted_psnr_db"])
        self.assertEqual(metrics["rgb_unweighted_psnr_db"], 99.0)

    def test_bundle_scores_exact_bgra8_fixture(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            samples = root / "samples"
            samples.mkdir()
            source = bytes((0, 0, 255, 255))
            payload = _actx(1, 1, 1, [source])
            (samples / "source.bgra8").write_bytes(source)
            (samples / "source.actx").write_bytes(payload)
            manifest = {
                "schema": 1,
                "contract": SAMPLE_CONTRACT,
                "scanned_count": 1,
                "failure_count": 0,
                "failures": [],
                "sample_directory": "samples",
                "stratum_count": 1,
                "sample_count": 1,
                "samples": [{
                    "source_id": "0x06000001",
                    "stratum": "fixture/Bgra8/tiny/opaque",
                    "width": 1,
                    "height": 1,
                    "source_format": "fixture",
                    "srgb": True,
                    "pixel_format": "Bgra8",
                    "source_file": "source.bgra8",
                    "source_sha256": hashlib.sha256(source).hexdigest(),
                    "actx_file": "source.actx",
                    "actx_sha256": hashlib.sha256(payload).hexdigest(),
                }],
            }
            path = root / "manifest.json"
            path.write_text(json.dumps(manifest), encoding="ascii")
            report = score_bundle(path)
            self.assertTrue(report["summary"]["passed"])
            self.assertEqual(
                report["summary"]["minimum_rgb_alpha_weighted_psnr_db"], 99.0)
            self.assertEqual(report["summary"]["minimum_rgb_unweighted_psnr_db"], 99.0)

    def test_expected_scan_count_fails_closed(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "manifest.json"
            path.write_text(json.dumps({
                "schema": 1,
                "contract": SAMPLE_CONTRACT,
                "scanned_count": 1,
                "failure_count": 0,
                "failures": [],
                "sample_directory": "samples",
                "stratum_count": 1,
                "sample_count": 1,
                "samples": [{}],
            }), encoding="ascii")
            with self.assertRaisesRegex(QualityError, "required corpus"):
                score_bundle(path, expected_scanned_count=22_978)

    def test_actx_rejects_noncanonical_mip_table(self) -> None:
        payload = bytearray(_actx(1, 1, 1, [bytes(4)]))
        struct.pack_into("<I", payload, 72, 1)
        with self.assertRaisesRegex(QualityError, "mip table"):
            decode_actx(bytes(payload))


if __name__ == "__main__":
    unittest.main()
