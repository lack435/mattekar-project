"""Unit-test the sharded static importer's worker-count auto-sizing (plan_worker_count /
detect_worker_count). Pure-logic; no editor, no glTFs. See docs/asset-pipeline.md
for current pipeline context; the historical sizing sweep lives in Git history."""
import os
import sys
import tempfile
import unittest
from unittest import mock

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools"))
import import_shard_static as iss  # noqa: E402

GIB = 1024 ** 3


class PlanWorkerCount(unittest.TestCase):
    def test_table(self):
        # (cpus, available_ram_bytes) -> workers. min(cpus//4, (avail-4)//12, cap=3), floor 1.
        # Per-worker 12 GiB rounds UP Run C's measured ~11.03 GiB/worker; 4 GiB reserve; no hard cap.
        cases = [
            ((32, 95 * GIB), 3, "dev box idle: CPU 8, RAM (91)//12=7 -> cap 3"),
            ((32, 40 * GIB), 3, "big box, 40 avail: RAM (36)//12=3 -> 3"),
            ((32, 34 * GIB), 2, "big box loaded, 34 avail: RAM (30)//12=2 -> 2"),
            ((8, 32 * GIB), 2, "8-core / 32 avail: CPU 2 gates -> 2"),
            ((8, 24 * GIB), 1, "8-core / 24 avail: RAM (20)//12=1 -> solo"),
            ((16, 16 * GIB), 1, "16 GiB box, all avail: RAM (12)//12=1 -> solo (RAM binds, not cores)"),
            ((8, 13 * GIB), 1, "16 GiB laptop, ~13 avail: RAM (9)//12=0 -> floor 1 (solo)"),
            ((4, 12 * GIB), 1, "small box: RAM (8)//12=0 -> floor 1 (solo)"),
            ((2, 128 * GIB), 1, "few cores, huge RAM: CPU gate 2//4=0 -> floor 1"),
        ]
        for (cpus, avail), want, why in cases:
            self.assertEqual(iss.plan_worker_count(cpus, avail), want, why)

    def test_16gib_machine_degrades_to_solo(self):
        # Maintainer goal #2: a ~16 GiB box must be safe. Even generous available readings on a 16
        # GiB machine yield solo (one worker ~= the existing non-sharded importer's footprint).
        for avail in (10, 12, 14, 16):
            self.assertEqual(iss.plan_worker_count(8, avail * GIB), 1, f"{avail} GiB avail must be solo")

    def test_uses_available_ram_beyond_the_24gib_line(self):
        # Maintainer goal #1: use more RAM when available. A RAM-rich machine reaches the cap (3),
        # NOT throttled to 2 by any 24 GiB ceiling -- and 3 workers deliberately exceed 24 GiB.
        self.assertEqual(iss.plan_worker_count(64, 256 * GIB), 3)
        self.assertGreater(3 * iss.WORKER_GIB_PER_WORKER, 24,
                           "3 workers are expected to exceed the old 24 GiB line -- that is intended")

    def test_cap_is_the_wall_plateau_not_memory(self):
        # On effectively unlimited RAM/cores the WALL-plateau cap binds (not memory), and it is
        # overridable for a future cold sweep that revisits the plateau.
        self.assertEqual(iss.plan_worker_count(256, 1024 * GIB), 3, "default cap 3 (sweep plateau)")
        self.assertEqual(iss.plan_worker_count(256, 1024 * GIB, cap=5), 5, "cap raises the plateau")
        self.assertEqual(iss.plan_worker_count(64, 256 * GIB, cap=1), 1, "cap 1 == force solo")

    def test_bogus_or_absent_readings_degrade_to_solo(self):
        # Never guess UP a worker count from a missing/garbage reading; always fall to solo.
        for cpus, avail in ((0, 0), (None, None), (-4, -1), (8, 0), (0, 96 * GIB),
                            ("garbage", 96 * GIB), (8, "nonsense"), (8, float("nan"))):
            self.assertEqual(iss.plan_worker_count(cpus, avail), 1,
                             f"cpus={cpus!r} avail={avail!r} should degrade to solo")

    def test_bogus_cap_falls_back_to_solo(self):
        # An unreadable cap must not silently escalate; the guard returns solo.
        self.assertEqual(iss.plan_worker_count(32, 96 * GIB, cap="nope"), 1)


