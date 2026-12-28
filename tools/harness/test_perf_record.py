"""Offline tests for stack/perf_record.py (#10000): GPU log parsing, CVar/condition fill-in,
alternating old/new/old/new scheduling after a discarded warm-up lap, medians/spreads/deltas,
frame-cap/VSync warnings, out-of-git path refusal, CVar restore, and CLI."""

from __future__ import annotations

import io
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "stack"))

import perf_record as pr  # noqa: E402

SAMPLE_AMD_LOG = """\
LogCsvProfiler: Display: Metadata set : os="Windows 11 (26H2) [10.0.26300.10251] "
LogCsvProfiler: Display: Metadata set : cpu="GenuineIntel|12th Gen Intel(R) Core(TM) i7-12700K"
LogD3D12RHI: Found D3D12 adapter 0: AMD Radeon RX 9070 XT (VendorId: 1002, DeviceId: 7550, SubSysId: 24241458, Revision: 00c0
LogD3D12RHI:   Max supported Feature Level 12_2, shader model 6.7, binding tier 3
LogD3D12RHI:   Adapter has 16191MB of dedicated video memory, 0MB of dedicated system memory, and 48752MB of shared system memory, 1 output[s]
LogD3D12RHI:   Driver Version: AMD Software: Adrenalin Edition 26.12.1 (internal:32.0.32031.5009, unified:32.0.32031.5009)
LogD3D12RHI:      Driver Date: 12-13-2026
LogD3D12RHI: Found D3D12 adapter 1: Microsoft Basic Render Driver (VendorId: 1414, DeviceId: 008c
LogD3D12RHI:   Adapter has 0MB of dedicated video memory, 0MB of dedicated system memory, and 48752MB of shared system memory
LogD3D12RHI: Chosen D3D12 Adapter Id = 0
"""

SAMPLE_NVIDIA_LOG = """\
LogD3D12RHI: Found D3D12 adapter 0: Microsoft Basic Render Driver (VendorId: 1414
LogD3D12RHI:   Adapter has 0MB of dedicated video memory, 0MB of dedicated system memory, and 16000MB of shared system memory
LogD3D12RHI: Found D3D12 adapter 1: NVIDIA GeForce RTX 3080 Ti (VendorId: 10de, DeviceId: 2208
LogD3D12RHI:   Adapter has 12086MB of dedicated video memory, 0MB of dedicated system memory, and 32700MB of shared system memory
LogD3D12RHI:   Driver Version: 576.02 (internal:32.0.15.7602, unified:576.02)
LogD3D12RHI:      Driver Date: 4-16-2026
LogD3D12RHI: Chosen D3D12 Adapter Id = 1
"""


def _make_csv(rows: list[tuple[float, float, float, float, float]]) -> str:
    header = "FrameTime,GameThreadTime,RenderThreadTime,GPUTime,GPU/Basepass"
    body = [f"{ft:.3f},{gt:.3f},{rt:.3f},{gpu:.3f},{bp:.3f}" for ft, gt, rt, gpu, bp in rows]
    return "\n".join([header, *body, header, "[HasHeaderRowAtEnd],1"]) + "\n"


