"""Guards for tools/cook_log_profile.py -- the cook subphase attributor (3.6/#449).

The fixture strings are copied VERBATIM (checkout paths normalized) from a real successful cook (UAT Log.txt
and Cook-*.txt, 2026-08-05), so these prove the regexes match the exact text UE
and UAT emit -- the marker strings are version-specific and must be pinned to real
output, not guessed.
"""

import importlib.util
import json
import os
import pathlib
import sys
import tempfile
import unittest


REPO = pathlib.Path(__file__).resolve().parents[2]
TOOLS = REPO / "tools"


def load_module():
    sys.path.insert(0, str(TOOLS))
    try:
        spec = importlib.util.spec_from_file_location(
            "cook_log_profile_test", TOOLS / "cook_log_profile.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    finally:
        sys.path.pop(0)


clp = load_module()

# Verbatim excerpts (paths normalized) from the real 2026-08-05 UAT Log.txt.
UAT_LOG = """\
Log started at 8/5/2026 12:19:53 AM (2026-08-05T06:19:53Z)
Build command time: 229.26 s
Reading chunk manifest D:\\src\\mattekar\\ue\\Saved\\Cooked\\Windows\\Mattekar\\Metadata\\ChunkManifest\\pakchunk0.txt which contains 493 entries
Reading chunk manifest D:\\src\\mattekar\\ue\\Saved\\Cooked\\Windows\\Mattekar\\Metadata\\ChunkManifest\\pakchunk1.txt which contains 203643 entries
Running UnrealPak with arguments: "D:\\src\\mattekar\\ue\\Mattekar.uproject" -unattended
Cook command time: 502.40 s
Stage command time: 54.64 s
BUILD SUCCESSFUL
AutomationTool exiting with ExitCode=0 (Success)
"""

# Verbatim excerpts from the real 2026-08-05 Cook-*.txt (cook commandlet).
COOK_LOG = """\
LogInit: Executing Class /Script/UnrealEd.CookCommandlet
LogCook: Display: CookProcessCount=1. CookMultiprocess is disabled and the cooker is running as a single process.
LogAssetRegistry: AssetRegistryGather time 21.1810s: AssetDataDiscovery 5.1814s, AssetDataGather 13.0302s, StoreResults 2.9695s. Wall time 13.4730s.
LogCook: Display: FULL COOK: Incremental Cook Dependencies are disabled, and -legacyiterative was not specified. Deleting previously cooked packages for platform Windows and recooking all packages discovered in the current cook.
LogCook: Display: Sandbox cleanup took 0.090 seconds for platforms Windows
LogCook: Display: Cooked packages 0 Packages Remain 204079 Total 204079
LogCook: Display: Cook Diagnostics: OpenFileHandles=275, VirtualMemory=3104MiB, VirtualMemoryAvailable=39001MiB
LogCook: Display: Cooked packages 14658 Packages Remain 189478 Total 204136
LogCook: Display: Cook Diagnostics: OpenFileHandles=50860, VirtualMemory=11056MiB, VirtualMemoryAvailable=24211MiB
LogCook: Display: Cooked packages 204136 Packages Remain 0 Total 204136
LogShaderLibrary: Display: Shader Library 'Global' (PCD3D_SM6-PCD3D_SM6) Stats:
LogShaderLibrary: Display: =================
LogShaderLibrary: Display: Assets: 1, Unique Shadermaps: 434 (43400.00%)
LogShaderLibrary: Display: Total Shaders: 7298, Unique Shaders: 7296 (99.97%)
LogShaderLibrary: Display: Total Shader Size: 82.53mb, Unique Shaders Size: 82.52mb (99.99%)
LogInit: Display: Success - 0 error(s), 2 warning(s)
Execution of commandlet took:  7m 56s (476.03 seconds), PeakPhysMemoryMB=23249 MB, PeakVirtMemoryMB=23936 MB
"""


class ParseUatTests(unittest.TestCase):
    def setUp(self):
        self.uat = clp.parse_uat_log(UAT_LOG)

    def test_command_times(self):
        self.assertEqual(self.uat["command_seconds"]["build"], 229.26)
        self.assertEqual(self.uat["command_seconds"]["cook"], 502.40)
        self.assertEqual(self.uat["command_seconds"]["stage"], 54.64)

    def test_result_and_exit(self):
        self.assertEqual(self.uat["build_result"], "SUCCESSFUL")
        self.assertEqual(self.uat["exit_code"], 0)

    def test_chunks_and_pak(self):
        self.assertEqual(self.uat["chunks"],
                         [{"chunk": "pakchunk0", "entries": 493},
                          {"chunk": "pakchunk1", "entries": 203643}])
        self.assertTrue(self.uat["unrealpak_invoked"])

    def test_run_start_epoch_parses_the_iso_header(self):
        import calendar
        self.assertEqual(clp.uat_run_start_epoch(UAT_LOG),
                         calendar.timegm((2026, 8, 5, 6, 19, 53, 0, 0, 0)))
        self.assertIsNone(clp.uat_run_start_epoch("no header here"))

    def test_a_multi_run_log_parses_only_the_final_run_segment(self):
        """A concatenated/retried log must describe ONE run. Here the final run has
        no Build phase, so the earlier run's Build time must NOT leak into it."""
        doubled = (
            "Log started at 8/5/2026 1:00:00 AM (2026-08-05T07:00:00Z)\n"
            "Build command time: 50.00 s\n"
            "Cook command time: 100.00 s\nBUILD FAILED\n"
            "AutomationTool exiting with ExitCode=1 (Error)\n"
            "Log started at 8/5/2026 2:00:00 AM (2026-08-05T08:00:00Z)\n"
            "Cook command time: 200.00 s\nBUILD SUCCESSFUL\n"
            "AutomationTool exiting with ExitCode=0 (Success)\n")
        uat = clp.parse_uat_log(doubled)
        self.assertEqual(uat["command_seconds"]["cook"], 200.00)   # final run
        self.assertNotIn("build", uat["command_seconds"])          # final run had none
        self.assertEqual(uat["build_result"], "SUCCESSFUL")        # final run
        self.assertEqual(uat["exit_code"], 0)                      # final run
        self.assertEqual(uat["runs_seen"], 2)

    def test_a_final_run_truncated_before_its_exit_reports_none(self):
        """A final run cut off before BUILD/ExitCode must not borrow the prior
        run's verdict."""
        truncated = (
            "Log started at 8/5/2026 1:00:00 AM (2026-08-05T07:00:00Z)\n"
            "Cook command time: 100.00 s\nBUILD SUCCESSFUL\n"
            "AutomationTool exiting with ExitCode=0 (Success)\n"
            "Log started at 8/5/2026 2:00:00 AM (2026-08-05T08:00:00Z)\n"
            "Cook command time: 200.00 s\n")  # dies here, before BUILD/ExitCode
        uat = clp.parse_uat_log(truncated)
        self.assertEqual(uat["command_seconds"]["cook"], 200.00)
        self.assertIsNone(uat["build_result"])
        self.assertIsNone(uat["exit_code"])

    def test_run_start_epoch_uses_the_final_header(self):
        import calendar
        multi = ("Log started at x (2026-08-05T07:00:00Z)\n"
                 "Log started at y (2026-08-05T08:00:00Z)\n")
        self.assertEqual(clp.uat_run_start_epoch(multi),
                         calendar.timegm((2026, 8, 5, 8, 0, 0, 0, 0, 0)))

    def test_segmentation_and_epoch_agree_on_what_a_header_is(self):
        """One anchored, ISO-valid regex drives both, so a mid-line mention and a
        header without a parseable timestamp are neither a boundary nor a run
        start -- the two never disagree."""
        text = (
            "someone wrote Log started at noon (no iso) in a comment\n"
            "Log started at bogus header with no timestamp\n"
            "Log started at 8/5/2026 (2026-08-05T09:00:00Z)\n"
            "Cook command time: 300.00 s\nBUILD SUCCESSFUL\n"
            "AutomationTool exiting with ExitCode=0\n")
        uat = clp.parse_uat_log(text)
        self.assertEqual(uat["runs_seen"], 1)                  # only the ISO header
        self.assertEqual(uat["command_seconds"]["cook"], 300.00)
        import calendar
        self.assertEqual(clp.uat_run_start_epoch(text),
                         calendar.timegm((2026, 8, 5, 9, 0, 0, 0, 0, 0)))


class ParseCookTests(unittest.TestCase):
    def setUp(self):
        self.cook = clp.parse_cook_editor_log(COOK_LOG)

    def test_commandlet_total_and_peak_memory(self):
        self.assertEqual(self.cook["commandlet_seconds"], 476.03)
        self.assertEqual(self.cook["peak_phys_memory_mb"], 23249)
        self.assertEqual(self.cook["peak_virt_memory_mb"], 23936)

    def test_mode_is_full(self):
        self.assertEqual(self.cook["mode"], "full")

    def test_asset_registry_breakdown(self):
        reg = self.cook["asset_registry"]
        self.assertEqual(reg["gather_seconds"], 21.1810)
        self.assertEqual(reg["discovery_seconds"], 5.1814)
        self.assertEqual(reg["store_results_seconds"], 2.9695)

    def test_package_total_from_progression(self):
        self.assertEqual(self.cook["packages_total"], 204136)
        self.assertEqual(self.cook["package_progress_checkpoints"], 3)

    def test_package_progression_records_are_named(self):
        prog = self.cook["package_progression"]
        self.assertEqual(prog[0], {"cooked": 0, "remaining": 204079, "total": 204079})
        self.assertEqual(prog[1], {"cooked": 14658, "remaining": 189478,
                                   "total": 204136})
        self.assertEqual(self.cook["packages_cooked_final"], 204136)

    def test_short_form_commandlet_duration_parses(self):
        """A cook under a minute prints '45.03 seconds' with no 'Xm Ys (...)'."""
        cook = clp.parse_cook_editor_log(
            "LogInit: Executing Class /Script/UnrealEd.CookCommandlet\n"
            "Execution of commandlet took:  45.03 seconds, "
            "PeakPhysMemoryMB=1024 MB, PeakVirtMemoryMB=2048 MB\n")
        self.assertEqual(cook["commandlet_seconds"], 45.03)
        self.assertEqual(cook["peak_phys_memory_mb"], 1024)

    def test_adjacent_shader_blocks_do_not_borrow_each_others_totals(self):
        text = (
            "Shader Library 'A' (SM5) Stats:\n"
            "Total Shaders: 100, Unique Shaders: 99 (99%)\n"
            "Total Shader Size: 1.50mb\n"
            "Shader Library 'B' (SM6) Stats:\n"      # B is missing its stats
            "Shader Library 'C' (SM6) Stats:\n"
            "Total Shaders: 300, Unique Shaders: 300 (100%)\n"
            "Total Shader Size: 9.00mb\n")
        libs = clp.parse_cook_editor_log(text)["shader_libraries"]
        self.assertEqual([l["name"] for l in libs], ["A", "B", "C"])
        self.assertEqual(libs[0]["total_shaders"], 100)
        self.assertIsNone(libs[1]["total_shaders"])   # B did not borrow C's 300
        self.assertEqual(libs[2]["total_shaders"], 300)

    def test_diagnostics_peak(self):
        self.assertEqual(self.cook["peak_reported_virtual_memory_mib"], 11056)
        self.assertEqual(self.cook["max_open_file_handles"], 50860)

    def test_shader_library(self):
        self.assertEqual(len(self.cook["shader_libraries"]), 1)
        lib = self.cook["shader_libraries"][0]
        self.assertEqual(lib["name"], "Global")
        self.assertEqual(lib["total_shaders"], 7298)
        self.assertEqual(lib["total_shader_size_mb"], 82.53)

    def test_result_counts(self):
        self.assertEqual(self.cook["errors"], 0)
        self.assertEqual(self.cook["warnings"], 2)


class DiscoveryTests(unittest.TestCase):
    def test_picks_the_cook_commandlet_log_not_just_the_newest(self):
        with tempfile.TemporaryDirectory() as tmp:
            # A newer non-cook Cook-*.txt (e.g. staging) must be skipped in favour
            # of the older one that actually ran the cook commandlet.
            older = os.path.join(tmp, "Cook-2026.08.05-13.30.00.txt")
            newer = os.path.join(tmp, "Cook-2026.08.05-13.42.17.txt")
            with open(older, "w", encoding="utf-8") as fh:
                fh.write(COOK_LOG)
            with open(newer, "w", encoding="utf-8") as fh:
                fh.write("LogInit: Display: staging, not a cook\n")
            os.utime(newer, (10 ** 9 + 100, 10 ** 9 + 100))
            os.utime(older, (10 ** 9, 10 ** 9))
            self.assertEqual(clp.find_cook_editor_log(tmp), older)

    def test_returns_none_when_no_cook_log(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertIsNone(clp.find_cook_editor_log(tmp))

    def test_rejects_a_cook_log_older_than_the_uat_run(self):
        """A UAT run that failed before launching Cook must not be paired with a
        stale success log from a previous run."""
        with tempfile.TemporaryDirectory() as tmp:
            stale = os.path.join(tmp, "Cook-2026.08.05-10.00.00.txt")
            with open(stale, "w", encoding="utf-8") as fh:
                fh.write(COOK_LOG)
            os.utime(stale, (10 ** 9, 10 ** 9))  # mtime = 1e9
            # Run started well after the stale log -> rejected -> None.
            self.assertIsNone(clp.find_cook_editor_log(tmp, not_before_epoch=2 * 10 ** 9))
            # Run started at/before it -> accepted.
            self.assertEqual(clp.find_cook_editor_log(tmp, not_before_epoch=10 ** 9), stale)


class CorrelationTests(unittest.TestCase):
    def _report(self, tmp, substeps):
        path = os.path.join(tmp, "run.json")
        with open(path, "w", encoding="utf-8") as fh:
            json.dump({"schema": "mattekar.content-pack-run.v1",
                       "substeps": substeps}, fh)
        return path

    def test_attaches_the_cook_substeps_tree_telemetry(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self._report(tmp, [
                {"phase": "export", "label": "x", "tree_cpu_seconds": 5.0},
                {"phase": "cook", "label": "cook+stage+pak",
                 "elapsed_seconds": 560.0, "tree_cpu_seconds": 1579.0,
                 "tree_average_cpu_cores": 2.8,
                 "tree_peak_commit_bytes": 28_000_000_000, "return_code": 0},
            ])
            corr = clp.correlate_run_report(path)
            self.assertEqual(corr["tree_cpu_seconds"], 1579.0)
            self.assertEqual(corr["tree_peak_commit_bytes"], 28_000_000_000)
            self.assertEqual(corr["label"], "cook+stage+pak")

    def test_reports_missing_cook_substep(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self._report(tmp, [{"phase": "export", "label": "x"}])
            self.assertIn("error", clp.correlate_run_report(path))

    def test_reports_unreadable_report(self):
        self.assertIn("error", clp.correlate_run_report(
            os.path.join("nonexistent", "nope.json")))

    def test_does_not_match_a_loose_cook_substring_label(self):
        """'pre-cook cleanup' must not be mistaken for the cook substep."""
        with tempfile.TemporaryDirectory() as tmp:
            path = self._report(tmp, [
                {"phase": "prep", "label": "pre-cook cleanup",
                 "tree_cpu_seconds": 1.0}])
            self.assertIn("error", clp.correlate_run_report(path))

    def test_tolerates_a_malformed_report_shape(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = os.path.join(tmp, "bad.json")
            for payload in ('{"substeps": null}', '[]', '{"substeps": [1, 2]}'):
                with open(bad, "w", encoding="utf-8") as fh:
                    fh.write(payload)
                self.assertIn("error", clp.correlate_run_report(bad))


class BuildProfileTests(unittest.TestCase):
    def test_end_to_end_from_fixture_logs(self):
        with tempfile.TemporaryDirectory() as tmp:
            uat = os.path.join(tmp, "Log.txt")
            cook = os.path.join(tmp, "Cook.txt")
            with open(uat, "w", encoding="utf-8") as fh:
                fh.write(UAT_LOG)
            with open(cook, "w", encoding="utf-8") as fh:
                fh.write(COOK_LOG)
            profile = clp.build_profile(uat, cook)
            self.assertEqual(profile["schema"], "mattekar.cook-profile.v1")
            self.assertEqual(profile["uat"]["command_seconds"]["cook"], 502.40)
            self.assertEqual(profile["cook"]["packages_total"], 204136)
            self.assertTrue(profile["notes"])  # the timestamp caveat is recorded
            # A summary renders without error and names the headline figures.
            text = "\n".join(clp.summary_lines(profile))
            self.assertIn("204136 packages", text)


if __name__ == "__main__":
    unittest.main()