class EnvIntGuard(unittest.TestCase):
    """_env_int backs the AC_SHARD_* constant overrides; a bad value must fall to the default and
    NEVER raise at module import."""
    KEY = "AC_SHARD_TEST_ENVINT"

    def test_absent_returns_default(self):
        iss.os.environ.pop(self.KEY, None)
        self.assertEqual(iss._env_int(self.KEY, 7), 7)

    def test_malformed_or_nonpositive_returns_default(self):
        for val in ("", "garbage", "3.5", "0", "-2", "  ", "1e3"):
            with mock.patch.dict(iss.os.environ, {self.KEY: val}):
                self.assertEqual(iss._env_int(self.KEY, 7), 7, f"{val!r} should fall back to default")

    def test_valid_positive_override_wins(self):
        with mock.patch.dict(iss.os.environ, {self.KEY: "5"}):
            self.assertEqual(iss._env_int(self.KEY, 7), 5)


class DetectWorkerCount(unittest.TestCase):
    def test_uses_live_cpu_and_available_ram(self):
        with mock.patch.object(iss.os, "cpu_count", return_value=32), \
             mock.patch.object(iss.proc_telemetry, "sample_system",
                               return_value={"system_available_physical_bytes": 95 * GIB}):
            self.assertEqual(iss.detect_worker_count(), 3)

    def test_no_sysmem_reading_is_fail_safe_solo(self):
        # sample_system() returns None off-Windows or on query failure -> avail 0 -> solo,
        # regardless of a high core count.
        with mock.patch.object(iss.os, "cpu_count", return_value=64), \
             mock.patch.object(iss.proc_telemetry, "sample_system", return_value=None):
            self.assertEqual(iss.detect_worker_count(), 1)

    def test_absent_cpu_count_defaults_to_one(self):
        with mock.patch.object(iss.os, "cpu_count", return_value=None), \
             mock.patch.object(iss.proc_telemetry, "sample_system",
                               return_value={"system_available_physical_bytes": 256 * GIB}):
            self.assertEqual(iss.detect_worker_count(), 1)


SANDBOX = "AcStaticShardTEST"
_SBDIR = f"C:/Users/x/AppData/Local/UnrealEngine/Common/Zen/Data_{SANDBOX}"
# Editor-log shapes ddc_identity keys on (mirroring tools/harness/test_ddc_identity.py): a LAUNCHER
# opens the sandbox data dir on a port; a CONNECTOR joins that port; a WARM process opens the default.
_SB_LAUNCH = (f"LogZenServiceInstance: Display: Launching executable 'zenserver.exe', "
              f"data dir '{_SBDIR}', args '--port 8559 --data-dir {_SBDIR}'")
_SB_OK = "LogZenServiceInstance: Display: Unreal Zen Storage Server HTTP service at http://[::1]:8559 status: OK!."
_DEF_LAUNCH = ("LogZenServiceInstance: Display: Launching executable 'zenserver.exe', "
               "data dir 'C:/Users/x/AppData/Local/UnrealEngine/Common/Zen/Data', "
               "args '--port 8558 --data-dir C:/Users/x/AppData/Local/UnrealEngine/Common/Zen/Data'")
_DEF_OK = "LogZenServiceInstance: Display: Unreal Zen Storage Server HTTP service at http://[::1]:8558 status: OK!."
_USING = "LogDerivedDataCache: Display: ZenLocal: Using ZenServer HTTP service at [::1] with namespace ue.ddc. Status: OK!."

LAUNCHER_LOG = "\n".join([_SB_LAUNCH, _SB_OK, _USING])                                  # harvest opens the sandbox
CONNECTOR_LOG = "\n".join(["LogZenServiceInstance: Found existing instance running on port 8559 "
                           "when not using shared context, will use it", _SB_OK, _USING])  # worker joins it
WARM_LOG = "\n".join([_DEF_LAUNCH, _DEF_OK, _USING])                                    # opened the default cache

# A RE-LAUNCH of the SAME sandbox dir on a different effective port (8560) -- what a worker logs when
# harvest's server did not persist -- and a connector that joined THAT port.
_SB_OK_8560 = "LogZenServiceInstance: Display: Unreal Zen Storage Server HTTP service at http://[::1]:8560 status: OK!."
LAUNCHER_LOG_ALT = "\n".join([_SB_LAUNCH, _SB_OK_8560, _USING])
CONNECTOR_LOG_ALT = "\n".join(["LogZenServiceInstance: Found existing instance running on port 8560 "
                               "when not using shared context, will use it", _SB_OK_8560, _USING])


