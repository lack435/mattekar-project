#!/usr/bin/env python3
"""Offline tests for paired lighting visual metrics and fail-closed reports."""
import json
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

from tools.lighting import visual_report


def _png_chunk(kind, data):
    body = kind + data
    return (struct.pack(">I", len(data)) + body +
            struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF))


def _write_rgb_png(path, width, height, pixels, filters=None):
    filters = filters or [0] * height
    rows = bytearray()
    previous = bytes(width * 3)
    for y in range(height):
        filter_type = filters[y]
        rows.append(filter_type)
        raw = bytes(channel for pixel in pixels[y * width:(y + 1) * width]
                    for channel in pixel)
        encoded = bytearray(len(raw))
        for index, value in enumerate(raw):
            left = raw[index - 3] if index >= 3 else 0
            up = previous[index]
            upper_left = previous[index - 3] if index >= 3 else 0
            if filter_type == 0:
                predictor = 0
            elif filter_type == 1:
                predictor = left
            elif filter_type == 2:
                predictor = up
            elif filter_type == 3:
                predictor = (left + up) // 2
            else:
                predictor = visual_report._paeth(left, up, upper_left)
            encoded[index] = (value - predictor) & 0xFF
        rows.extend(encoded)
        previous = raw
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n" +
        _png_chunk(b"IHDR", header) +
        _png_chunk(b"IDAT", zlib.compress(rows)) +
        _png_chunk(b"IEND", b""))


class LightingVisualReportTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.ac = self.root / "ac"
        self.ue = self.root / "ue"
        self.meta = self.root / "metadata"
        self.ac.mkdir()
        self.ue.mkdir()
        self.meta.mkdir()
        self.scenes = self.root / "scenes.json"
        self.scenes.write_text(json.dumps({
            "schema_version": 1,
            "render_fixed": {"resolution": [2, 1]},
            "scenes": [{"id": "test_scene", "capture_name": "test_scene",
                        "intent": "test intent"}]
        }), encoding="utf-8")

    def tearDown(self):
        self.temp.cleanup()

    def _write_complete(self):
        _write_rgb_png(self.ac / "test_scene.png", 2, 1,
                       [(0, 0, 0), (0, 0, 0)])
        _write_rgb_png(self.ue / "test_scene.png", 2, 1,
                       [(255, 255, 255), (128, 128, 128)])
        (self.meta / "test_scene.json").write_text(json.dumps({
            "scene_id": "test_scene", "captured_at_utc": "2026-07-18T00:00:00Z",
            "player": {}, "lighting": {}, "mattekar": {}
        }), encoding="utf-8")

    def test_metrics_report_readability_and_clipping(self):
        self._write_complete()
        ok, report = visual_report.build_report(self.scenes, self.ac, self.ue, self.meta)
        self.assertTrue(ok)
        row = report["scenes"][0]
        self.assertEqual(row["acclient"]["deep_shadow_fraction"], 1.0)
        self.assertEqual(row["mattekar"]["clipped_channel_fraction"], 0.5)
        self.assertGreater(row["comparison"]["mean_luma_delta"], 0)
        self.assertIn("test_scene", visual_report.markdown_report(report))

    def test_missing_artifacts_fail_closed(self):
        ok, report = visual_report.build_report(self.scenes, self.ac, self.ue, self.meta)
        self.assertFalse(ok)
        row = report["scenes"][0]
        self.assertEqual(row["status"], "INCOMPLETE")
        self.assertEqual(len(row["errors"]), 3)

    def test_normalized_crop_excludes_ui_edges(self):
        pixels = [(255, 255, 255)] * 16
        for x in (1, 2):
            for y in (1, 2):
                pixels[y * 4 + x] = (0, 0, 0)
        path = self.root / "crop.png"
        _write_rgb_png(path, 4, 4, pixels)
        metrics = visual_report.image_metrics(path, [0.25, 0.25, 0.75, 0.75])
        self.assertEqual(metrics["source_width"], 4)
        self.assertEqual(metrics["analysis_crop_pixels"], [1, 1, 3, 3])
        self.assertEqual(metrics["width"], 2)
        self.assertEqual(metrics["deep_shadow_fraction"], 1.0)

    def test_metadata_scene_mismatch_fails(self):
        self._write_complete()
        data = json.loads((self.meta / "test_scene.json").read_text(encoding="utf-8"))
        data["scene_id"] = "wrong"
        (self.meta / "test_scene.json").write_text(json.dumps(data), encoding="utf-8")
        ok, report = visual_report.build_report(self.scenes, self.ac, self.ue, self.meta)
        self.assertFalse(ok)
        self.assertIn("!=", report["scenes"][0]["errors"][0])

    def test_metadata_time_control_must_match_scene(self):
        self._write_complete()
        config = json.loads(self.scenes.read_text(encoding="utf-8"))
        config["scenes"][0]["time_control"] = {
            "method": "client_authored_phase", "phase": 0.5625
        }
        self.scenes.write_text(json.dumps(config), encoding="utf-8")
        ok, report = visual_report.build_report(
            self.scenes, self.ac, self.ue, self.meta)
        self.assertFalse(ok)
        self.assertIn("time_control", report["scenes"][0]["errors"][0])

    def test_png_reader_rejects_corrupt_crc(self):
        path = self.root / "corrupt.png"
        _write_rgb_png(path, 1, 1, [(1, 2, 3)])
        data = bytearray(path.read_bytes())
        data[29] ^= 1
        path.write_bytes(data)
        with self.assertRaisesRegex(ValueError, "corrupt"):
            visual_report.image_metrics(path)

    def test_png_reader_decodes_all_scanline_filters(self):
        pixels = [
            (1, 2, 3), (4, 5, 6),
            (7, 8, 9), (10, 11, 12),
            (13, 14, 15), (16, 17, 18),
            (19, 20, 21), (22, 23, 24),
            (25, 26, 27), (28, 29, 30)
        ]
        path = self.root / "filters.png"
        _write_rgb_png(path, 2, 5, pixels, [0, 1, 2, 3, 4])
        width, height, channels, rows = visual_report._read_png(path)
        self.assertEqual((width, height, channels), (2, 5, 3))
        self.assertEqual(b"".join(rows),
                         bytes(channel for pixel in pixels for channel in pixel))


if __name__ == "__main__":
    unittest.main()