class _FakeBridge:
    """In-memory editor bridge that tracks CVar changes, command order, and writes CSVs."""

    def __init__(self, csv_dir: Path, profiles: dict[str, list[list[tuple[float, float, float, float, float]]]],
                 *, pie_running: bool = True, viewport: tuple[int, int] = (1400, 868),
                 initial_cvars: dict[str, str] | None = None):
        self.csv_dir = csv_dir
        self.profiles = {k: list(v) for k, v in profiles.items()}
        self._pie_running = pie_running
        self.viewport = list(viewport)
        self.cvars: dict[str, str] = {
            "r.ScreenPercentage": "100",
            "r.VSync": "0",
            "t.MaxFPS": "60",
            "ac.FrameRateUncapped": "0",
            "r.GPUCsvStatsEnabled": "0",
            "sg.ViewDistanceQuality": "3",
            "sg.AntiAliasingQuality": "3",
            "sg.ShadowQuality": "3",
            "sg.GlobalIlluminationQuality": "3",
            "sg.ReflectionQuality": "3",
            "sg.PostProcessQuality": "3",
            "sg.TextureQuality": "3",
            "sg.EffectsQuality": "3",
            "sg.FoliageQuality": "3",
            "sg.ShadingQuality": "3",
            "ac.weather.Quality": "3",
            "r.NGX.DLSS.Enable": "0",
            "r.FidelityFX.FSR.Enabled": "0",
            "r.XeSS.Enabled": "0",
            "r.AntiAliasingMethod": "4",
            "ac.Native.CaptureDayPhase": "-1",
            "ac.Native.CaptureDayGroup": "-1",
            "ac.weather.ForceState": "-1",
            "ac.weather.Enabled": "1",
            "r.VolumetricCloud": "1",
            "ac.Clouds": "1",
            "ac.weather.SkyDriftAmplitude": "0.5",
            "ac.weather.CloudShadows": "1",
            "ac.weather.ForceWindStrength": "-1",
            "ac.CameraFOV": "90",
        }
        if initial_cvars:
            self.cvars.update(initial_cvars)
        self.history: list[str] = []
        self._active_side = "old"
        self._pending_file: str | None = None

    def is_pie_running(self) -> bool:
        return self._pie_running

    def call_mcp_tool(self, name: str, arguments: dict | None = None, timeout: float | None = None):
        if name == "ac_ui" and (arguments or {}).get("action") == "list":
            return {"viewport_px": self.viewport}
        return {}

    def exec_console(self, command: str):
        self.history.append(command)
        if command == "ac.Look":
            return {"returnValue": "AC_LOOK look=Remastered families=2,2,2,2,2,2,2,2 transition=idle"}
        if command == "ac.Cine.Bookmark":
            return {"returnValue": 'AC_CINE_BOOKMARK {"name":"bookmark","fov_degrees":90}'}
        if command.startswith("mode "):
            self._active_side = command.split(" ", 1)[1].strip()
            return {"returnValue": "ok"}
        if command.startswith("csvprofile startfile="):
            self._pending_file = command.split("=", 1)[1].strip()
            return {"returnValue": "ok"}
        if command == "csvprofile stop" and self._pending_file:
            queue = self.profiles[self._active_side]
            rows = queue.pop(0) if len(queue) > 1 else queue[0]
            self.csv_dir.mkdir(parents=True, exist_ok=True)
            (self.csv_dir / self._pending_file).write_text(_make_csv(rows), encoding="utf-8")
            self._pending_file = None
            return {"returnValue": "ok"}
        parts = command.split(None, 1)
        if len(parts) == 1 and parts[0] in self.cvars:
            return {"returnValue": f'{parts[0]} = "{self.cvars[parts[0]]}"'}
        if len(parts) == 2 and parts[0] in self.cvars:
            self.cvars[parts[0]] = parts[1]
            return {"returnValue": "ok"}
        return {"returnValue": ""}