class ColdVerification(unittest.TestCase):
    """_verify_cold_phase's orchestration over real ddc_identity, driven by synthetic editor logs
    written to disk (the launcher reads its phases' -abslog files)."""
    def _write(self, d, name, text):
        p = os.path.join(d, name)
        with open(p, "w", encoding="utf-8") as fh:
            fh.write(text)
        return p

    def test_harvest_then_connector_workers_all_pass(self):
        with tempfile.TemporaryDirectory() as d:
            harvest = self._write(d, "ue_import_shard_harvest.log", LAUNCHER_LOG)
            w0 = self._write(d, "ue_import_shard_0.log", CONNECTOR_LOG)
            w1 = self._write(d, "ue_import_shard_1.log", CONNECTOR_LOG)
            hv = iss._verify_cold_phase("harvest", SANDBOX, [harvest])
            self.assertTrue(hv.ok, hv.detail)
            wv = iss._verify_cold_phase("workers", SANDBOX, [harvest, w0, w1], expected_dir=hv.sandbox_dir)
            self.assertTrue(wv.ok, wv.detail)

    def test_a_warm_worker_fails_closed(self):
        with tempfile.TemporaryDirectory() as d:
            harvest = self._write(d, "ue_import_shard_harvest.log", LAUNCHER_LOG)
            good = self._write(d, "ue_import_shard_0.log", CONNECTOR_LOG)
            warm = self._write(d, "ue_import_shard_1.log", WARM_LOG)  # opened the DEFAULT cache
            wv = iss._verify_cold_phase("workers", SANDBOX, [harvest, good, warm])
            self.assertFalse(wv.ok, "a worker that opened the default cache must fail closed")

    def test_a_missing_worker_log_beside_a_good_harvest_fails_closed(self):
        # A readable harvest (launcher) must NOT carry a pass when a worker's log is absent -- an
        # unproven process is failed closed, not silently omitted.
        with tempfile.TemporaryDirectory() as d:
            harvest = self._write(d, "ue_import_shard_harvest.log", LAUNCHER_LOG)
            absent = os.path.join(d, "ue_import_shard_0.log")  # never written
            v = iss._verify_cold_phase("workers", SANDBOX, [harvest, absent])
            self.assertFalse(v.ok, "a missing worker log must fail closed even with a good harvest")
            self.assertEqual(v.signal, "none")

    def test_a_worker_that_relaunches_the_same_sandbox_still_passes(self):
        # If harvest's server did not persist, the first worker RE-LAUNCHES the same-named sandbox
        # (same data dir, different port) and the rest connect on ITS port. Same on-disk cold cache,
        # so it must pass -- verify_from_logs allows multiple launchers of one data dir.
        with tempfile.TemporaryDirectory() as d:
            harvest = self._write(d, "ue_import_shard_harvest.log", LAUNCHER_LOG)      # port 8559
            relauncher = self._write(d, "ue_import_shard_0.log", LAUNCHER_LOG_ALT)     # same dir, port 8560
            connector = self._write(d, "ue_import_shard_1.log", CONNECTOR_LOG_ALT)     # joins 8560
            v = iss._verify_cold_phase("workers", SANDBOX, [harvest, relauncher, connector])
            self.assertTrue(v.ok, v.detail)

    def test_concurrent_double_launch_race_of_same_sandbox_passes(self):
        # The residual race finding 1 raised: two workers each LAUNCH the same-named sandbox before
        # Zen's existing-instance detection serializes them (harvest + worker0 + worker1 all launch
        # the same on-disk dir on distinct ports, no connectors). It is one cold cache identity, so
        # verification must accept it -- the operational serialization is Zen's concern (and the
        # skeletal cohorts' too), not something the identity gate can or should reject.
        _sb_ok_8561 = "LogZenServiceInstance: Display: Unreal Zen Storage Server HTTP service at http://[::1]:8561 status: OK!."
        launcher_8561 = "\n".join([_SB_LAUNCH, _sb_ok_8561, _USING])
        with tempfile.TemporaryDirectory() as d:
            harvest = self._write(d, "ue_import_shard_harvest.log", LAUNCHER_LOG)       # 8559
            w0 = self._write(d, "ue_import_shard_0.log", LAUNCHER_LOG_ALT)              # 8560, same dir
            w1 = self._write(d, "ue_import_shard_1.log", launcher_8561)                 # 8561, same dir
            v = iss._verify_cold_phase("workers", SANDBOX, [harvest, w0, w1])
            self.assertTrue(v.ok, v.detail)

    def test_two_different_sandbox_dirs_fail_closed(self):
        # A worker that opened a DIFFERENT sandbox dir (coincident basename, different Zen root) is
        # not the one shared cold cache and must fail closed.
        other = LAUNCHER_LOG_ALT.replace("/Zen/Data_", "/OtherZen/Data_")
        with tempfile.TemporaryDirectory() as d:
            harvest = self._write(d, "ue_import_shard_harvest.log", LAUNCHER_LOG)
            w0 = self._write(d, "ue_import_shard_0.log", other)
            v = iss._verify_cold_phase("workers", SANDBOX, [harvest, w0])
            self.assertFalse(v.ok, "different sandbox data dirs are not one shared cold cache")

    def test_warm_harvest_fails_closed(self):
        with tempfile.TemporaryDirectory() as d:
            harvest = self._write(d, "ue_import_shard_harvest.log", WARM_LOG)
            self.assertFalse(iss._verify_cold_phase("harvest", SANDBOX, [harvest]).ok)

    def test_missing_log_is_fail_closed_none(self):
        with tempfile.TemporaryDirectory() as d:
            v = iss._verify_cold_phase("harvest", SANDBOX, [os.path.join(d, "absent.log")])
            self.assertFalse(v.ok)
            self.assertEqual(v.signal, "none")


