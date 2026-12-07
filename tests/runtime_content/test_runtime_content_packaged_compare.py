import json
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from unittest import mock


ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import runtime_content_packaged_compare as packaged  # noqa: E402
import runtime_content_packaged_gate as runner  # noqa: E402


def _chunk(kind: bytes, data: bytes) -> bytes:
    return (struct.pack(">I", len(data)) + kind + data +
            struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))


def _png(width: int, height: int, rgb: bytes) -> bytes:
    rgba = b"".join(rgb[index:index + 3] + b"\xff"
                    for index in range(0, len(rgb), 3))
    rows = b"".join(b"\0" + rgba[row * width * 4:(row + 1) * width * 4]
                    for row in range(height))
    return (b"\x89PNG\r\n\x1a\n" +
            _chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            _chunk(b"IDAT", zlib.compress(rows)) + _chunk(b"IEND", b""))


class RuntimeContentPackagedCompareTests(unittest.TestCase):
    def setUp(self):
        self.gate = json.loads((pathlib.Path(__file__).with_name(
            "packaged_stress_gate.json")).read_text(encoding="ascii"))
        self.sample = {
            "position": [1.0, 2.0, 3.0],
            "uv": [0.25, 0.75],
            "normal": [0.0, 0.0, 1.0],
            "tangent": [1.0, 0.0, 0.0],
            "tangent_y": [0.0, 1.0, 0.0],
        }

    def test_identical_mesh_samples_pass(self):
        result = packaged._mesh_metrics([self.sample], [dict(self.sample)], self.gate)
        self.assertTrue(result["passed"])
        self.assertEqual(result["matched_cooked_bases"], 1)

    def test_position_mismatch_is_rejected(self):
        changed = dict(self.sample)
        changed["position"] = [1.5, 2.0, 3.0]
        with self.assertRaisesRegex(packaged.PackagedCompareError, "missing cooked"):
            packaged._mesh_metrics([self.sample], [changed], self.gate)

    def test_uv_mismatch_is_rejected(self):
        changed = dict(self.sample)
        changed["uv"] = [0.5, 0.75]
        with self.assertRaisesRegex(packaged.PackagedCompareError, "missing cooked"):
            packaged._mesh_metrics([self.sample], [changed], self.gate)

    def test_flipped_tangent_handedness_fails(self):
        changed = dict(self.sample)
        changed["tangent_y"] = [0.0, -1.0, 0.0]
        result = packaged._mesh_metrics([self.sample], [changed], self.gate)
        self.assertFalse(result["passed"])
        self.assertEqual(result["tangent_handedness_match"], 0.0)

    def test_backface_requires_low_variance_absence(self):
        metrics = {
            "nondegenerate": False,
            "mean_channel_variance": [1.0, 1.0],
            "rgb_mae": 0.0,
            "rgb_rms": 0.0,
            "maximum_channel_error": 0,
        }
        front = {"nondegenerate": True, "mean_channel_variance": [100.0, 100.0]}
        self.assertTrue(packaged._backface_passes(metrics, front, self.gate))
        metrics["nondegenerate"] = True
        self.assertFalse(packaged._backface_passes(metrics, front, self.gate))

    def test_runner_rejects_wrong_contract(self):
        with self.assertRaisesRegex(runner.GateRunError, "contract mismatch"):
            runner._require_contract({"schema": 1, "contract": "wrong"},
                                     runner.GATE_CONTRACT, pathlib.Path("gate.json"))

    def test_runner_timeout_discards_stale_metrics(self):
        with tempfile.TemporaryDirectory() as temporary:
            output = pathlib.Path(temporary)
            stale = output / "runtime_metrics.json"
            stale.write_text('{"passed": true}\n', encoding="ascii")
            with mock.patch.object(
                    runner.subprocess, "run",
                    side_effect=subprocess.TimeoutExpired("Mattekar.exe", 1)):
                with self.assertRaisesRegex(runner.GateRunError, "exceeded 1s"):
                    runner._run_arm(pathlib.Path("Mattekar.exe"), "runtime",
                                    pathlib.Path("archive"), pathlib.Path("manifest"),
                                    pathlib.Path("gate"), output, 1.0)
            self.assertFalse(stale.exists())

    def test_shadow_probe_uses_complete_frame(self):
        width, height = 1280, 720
        baseline = bytearray(width * height * 3)
        changed = bytearray(baseline)
        for pixel in range(1000):
            changed[pixel * 3] = 8
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            shadow = root / "shadow.png"
            no_shadow = root / "no-shadow.png"
            shadow.write_bytes(_png(width, height, changed))
            no_shadow.write_bytes(_png(width, height, baseline))
            result = packaged._shadow_metrics(shadow, no_shadow, self.gate)
        self.assertTrue(result["passed"])
        self.assertGreater(result["changed_pixel_fraction"], 0.001)


if __name__ == "__main__":
    unittest.main()