class PerfRecordUnitTests(unittest.TestCase):
    def test_parses_chosen_adapter_from_amd_and_nvidia_game_logs(self):
        amd = pr.parse_game_log_gpu(SAMPLE_AMD_LOG)
        self.assertEqual(amd["gpu"]["adapter"], "AMD Radeon RX 9070 XT")
        self.assertEqual(amd["gpu"]["dedicated_video_memory_mb"], 16191)
        self.assertEqual(amd["gpu"]["driver_version"], "AMD Software: Adrenalin Edition 26.12.1")
        self.assertEqual(amd["gpu"]["driver_internal"], "32.0.32031.5009")
        self.assertEqual(amd["gpu"]["driver_date"], "12-13-2026")
        self.assertIn("12700K", amd["log_metadata"]["cpu"])

        nv = pr.parse_game_log_gpu(SAMPLE_NVIDIA_LOG)
        self.assertEqual(nv["gpu"]["adapter"], "NVIDIA GeForce RTX 3080 Ti")
        self.assertEqual(nv["gpu"]["dedicated_video_memory_mb"], 12086)
        self.assertEqual(nv["gpu"]["driver_version"], "576.02")

        preflight = pr.parse_game_log_gpu(
            "LogMattekarGpuPreflight: GPU: adapter='NVIDIA GeForce RTX 5070 Ti' vendor=0x10de driver=32.0.15.7602\n"
            "LogMattekarGpuPreflight: GPU: adapter='Intel(R) UHD Graphics 770' vendor=0x8086 driver=31.0.101.5186\n"
            "LogMattekarGpuPreflight: Display: GPU check passed: NVIDIA GeForce RTX 5070 Ti\n"
        )
        self.assertEqual(preflight["gpu"]["adapter"], "NVIDIA GeForce RTX 5070 Ti")
        self.assertEqual(preflight["gpu"]["driver_internal"], "32.0.15.7602")

        # Without an explicit chosen-adapter preflight line, do not guess the last logged adapter.
        ambiguous = pr.parse_game_log_gpu(
            "LogMattekarGpuPreflight: GPU: adapter='NVIDIA GeForce RTX 5070 Ti' vendor=0x10de driver=32.0.15.7602\n"
            "LogMattekarGpuPreflight: GPU: adapter='Intel(R) UHD Graphics 770' vendor=0x8086 driver=31.0.101.5186\n"
        )
        self.assertIsNone(ambiguous["gpu"]["adapter"])

    def test_infers_tier_and_upscaler(self):
        ultra = pr.infer_quality_tier({c: "3" for c in pr.SCALABILITY_CVARS}, weather_quality="3", look="Remastered")
        self.assertEqual(ultra["name"], "Ultra")
        mixed = pr.infer_quality_tier({"sg.ShadowQuality": "2", "sg.FoliageQuality": "3"})
        self.assertEqual(mixed["name"], "Custom")

        fsr = pr.infer_upscaler({"r.FidelityFX.FSR.Enabled": "1", "r.FidelityFX.FSR.QualityMode": "1",
                                 "r.FidelityFX.FI.Enabled": "1", "r.AntiAliasingMethod": "4"})
        self.assertEqual(fsr["active"], "FSR (mode 1)")
        self.assertEqual(fsr["frame_generation"], "FSR-FI")

        tsr = pr.infer_upscaler({"r.NGX.DLSS.Enable": "0", "r.FidelityFX.FSR.Enabled": "0",
                                 "r.AntiAliasingMethod": "4"})
        self.assertEqual(tsr["active"], "TSR")
        self.assertEqual(tsr["frame_generation"], "Off")

        aa_off = pr.infer_upscaler({"r.FidelityFX.FSR.Enabled": "1", "r.AntiAliasingMethod": "0"})
        self.assertEqual(aa_off["active"], "None (AA off; FSR CVar=1)")

    def test_warns_when_frametime_is_capped_at_60hz_while_gpu_is_lower(self):
        capped_rows = [(16.667, 2.1, 1.8, 5.79, 2.47) for _ in range(30)]
        cols = pr.parse_csv(_make_csv(capped_rows))
        stats = pr.summarize_csv_columns(cols)
        runs = [{
            "lap": 1, "side": "old", "stats": stats,
            "_frame_values": [r[0] for r in capped_rows],
        }]
        warnings = pr.detect_frame_cap(runs, {"vsync": 0, "max_fps": 0.0})
        self.assertTrue(any("16.667" in w and "GPUTime" in w for w in warnings), warnings)

        # Uncapped GPU-bound run at 16.67 ms must NOT falsely warn.
        uncapped_rows = [(16.70 + (i % 3) * 0.05, 2.2, 1.9, 16.55 + (i % 3) * 0.05, 8.4) for i in range(30)]
        uncapped_stats = pr.summarize_csv_columns(pr.parse_csv(_make_csv(uncapped_rows)))
        clean_warnings = pr.detect_frame_cap(
            [{"lap": 1, "side": "old", "stats": uncapped_stats, "_frame_values": [r[0] for r in uncapped_rows]}],
            {"vsync": 0, "max_fps": 0.0},
        )
        self.assertEqual(clean_warnings, [])

        # Explicit VSync=1 warns even before looking at frame clusters.
        vsync_warnings = pr.detect_frame_cap([], {"vsync": 1, "max_fps": 0.0})
        self.assertTrue(any("VSync" in w for w in vsync_warnings), vsync_warnings)

    def test_refuses_tracked_repo_output_folder_and_allows_out_and_scratch(self):
        with self.assertRaisesRegex(pr.PerfRecordError, "tracked repository"):
            pr.validate_out_dir(ROOT / "docs" / "records", repo=ROOT)
        self.assertEqual(pr.validate_out_dir(ROOT / "out" / "perf-records" / "x", repo=ROOT),
                         (ROOT / "out" / "perf-records" / "x").resolve())
        with tempfile.TemporaryDirectory() as external:
            self.assertEqual(pr.validate_out_dir(Path(external) / "rec", repo=ROOT),
                             (Path(external) / "rec").resolve())

    def test_measure_perf_runs_warmup_then_old_new_old_new_fills_record_and_restores_cvars(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            csv_dir = root / "csv"
            out_dir = root / "records" / "test_ab"
            log_file = root / "Mattekar.log"
            log_file.write_text(SAMPLE_AMD_LOG, encoding="utf-8")

            # Warmup (discarded: artificially high), then lap 1 and lap 2 per side.
            profiles = {
                "full": [
                    [(50.0, 4.0, 3.0, 48.0, 30.0)] * 10,  # warmup (must be discarded!)
                    [(6.00, 2.0, 1.8, 5.78, 2.47)] * 20,  # lap 1
                    [(6.04, 2.0, 1.8, 5.80, 2.49)] * 20,  # lap 2
                ],
                "quiet": [
                    [(45.0, 4.0, 3.0, 43.0, 25.0)] * 10,  # warmup (must be discarded!)
                    [(4.95, 2.0, 1.8, 4.74, 1.42)] * 20,  # lap 1
                    [(4.97, 2.0, 1.8, 4.76, 1.44)] * 20,  # lap 2
                ],
            }
            bridge = _FakeBridge(csv_dir, profiles, viewport=(1400, 868))

            with mock.patch("perf_record.time.sleep", return_value=None):
                result = pr.measure_perf(
                    "mode full",
                    "mode quiet",
                    old_label="full",
                    new_label="quiet",
                    name="mhoire",
                    out_dir=out_dir,
                    seconds=0.1,
                    settle_s=0.0,
                    warmup_seconds=0.1,
                    warmup_settle_s=0.0,
                    laps=2,
                    screen_percentage=200,
                    log_path=log_file,
                    bridge=bridge,
                    csv_dir=csv_dir,
                )

            self.assertTrue(result["ok"])
            self.assertEqual(result["restore_errors"], [])
            record_path = Path(result["record_path"])
            self.assertTrue(record_path.is_file())
            record = json.loads(record_path.read_text(encoding="ascii"))

            # Order: warmup full, warmup quiet, lap1 full, lap1 quiet, lap2 full, lap2 quiet.
            switches = [cmd for cmd in bridge.history if cmd.startswith("mode ")]
            self.assertEqual(switches, ["mode full", "mode quiet", "mode full", "mode quiet", "mode full", "mode quiet"])

            # Warm-up spike (48/43 ms) must not enter measured medians.
            self.assertEqual(record["sides"]["full"]["GPUTime"]["runs_ms"], [5.78, 5.8])
            self.assertEqual(record["sides"]["full"]["GPUTime"]["median_ms"], 5.79)
            self.assertEqual(record["sides"]["full"]["GPUTime"]["spread_ms"], 0.02)
            self.assertEqual(record["sides"]["quiet"]["GPU/Basepass"]["median_ms"], 1.43)
            self.assertEqual(record["delta"]["GPU/Basepass"]["delta_ms"], -1.05)

            # Conditions auto-filled from game + log.
            cond = record["conditions"]
            self.assertEqual(cond["gpu"]["adapter"], "AMD Radeon RX 9070 XT")
            self.assertEqual(cond["gpu"]["dedicated_video_memory_mb"], 16191)
            self.assertEqual(cond["resolution"]["viewport_px"], [1400, 868])
            self.assertEqual(cond["resolution"]["screen_percentage"], 200.0)
            self.assertEqual(cond["resolution"]["render_px"], [2800, 1736])
            self.assertEqual(cond["tier"]["name"], "Ultra")
            self.assertEqual(cond["tier"]["look"], "Remastered")
            self.assertEqual(cond["camera"]["bookmark"], {"name": "bookmark", "fov_degrees": 90})
            self.assertEqual(cond["upscaler"]["active"], "TSR")
            self.assertEqual(cond["held"]["time"]["day_phase"], 0.5625)
            self.assertEqual(cond["held"]["clouds"]["volumetric_cloud"], 0)
            self.assertEqual(cond["held"]["clouds"]["ac_clouds"], 0)
            self.assertEqual(cond["held"]["cloud_shadows"]["enabled"], 0)
            self.assertEqual(cond["held"]["wind"]["force_strength"], 0.0)
            self.assertEqual(
                set(cond["git"]),
                {"commit", "short_commit", "branch", "clean", "dirty_count"},
            )
            head_probe = subprocess.run(
                ["git", "-C", str(ROOT), "rev-parse", "HEAD"],
                stdin=subprocess.DEVNULL,
                capture_output=True,
                text=True,
                timeout=15,
            )
            if head_probe.returncode == 0 and head_probe.stdout.strip():
                self.assertEqual(cond["git"]["commit"], head_probe.stdout.strip())
            else:
                self.assertIsNone(cond["git"]["commit"])

            # CVars restored to initial values after measurement.
            self.assertEqual(bridge.cvars["r.ScreenPercentage"], "100")
            self.assertEqual(bridge.cvars["t.MaxFPS"], "60")
            self.assertEqual(bridge.cvars["r.VolumetricCloud"], "1")
            self.assertEqual(bridge.cvars["ac.Clouds"], "1")
            self.assertEqual(bridge.cvars["ac.weather.CloudShadows"], "1")

    def test_cvar_flips_are_restored_and_unreadable_cvars_fail_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            csv_dir = root / "csv"
            log_file = root / "Mattekar.log"
            log_file.write_text(SAMPLE_AMD_LOG, encoding="utf-8")

            rows = [(6.0, 2.0, 1.8, 5.8, 2.4)] * 10
            bridge = _FakeBridge(
                csv_dir, {"old": [rows], "new": [rows]},
                initial_cvars={"ac.TestToggle": "0"},
            )
            with mock.patch("perf_record.time.sleep", return_value=None):
                result = pr.measure_perf(
                    "ac.TestToggle 0",
                    "ac.TestToggle 1",
                    out_dir=root / "rec",
                    seconds=0.1,
                    settle_s=0.0,
                    warmup_seconds=0.1,
                    warmup_settle_s=0.0,
                    log_path=log_file,
                    bridge=bridge,
                    csv_dir=csv_dir,
                )
            self.assertTrue(result["ok"])
            self.assertEqual(bridge.cvars["ac.TestToggle"], "0")

            # Unreadable CVar in cvars or direct CVar flip must fail closed rather than apply unsnapshotted.
            with self.assertRaisesRegex(pr.PerfRecordError, "could not read current value"):
                pr.measure_perf(
                    "ac.TestToggle 0",
                    "ac.TestToggle 1",
                    cvars={"ac.DoesNotExist": "1"},
                    out_dir=root / "rec2",
                    seconds=0.1,
                    settle_s=0.0,
                    warmup_seconds=0.1,
                    warmup_settle_s=0.0,
                    log_path=log_file,
                    bridge=bridge,
                    csv_dir=csv_dir,
                )
            with self.assertRaisesRegex(pr.PerfRecordError, "could not read current value"):
                pr.measure_perf(
                    "ac.UnknownFlip 0",
                    "ac.UnknownFlip 1",
                    out_dir=root / "rec3",
                    seconds=0.1,
                    settle_s=0.0,
                    warmup_seconds=0.1,
                    warmup_settle_s=0.0,
                    log_path=log_file,
                    bridge=bridge,
                    csv_dir=csv_dir,
                )

    def test_restore_failure_returns_ok_false_and_keeps_record(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            csv_dir = root / "csv"
            log_file = root / "Mattekar.log"
            log_file.write_text(SAMPLE_AMD_LOG, encoding="utf-8")

            rows = [(6.0, 2.0, 1.8, 5.8, 2.4)] * 10
            bridge = _FakeBridge(csv_dir, {"old": [rows], "new": [rows]})
            orig_exec = bridge.exec_console

            def flaky_teardown(command: str):
                if command == "fail_teardown":
                    raise RuntimeError("bridge dropped")
                return orig_exec(command)

            bridge.exec_console = flaky_teardown
            with mock.patch("perf_record.time.sleep", return_value=None):
                result = pr.measure_perf(
                    "mode old",
                    "mode new",
                    teardown=["fail_teardown"],
                    out_dir=root / "rec",
                    seconds=0.1,
                    settle_s=0.0,
                    warmup_seconds=0.1,
                    warmup_settle_s=0.0,
                    log_path=log_file,
                    bridge=bridge,
                    csv_dir=csv_dir,
                )
            self.assertFalse(result["ok"])
            self.assertIn("fail_teardown", result["error"])
            self.assertTrue(Path(result["record_path"]).is_file())

    def test_refuses_when_pie_not_running_or_invalid_args(self):
        with tempfile.TemporaryDirectory() as tmp:
            bridge = _FakeBridge(Path(tmp), {}, pie_running=False)
            with self.assertRaisesRegex(pr.PerfRecordError, "PIE is not running"):
                pr.measure_perf("a", "b", out_dir=Path(tmp) / "out", bridge=bridge, csv_dir=Path(tmp))
        with self.assertRaisesRegex(pr.PerfRecordError, "laps must be between 2"):
            pr.measure_perf("a", "b", laps=1)
        with self.assertRaisesRegex(pr.PerfRecordError, "must differ"):
            pr.measure_perf("a", "b", old_label="same", new_label="same")

    def test_cli_fails_cleanly_on_refusal(self):
        stderr = io.StringIO()
        with mock.patch("sys.stderr", stderr):
            rc = pr.main(["--old", "a", "--new", "b", "--laps", "1"])
        self.assertEqual(rc, 1)
        self.assertIn("laps must be between 2", stderr.getvalue())


if __name__ == "__main__":
    unittest.main()