class ArgValidation(unittest.TestCase):
    """main()'s argument guards return 2 BEFORE any editor is touched, so they are unit-testable
    without an editor. (A valid-arg run would proceed to the editor-exists check and is not covered
    here.)"""
    def _main(self, argv):
        with mock.patch.object(iss.sys, "argv", ["import_shard_static.py"] + argv):
            return iss.main()

    def test_preclear_without_all_is_refused(self):
        self.assertEqual(self._main(["--preclear"]), 2, "--preclear must require --all")

    def test_noninteger_workers_is_refused(self):
        self.assertEqual(self._main(["--workers", "lots"]), 2)

    def test_zero_workers_is_refused(self):
        self.assertEqual(self._main(["--workers", "0"]), 2)

    def test_ddc_passthrough_without_double_dash_is_rejected(self):
        # A bare -ddc=... (no `--`) is parsed as an unknown option -> argparse SystemExit. This is
        # exactly WHY make_content_pack must insert `--` before the cold sandbox arg it hands the
        # sharded launcher (cross-review finding).
        with self.assertRaises(SystemExit):
            self._main(["--workers", "1", "-ddc=(ZenLocal(Sandbox=AcRunA1))"])

    def test_ddc_passthrough_after_double_dash_is_accepted(self):
        # With `--`, the sandbox arg is a positional passthrough and parsing succeeds; the run then
        # stops at the missing editor (return 2), NOT an argparse SystemExit.
        with mock.patch.object(iss, "editor_exe", return_value=r"C:/nonexistent/editor.exe"):
            self.assertEqual(self._main(["--workers", "1", "--",
                                         "-ddc=(ZenLocal(Sandbox=AcRunA1))"]), 2)

    def test_auto_workers_passes_validation(self):
        # 'auto' passes the --workers guard; point editor_exe at a path that does not exist so the
        # run stops at the editor-not-found check (also return 2) WITHOUT touching a real editor --
        # proving 'auto' was accepted rather than rejected as a bad --workers value.
        with mock.patch.object(iss, "editor_exe", return_value=r"C:/nonexistent/editor.exe"):
            self.assertEqual(self._main(["--workers", "auto"]), 2)

    def test_only_a_cold_run_asks_for_its_own_cache_port(self):
        # On the normal port a cold run's cache server would stop the one an open editor uses (#9388).
        def passthrough(*extra):
            args = mock.Mock(passthrough=list(extra), config="Development", workers="1")
            return iss._start_report(args, "editor.exe", "source")[3]

        for cold in ("-ddc=Cold", "-ddc=(ZenLocal(Sandbox=AcRunA1))"):
            self.assertIn(iss._COLD_PORT_ARG, passthrough(cold))
        self.assertEqual(passthrough("-nullrhi"), ["-nullrhi"])


if __name__ == "__main__":
    unittest.main()
