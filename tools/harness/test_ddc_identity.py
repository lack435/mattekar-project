"""Guards for ue/Tools/ddc_identity.py -- the cold-DDC isolation + assertion helper.

The Zen log fixtures are copied VERBATIM (user-profile paths normalized) from a real probe run (a DebugGame editor
launched with -ddc=(ZenLocal(Sandbox=AcProbeRunA1)) on 2026-08-06): they pin the
data-dir regex to the exact text UE's LogZenServiceInstance emits. The assertion
decides only from the single-quoted `data dir '...'` field (the dir the engine
OPENED), never from a bare token -- so the `Data_<name>` that also appears in the
echoed `--data-dir` argument text cannot make a warm process look cold.
"""

import importlib.util
import os
import pathlib
import sys
import tempfile
import time
import unittest


REPO = pathlib.Path(__file__).resolve().parents[2]
UE_TOOLS = REPO / "ue" / "Tools"


def load_module():
    sys.path.insert(0, str(UE_TOOLS))
    try:
        spec = importlib.util.spec_from_file_location(
            "ddc_identity_test", UE_TOOLS / "ddc_identity.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    finally:
        sys.path.pop(0)


d = load_module()

SB = "AcProbeRunA1"
ZEN = "C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen"

# VERBATIM (paths normalized) LogZenServiceInstance launch line from the sandbox probe. The single-quoted
# `data dir '...Data_AcProbeRunA1'` is the field the assertion keys on; note the token
# ALSO appears in the `--data-dir` args text, which must NOT be what decides it.
SANDBOX_LAUNCH = (
    "LogZenServiceInstance: Display: Launching executable "
    "'C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen/Install/zenserver.exe', "
    "working dir 'C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen/Install', "
    "data dir 'C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen/Data_AcProbeRunA1', "
    "args '--port 8559 --data-dir "
    "C:\\Users\\dev\\AppData\\Local\\UnrealEngine\\Common\\Zen\\Data_AcProbeRunA1 "
    "--http asio --owner-pid 49636  --child-id Zen_49636_Startup'")

# The server's "status: OK" line carries the PORT; the DDC is tied to the server whose
# OK line precedes the confirmation. Sandbox is default+1 (8559); default is 8558.
SANDBOX_OK = ("LogZenServiceInstance: Display: Unreal Zen Storage Server HTTP service "
              "at http://[::1]:8559 status: OK!.")
DEFAULT_OK = ("LogZenServiceInstance: Display: Unreal Zen Storage Server HTTP service "
              "at http://[::1]:8558 status: OK!.")

# The DDC confirmation that FOLLOWS the OK line. Namespace stays `ue.ddc` for sandbox
# AND default, proving it is not the discriminator; the server's port/data dir is.
USING = ("LogDerivedDataCache: Display: ZenLocal: Using ZenServer HTTP service at "
         "[::1] with namespace ue.ddc. Status: OK!.")

# A DEFAULT (warm) launch: same shape, but the OPENED data dir has no `_<sandbox>`
# suffix and the port is the default 8558. What a process that ignored -ddc= logs.
DEFAULT_LAUNCH = (
    "LogZenServiceInstance: Display: Launching executable "
    "'C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen/Install/zenserver.exe', "
    "data dir 'C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen/Data', "
    "args '--port 8558 --data-dir C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen/Data'")

# A single-editor DDC block (import/gfx/label): sandbox launch, OK, then confirmation.
SANDBOX_DDC = "\n".join([SANDBOX_LAUNCH, SANDBOX_OK, USING])
WARM_DDC = "\n".join([DEFAULT_LAUNCH, DEFAULT_OK, USING])

# The COOK shape (the false positive that motivated this): the DDC opens the SANDBOX,
# then LATER a SECOND Zen instance opens the default `Data` for the cooked OUTPUT
# store -- which is not a cache. Only the DDC (sandbox, confirmed first) must count.
COOK_TWO_INSTANCE = "\n".join([
    SANDBOX_LAUNCH, SANDBOX_OK, USING,
    "LogCook: Display: Cooking",
    "LogZenServiceInstance: Display: Launching executable 'zenserver.exe', "
    "data dir 'C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen/Data', "
    "args '--port 8558 --data-dir C:/Users/dev/AppData/Local/UnrealEngine/Common/Zen/Data'",
    DEFAULT_OK])

# A CONNECTOR worker joining the launcher's SANDBOX server (port 8559): no data-dir
# launch of its own -> (None, 8559). The port lets us confirm it joined the sandbox.
CONNECTOR = "\n".join([
    "LogZenServiceInstance: Found existing instance running on port 8559 when not "
    "using shared context, will use it", SANDBOX_OK, USING])

# A WARM connector: joined a pre-running DEFAULT server (port 8558) -> (None, 8558).
WARM_CONNECTOR = "\n".join([
    "LogZenServiceInstance: Found existing instance running on port 8558 when not "
    "using shared context, will use it", DEFAULT_OK, USING])

# FALLBACK (finding 1): the sandbox launch is ATTEMPTED (its data-dir line is present)
# but never comes up (no OK:8559); the DDC falls back to an already-running default
# server (8558). The confirmation must be tied to 8558, NOT the stale sandbox launch.
FALLBACK_TO_DEFAULT = "\n".join([
    SANDBOX_LAUNCH,
    "LogDerivedDataCache: Warning: Unable to reach ZenServer for sandbox; falling back",
    "LogZenServiceInstance: Found existing instance running on port 8558 when not "
    "using shared context, will use it", DEFAULT_OK, USING])

# EFFECTIVE port differs from requested (UE picks 8560 when 8559 is taken). The launch
# requested 8559 but the server came up on 8560; the dir must bind to the effective port.
SANDBOX_OK_8560 = ("LogZenServiceInstance: Display: Unreal Zen Storage Server HTTP "
                   "service at http://[::1]:8560 status: OK!.")
SANDBOX_DDC_EFFECTIVE = "\n".join([SANDBOX_LAUNCH, SANDBOX_OK_8560, USING])

# A worker whose DDC 'Using' line has NO preceding launch/OK -> unidentifiable server.
UNRESOLVED_WORKER = "\n".join(["LogInit: booting", USING])

# VERBATIM (paths normalized) command-line echo: contains `Sandbox=AcProbeRunA1` but no OPENED data dir.
COMMANDLINE_ECHO = (
    'LogCsvProfiler: Display: Metadata set : commandline="" '
    'D:\\src\\mattekar\\ue\\Mattekar.uproject -run=pythonscript -unattended -nosplash '
    '-stdout -script=ue/Tools/ensure_content_chunk_label.py -nullrhi -notraceserver '
    '-ddc=(ZenLocal(Sandbox=AcProbeRunA1))""')


class SandboxNameTests(unittest.TestCase):
    def test_minted_name_is_valid_and_alphanumeric(self):
        name = d.sandbox_name("20260806T012345Z")
        self.assertEqual(name, "AcRunA20260806T012345Z")
        self.assertTrue(d.is_valid_sandbox(name))

    def test_nonce_is_folded_in_and_stays_alnum(self):
        name = d.sandbox_name("20260806T012345Z", nonce="p1234-ab.cd")
        self.assertEqual(name, "AcRunA20260806T012345Zp1234abcd")
        self.assertTrue(d.is_valid_sandbox(name))

    def test_sanitize_strips_non_alnum(self):
        self.assertEqual(d.sanitize_sandbox("2026-08-06T01:23:45+00:00"),
                         "20260806T0123450000")

    def test_invalid_names_rejected(self):
        for bad in ("", "has space", "under_score", "paren()", "dash-dash"):
            self.assertFalse(d.is_valid_sandbox(bad), bad)

    def test_ddc_arg_shape(self):
        self.assertEqual(d.ddc_arg("AcRunA1"), "-ddc=(ZenLocal(Sandbox=AcRunA1))")

    def test_ddc_arg_rejects_invalid(self):
        with self.assertRaises(ValueError):
            d.ddc_arg("bad name")

    def test_sandbox_from_ddc_arg_roundtrips(self):
        self.assertEqual(d.sandbox_from_ddc_arg(d.ddc_arg("AcRunA1")), "AcRunA1")
        self.assertEqual(d.sandbox_from_ddc_arg("-ddc=(ZenLocal(Sandbox=AcStaticShardX9))"),
                         "AcStaticShardX9")

    def test_sandbox_from_ddc_arg_rejects_non_sandbox_args(self):
        for arg in ("-ddc=Cold", "-ddc=(ZenLocal(Sandbox=bad name))", "", None,
                    "-nullrhi", "-ddc=(ZenLocal(Sandbox=has-dash))"):
            self.assertIsNone(d.sandbox_from_ddc_arg(arg), arg)

    def test_sandbox_name_unmintable_raises(self):
        with self.assertRaises(ValueError):
            d.sandbox_name("", prefix="")


class ZenRootTests(unittest.TestCase):
    def test_env_override_wins(self):
        old = os.environ.get("AC_ZEN_DATA_ROOT")
        os.environ["AC_ZEN_DATA_ROOT"] = "D:/zen/Data"
        try:
            self.assertEqual(d.zen_data_root(), "D:/zen/Data")
            self.assertEqual(d.expected_sandbox_dir("AcRunA1"), "D:/zen/Data_AcRunA1")
        finally:
            if old is None:
                del os.environ["AC_ZEN_DATA_ROOT"]
            else:
                os.environ["AC_ZEN_DATA_ROOT"] = old

    def test_localappdata_default(self):
        old_root = os.environ.pop("AC_ZEN_DATA_ROOT", None)
        old_lad = os.environ.get("LOCALAPPDATA")
        os.environ["LOCALAPPDATA"] = "C:/Users/x/AppData/Local"
        try:
            self.assertEqual(
                d.zen_data_root(),
                "C:/Users/x/AppData/Local/UnrealEngine/Common/Zen/Data")
        finally:
            if old_root is not None:
                os.environ["AC_ZEN_DATA_ROOT"] = old_root
            if old_lad is None:
                os.environ.pop("LOCALAPPDATA", None)
            else:
                os.environ["LOCALAPPDATA"] = old_lad

    def test_trailing_separator_is_normalized(self):
        # A configured `Data/` must not become `Data/_<sandbox>` (Finding: the engine
        # NormalizeDirectoryName()s the root first).
        old = os.environ.get("AC_ZEN_DATA_ROOT")
        os.environ["AC_ZEN_DATA_ROOT"] = "D:/zen/Data/"
        try:
            self.assertEqual(d.zen_data_root(), "D:/zen/Data")
            self.assertEqual(d.expected_sandbox_dir("AcRunA1"), "D:/zen/Data_AcRunA1")
        finally:
            if old is None:
                del os.environ["AC_ZEN_DATA_ROOT"]
            else:
                os.environ["AC_ZEN_DATA_ROOT"] = old


class DdcEndpointTests(unittest.TestCase):
    def test_editor_ddc_dir_and_port(self):
        self.assertEqual(d.ddc_endpoint(SANDBOX_DDC),
                         (ZEN + "/Data_AcProbeRunA1", "8559"))

    def test_cook_ignores_the_output_store(self):
        # The false positive that motivated this: the cook opens the sandbox for its
        # DDC and the default `Data` for its cooked-OUTPUT store. Only the DDC counts.
        self.assertEqual(d.ddc_endpoint(COOK_TWO_INSTANCE),
                         (ZEN + "/Data_AcProbeRunA1", "8559"))

    def test_sandbox_connector_has_port_but_no_launch(self):
        self.assertEqual(d.ddc_endpoint(CONNECTOR), (None, "8559"))

    def test_warm_connector_reports_the_default_port(self):
        self.assertEqual(d.ddc_endpoint(WARM_CONNECTOR), (None, "8558"))

    def test_warm_ddc_dir_is_default(self):
        self.assertEqual(d.ddc_endpoint(WARM_DDC), (ZEN + "/Data", "8558"))

    def test_fallback_is_tied_to_the_default_not_the_stale_sandbox_launch(self):
        # Finding 1: the sandbox launch is present but never comes up; the DDC uses the
        # default (8558). The endpoint must NOT report the stale sandbox launch.
        self.assertEqual(d.ddc_endpoint(FALLBACK_TO_DEFAULT), (None, "8558"))

    def test_effective_port_differs_from_requested(self):
        # The dir binds to the EFFECTIVE (status-OK) port, not the requested --port.
        self.assertEqual(d.ddc_endpoint(SANDBOX_DDC_EFFECTIVE),
                         (ZEN + "/Data_AcProbeRunA1", "8560"))

    def test_unresolved_ddc_has_no_endpoint(self):
        self.assertEqual(d.ddc_endpoint(UNRESOLVED_WORKER), (None, None))

    def test_launch_without_confirmation_is_not_trusted(self):
        self.assertEqual(d.ddc_endpoint(SANDBOX_LAUNCH), (None, None))

    def test_sandbox_dir_from_log_uses_the_ddc_dir(self):
        self.assertEqual(d.sandbox_dir_from_log(SANDBOX_DDC, SB),
                         ZEN + "/Data_AcProbeRunA1")
        self.assertIsNone(d.sandbox_dir_from_log(WARM_DDC, SB))

    def test_basename_match_is_case_insensitive(self):
        # Finding 3: a Windows path differing only by case is still the sandbox.
        upper = SANDBOX_DDC.replace("Data_AcProbeRunA1", "Data_ACPROBERUNA1")
        self.assertIsNotNone(d.sandbox_dir_from_log(upper, SB))

    def test_commandline_echo_names_no_ddc_dir(self):
        self.assertIn("Sandbox=AcProbeRunA1", COMMANDLINE_ECHO)
        self.assertEqual(d.ddc_endpoint(COMMANDLINE_ECHO), (None, None))

    def test_namespace_is_not_the_discriminator(self):
        self.assertNotIn(d.data_token(SB), USING)


class VerifyFromLogsTests(unittest.TestCase):
    def test_pass_on_sandbox_log(self):
        v = d.verify_from_logs("static", SB, [("x.log", SANDBOX_DDC)])
        self.assertTrue(v.ok)
        self.assertEqual(v.signal, "log")
        self.assertTrue(v.sandbox_dir.endswith("Data_AcProbeRunA1"))

    def test_cook_two_instance_passes(self):
        # The regression: the cook's output-store default dir must NOT fail the cook.
        v = d.verify_from_logs("cook", SB, [("Cook.txt", COOK_TWO_INSTANCE)])
        self.assertTrue(v.ok)

    def test_fail_on_warm_default_log(self):
        v = d.verify_from_logs("static", SB, [("x.log", WARM_DDC)])
        self.assertFalse(v.ok)
        self.assertIn("went warm", v.detail)

    def test_fail_when_no_zen_line_present(self):
        v = d.verify_from_logs("static", SB, [("x.log", "LogInit: nothing here")])
        self.assertFalse(v.ok)
        self.assertEqual(v.signal, "none")

    def test_fail_when_any_worker_went_warm(self):
        # Multi-log (skeletal): one worker's DDC is the sandbox, one is the default.
        v = d.verify_from_logs("skeletal", SB, [("w0.log", SANDBOX_DDC),
                                                ("w1.log", WARM_DDC)])
        self.assertFalse(v.ok)
        self.assertIn("w1.log", v.detail)

    def test_connector_workers_do_not_block_a_pass(self):
        # The launcher supplies the sandbox evidence; a connector on the sandbox port
        # (8559) is fine.
        v = d.verify_from_logs("skeletal", SB, [("launcher.log", SANDBOX_DDC),
                                                ("conn.log", CONNECTOR)])
        self.assertTrue(v.ok)

    def test_warm_connector_among_cold_workers_fails(self):
        # Finding 2: launcher is cold, but one worker joined the DEFAULT server (8558).
        v = d.verify_from_logs("skeletal", SB, [("launcher.log", SANDBOX_DDC),
                                                ("warm.log", WARM_CONNECTOR)])
        self.assertFalse(v.ok)
        self.assertIn("warm.log", v.detail)

    def test_fallback_to_default_fails(self):
        # Finding 1: sandbox attempted, fell back to default -> no cold sandbox proven.
        v = d.verify_from_logs("cook", SB, [("Cook.txt", FALLBACK_TO_DEFAULT)])
        self.assertFalse(v.ok)

    def test_effective_port_launcher_passes(self):
        v = d.verify_from_logs("gfx", SB, [("x.log", SANDBOX_DDC_EFFECTIVE)])
        self.assertTrue(v.ok)

    def test_unidentifiable_worker_fails_closed(self):
        # Finding 2: a launcher proves the sandbox, but a second worker's DDC server is
        # unidentifiable (no port). Must NOT pass on the launcher's evidence alone.
        v = d.verify_from_logs("skeletal", SB, [("launcher.log", SANDBOX_DDC),
                                                ("mystery.log", UNRESOLVED_WORKER)])
        self.assertFalse(v.ok)
        self.assertIn("mystery.log", v.detail)

    def test_echo_only_log_does_not_pass(self):
        v = d.verify_from_logs("static", SB, [("x.log", COMMANDLINE_ECHO)])
        self.assertFalse(v.ok)
        self.assertEqual(v.signal, "none")

    def test_foreign_root_same_basename_fails_against_expected(self):
        # Full-path identity: same basename, different root, expected_dir pinned -> FAIL.
        foreign = SANDBOX_DDC.replace(ZEN + "/Data_AcProbeRunA1",
                                      "D:/Other/Zen/Data_AcProbeRunA1")
        v = d.verify_from_logs("gfx", SB, [("x.log", foreign)],
                               expected_dir=ZEN + "/Data_AcProbeRunA1")
        self.assertFalse(v.ok)

    def test_inconsistent_sandbox_dirs_across_logs_fail(self):
        # Two workers opened Data_<sandbox> under DIFFERENT roots -> not one cache.
        other = SANDBOX_DDC.replace(ZEN + "/Data_AcProbeRunA1", "E:/zen/Data_AcProbeRunA1")
        v = d.verify_from_logs("skeletal", SB, [("w0.log", SANDBOX_DDC),
                                                ("w1.log", other)])
        self.assertFalse(v.ok)
        self.assertIn("DIFFERENT", v.detail)

    def test_expected_dir_match_passes(self):
        v = d.verify_from_logs("gfx", SB, [("x.log", SANDBOX_DDC)],
                               expected_dir=ZEN + "/Data_AcProbeRunA1")
        self.assertTrue(v.ok)


class DirStatsTests(unittest.TestCase):
    def test_missing_dir_is_zero(self):
        self.assertEqual(d.dir_stats(os.path.join(tempfile.gettempdir(),
                                                  "nope_ddc_test_xyz")), (0, 0))
        self.assertEqual(d.dir_stats(None), (0, 0))

    def test_counts_files_and_bytes(self):
        with tempfile.TemporaryDirectory() as tmp:
            sub = os.path.join(tmp, "cas", "001")
            os.makedirs(sub)
            with open(os.path.join(sub, "a"), "w") as fh:
                fh.write("xxxxx")
            with open(os.path.join(tmp, "b"), "w") as fh:
                fh.write("yy")
            self.assertEqual(d.dir_stats(tmp), (2, 7))

    def test_stats_grew(self):
        self.assertTrue(d.stats_grew((1, 100), (1, 200)))   # more bytes
        self.assertTrue(d.stats_grew((1, 100), (2, 100)))   # more files
        self.assertFalse(d.stats_grew((2, 200), (2, 200)))  # unchanged


class VerifyByWriteTests(unittest.TestCase):
    def test_none_sandbox_dir_fails_with_reason(self):
        v = d.verify_by_write("skeletal", SB, None, (0, 0))
        self.assertFalse(v.ok)
        self.assertEqual(v.signal, "none")

    def test_pass_when_grew_during_phase(self):
        with tempfile.TemporaryDirectory() as tmp:
            before = d.dir_stats(tmp)               # (0, 0)
            with open(os.path.join(tmp, "blob"), "w") as fh:
                fh.write("x")
            v = d.verify_by_write("skeletal", SB, tmp, before)
            self.assertTrue(v.ok)
            self.assertEqual(v.signal, "filesystem")

    def test_fail_when_unchanged_during_phase(self):
        # A pre-populated dir the phase did not touch: before == after -> FAIL. This is
        # the Finding 3 case (the previous phase already filled it), which a backward
        # time window would have passed but a pre/post snapshot rejects.
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, "blob"), "w") as fh:
                fh.write("x")
            before = d.dir_stats(tmp)               # (1, 1) -- already populated
            v = d.verify_by_write("cook", SB, tmp, before)
            self.assertFalse(v.ok)
            self.assertIn("did NOT grow", v.detail)


if __name__ == "__main__":
    unittest.main()
