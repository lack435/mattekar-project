"""The reader side of the bridge's durable diagnostic log (#1443).

Two things are worth covering without a client: that the reader still agrees with the
writer about where the logs live and what a line looks like (a drift there fails by
silently finding nothing, which is the worst failure mode a post-mortem tool can have),
and that each of the three ways a client can end is classified correctly from the file
alone. Everything here runs against fixture text in a temp directory."""
from __future__ import annotations

import os
import re
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "stack"))
import bridge_diag  # noqa: E402

HEADER_H = (ROOT / "bridge" / "src" / "diag_log.h").read_text(encoding="ascii")


def _define(name: str) -> str:
    """The value of a #define in diag_log.h, with surrounding quotes stripped."""
    m = re.search(r'^#define\s+' + name + r'\s+(.+?)\s*$', HEADER_H, re.M)
    assert m, name
    return m.group(1).strip().strip('"')


class FormatMirrorTests(unittest.TestCase):
    """The bridge writes these; stack/bridge_diag.py hard-codes the same values. Parse the
    value out of each side and compare -- the legitimate kind of source read, because a
    drift breaks the reader and nothing else would notice."""

    def test_format_version_matches(self) -> None:
        self.assertEqual(str(bridge_diag.LOG_FORMAT), _define("AC_DIAG_LOG_FORMAT"))

    def test_file_name_shape_matches(self) -> None:
        self.assertEqual(bridge_diag.LOG_PREFIX, _define("AC_DIAG_LOG_PREFIX"))
        self.assertEqual(bridge_diag.LOG_EXT, _define("AC_DIAG_LOG_EXT"))

    def test_exit_tag_matches(self) -> None:
        self.assertEqual(bridge_diag.EXIT_TAG, _define("AC_DIAG_EXIT_TAG"))

    def test_retention_matches(self) -> None:
        self.assertEqual(str(bridge_diag.LOG_KEEP), _define("AC_DIAG_LOG_KEEP"))

    def test_directory_matches(self) -> None:
        # The header spells it as a C string fragment appended to %USERPROFILE%, so its
        # separators arrive doubled.
        sep = chr(92)
        want = _define("AC_DIAG_LOG_DIR").replace(sep + sep, sep).strip(sep)
        self.assertEqual(bridge_diag.LOG_DIR_RELATIVE, want.replace(sep, os.sep))


START_TICK = 1_000_000
STATE = ("state (alive): frame 9182 in_world=1 render=sim_only cell 0x1234ABCD "
         "at 12.34 56.78 9.01 tick_age 4ms phase 'render-policy 2: window hide applied' "
         "0ms ago lost 0")


WINDOWS_ONLY = unittest.skipUnless(
    sys.platform == "win32",
    "process identity needs Win32; the log parsing these sit alongside is covered "
    "everywhere, and the identity path cannot be asked here at all")


def _filetime(pid: int) -> str:
    """The header's "<high>:<low>" creation stamp for a live pid (empty when unknown)."""
    if sys.platform != "win32":
        return ""
    from win32_support import _proc_creation_time
    value = _proc_creation_time(pid)
    return "" if value is None else f"{value >> 32}:{value & 0xFFFFFFFF}"


def _log(tmp: Path, pid: int, body: list[str], started: str | None = None,
         pid_created: str | None = None) -> Path:
    stamp = started or time.strftime("%Y-%m-%dT%H:%M:%S")
    path = tmp / f"{bridge_diag.LOG_PREFIX}{pid}-20260917-041233{bridge_diag.LOG_EXT}"
    header = [
        "=== acbridge diagnostic log ===",
        f"format {bridge_diag.LOG_FORMAT}",
        f"pid {pid}",
        f"pid_created {pid_created if pid_created is not None else _filetime(pid)}",
        "protocol 93",
        f"started {stamp} tick {START_TICK}",
        r"exe C:\Turbine\Asheron's Call\acclient.exe",
        "env AC_BRIDGE_SIM_ONLY=1 AC_BRIDGE_HIDE=1",
        "===",
    ]
    # newline="" so the CRLFs the bridge writes reach the file exactly once.
    with open(path, "w", encoding="ascii", newline="") as fh:
        fh.write("\r\n".join(header + body) + "\r\n")
    return path


class ClassificationTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="diaglog-"))
        self.addCleanup(lambda: __import__("shutil").rmtree(self.tmp, ignore_errors=True))
        real = bridge_diag.log_dir
        bridge_diag.log_dir = lambda: str(self.tmp)
        self.addCleanup(lambda: setattr(bridge_diag, "log_dir", real))
        # A pid that is certainly not running, so "no epitaph" resolves to vanished
        # rather than to a live session.
        self.dead_pid = 4_000_100

    def _report(self, body: list[str]) -> dict:
        _log(self.tmp, self.dead_pid, body)
        return bridge_diag.exit_report_logic()

    def test_a_clean_exit_is_reported_as_the_client_choosing_to_go(self) -> None:
        report = self._report([
            f"{START_TICK + 1000} 7 {STATE}",
            f"{START_TICK + 1200} 7 EXIT clean: DLL_PROCESS_DETACH with"
            " lpvReserved set (the process is exiting)",
            f"{START_TICK + 1200} 7   exit frame 0: acclient.exe+0x1a0e2c",
        ])
        self.assertEqual(report["reason"], "clean")
        self.assertIn("DLL_PROCESS_DETACH", report["detail"])
        self.assertEqual(report["phase"], "render-policy 2: window hide applied")

    def test_a_crash_carries_the_exception_and_the_minidump_path(self) -> None:
        report = self._report([
            f"{START_TICK + 900} 7 {STATE}",
            f"{START_TICK + 950} 7 EXIT crash: unhandled exception 0xC0000005 at"
            " acclient.exe+0x1a0e2c (flags 0x0, 2 parameter(s))",
            f"{START_TICK + 950} 7   minidump: C:" + chr(92) + "dumps" + chr(92) + "x.dmp",
        ])
        self.assertEqual(report["reason"], "crash")
        self.assertIn("0xC0000005", report["detail"])
        self.assertTrue(report["minidump"].endswith("x.dmp"))

    def test_no_epitaph_from_a_dead_pid_is_an_outside_termination(self) -> None:
        report = self._report([f"{START_TICK + 500} 7 {STATE}"])
        self.assertEqual(report["reason"], "vanished")
        self.assertIn("neither exit path ran", report["detail"])
        # The heartbeat is what bounds the death, so it must survive into the report.
        self.assertIn("in_world=1", report["state"])

    def test_an_exit_buried_above_its_own_detail_block_is_still_found(self) -> None:
        # Regression (found live, 2026-09-16): the exit record is followed by its detail
        # block -- a dozen stack frames and the minidump path -- so classifying from the
        # DISPLAYED tail pushed "EXIT clean" out of view and reported a graceful close as
        # a disappearance. Classification reads the whole log; tail only trims the excerpt.
        frames = [f"{START_TICK + 1200} 7   exit frame {i}: ntdll.dll+0x{i:x}"
                  for i in range(12)]
        _log(self.tmp, self.dead_pid, [
            f"{START_TICK + 1000} 7 {STATE}",
            f"{START_TICK + 1200} 7 EXIT clean: DLL_PROCESS_DETACH with lpvReserved set",
        ] + frames)
        report = bridge_diag.exit_report_logic(tail=4)
        self.assertEqual(report["reason"], "clean")
        self.assertEqual(report["phase"], "render-policy 2: window hide applied")
        self.assertEqual(len(report["lines"]), 4)      # the excerpt IS still trimmed
        self.assertEqual(report["line_count"], 14)

    def test_a_minidump_the_bridge_could_not_write_is_reported_as_absent(self) -> None:
        report = self._report([
            f"{START_TICK + 10} 7 EXIT crash: unhandled exception 0x80000003 at x",
            f"{START_TICK + 10} 7   minidump: (none)",
        ])
        self.assertIsNone(report["minidump"])

    def test_a_minidump_error_line_is_not_read_as_a_dump_path(self) -> None:
        # exit_watch.cpp logs "minidump error: ..." reason lines (#1488). Isolated here with
        # NO terminal "minidump:" line: if the reader wrongly matched the error prefix it
        # would surface the reason text as a dump path, so its absence is what proves the
        # prefix does not match _MINIDUMP.
        report = self._report([
            f"{START_TICK + 10} 7 EXIT crash: unhandled exception 0xC0000005 at x",
            f"{START_TICK + 10} 7   minidump error: rich write failed (err 0x8000FFFF); retrying minimal",
            f"{START_TICK + 10} 7   minidump error: minimal write failed (err 0x8000FFFF)",
        ])
        self.assertEqual(report["reason"], "crash")
        self.assertIsNone(report.get("minidump"))

    def test_a_dump_path_after_error_lines_is_still_read(self) -> None:
        # When the minimal retry succeeds, the terminal "minidump:" line carries the path
        # even though "minidump error:" lines precede it.
        report = self._report([
            f"{START_TICK + 10} 7 EXIT crash: unhandled exception 0xC0000005 at x",
            f"{START_TICK + 10} 7   minidump error: rich write failed (err 0x8000FFFF); retrying minimal",
            f"{START_TICK + 10} 7   minidump: C:" + chr(92) + "dumps" + chr(92) + "y.dmp",
        ])
        self.assertTrue(report["minidump"].endswith("y.dmp"))

    @WINDOWS_ONLY
    def test_a_live_writer_is_not_reported_as_an_exit(self) -> None:
        # The fixture carries this process's real creation stamp, so the pid pairs with
        # the identity the header recorded.
        _log(self.tmp, os.getpid(), [f"{START_TICK + 5} 7 {STATE}"])
        report = bridge_diag.exit_report_logic()
        self.assertEqual(report["reason"], "running")
        self.assertEqual(report["writer_identity"], "live")
        self.assertIsNone(bridge_diag.last_exit_summary())

    @WINDOWS_ONLY
    def test_a_recycled_pid_is_not_mistaken_for_the_original_writer(self) -> None:
        # A pid is not an identity: Windows reuses them. The live process holding this pid
        # was created at a different time than the header records, so it is NOT the writer
        # -- and calling it "still running" is the one answer this must never get wrong.
        _log(self.tmp, os.getpid(), [f"{START_TICK + 5} 7 {STATE}"],
             pid_created="12345:67890")
        report = bridge_diag.exit_report_logic()
        self.assertEqual(report["writer_identity"], "recycled")
        self.assertEqual(report["reason"], "vanished")

    @WINDOWS_ONLY
    def test_a_log_without_a_recorded_identity_says_it_is_unverified(self) -> None:
        # A log written by a bridge that predates the header field cannot be paired, so
        # the classification says so rather than quietly asserting the pid is enough.
        _log(self.tmp, os.getpid(), [f"{START_TICK + 5} 7 {STATE}"], pid_created="")
        report = bridge_diag.exit_report_logic()
        self.assertEqual(report["writer_identity"], "unverified")
        self.assertEqual(report["reason"], "running")
        self.assertIn("identity could not be confirmed", report["detail"])

    def test_an_ejected_bridge_is_not_reported_as_a_client_exit(self) -> None:
        # rebuild_bridge ejects without the client going anywhere. The log stops because
        # nothing is watching, not because the client died -- calling that an outside
        # termination would send someone hunting a crash that never happened.
        report = self._report([
            f"{START_TICK + 400} 7 {STATE}",
            f"{START_TICK + 450} 7 EXIT unloaded: the bridge was ejected; this client "
            "kept running, with nothing recording it from here",
        ])
        self.assertEqual(report["reason"], "unloaded")
        self.assertIn("ejected", report["detail"])
        self.assertIn("not a client exit", report["issue_markdown"])

    def test_ticks_are_resolved_to_wall_clock_against_the_header(self) -> None:
        started = "2026-09-17T04:12:33"
        _log(self.tmp, self.dead_pid, [
            f"{START_TICK + 5000} 7 {STATE}",
            f"{START_TICK + 5000} 7 EXIT clean: DLL_PROCESS_DETACH with lpvReserved set",
        ], started=started)
        report = bridge_diag.exit_report_logic()
        base = time.mktime(time.strptime(started, "%Y-%m-%dT%H:%M:%S"))
        self.assertAlmostEqual(report["exit_epoch"], base + 5.0, places=3)

    def test_an_empty_log_directory_says_so_instead_of_raising(self) -> None:
        report = bridge_diag.exit_report_logic()
        self.assertFalse(report["ok"])
        self.assertIn("no bridge diagnostic logs", report["error"])

    def test_the_newest_log_wins_and_a_pid_can_be_named(self) -> None:
        old = _log(self.tmp, 111, [f"{START_TICK} 7 EXIT clean: old"])
        os.utime(old, (time.time() - 600, time.time() - 600))
        _log(self.tmp, 222, [f"{START_TICK} 7 EXIT crash: newer"])
        self.assertEqual(bridge_diag.exit_report_logic()["pid"], 222)
        self.assertEqual(bridge_diag.exit_report_logic(pid=111)["pid"], 111)
        self.assertFalse(bridge_diag.exit_report_logic(pid=999)["ok"])

    def test_the_issue_block_carries_what_a_bug_report_needs(self) -> None:
        report = self._report([
            f"{START_TICK + 100} 7 {STATE}",
            f"{START_TICK + 120} 7 EXIT crash: unhandled exception 0xC0000005 at acclient.exe+0x1a",
        ])
        markdown = report["issue_markdown"]
        for needle in ("acclient exit report", "0xC0000005", "render-policy 2",
                       "AC_BRIDGE_SIM_ONLY=1", "in_world=1", str(self.dead_pid)):
            self.assertIn(needle, markdown)

    def test_a_log_with_mangled_line_endings_still_yields_its_header(self) -> None:
        # A log copied through a text-mode tool picks up doubled endings. The header is
        # the only thing that anchors a tick to wall-clock time, so losing it would
        # silently degrade every timestamp in the report rather than fail.
        path = _log(self.tmp, self.dead_pid, [
            f"{START_TICK + 300} 7 {STATE}",
            f"{START_TICK + 320} 7 EXIT clean: DLL_PROCESS_DETACH with lpvReserved set",
        ])
        raw = path.read_bytes().replace(b"\r\n", b"\r\r\n")
        path.write_bytes(raw)
        report = bridge_diag.exit_report_logic()
        self.assertEqual(report["reason"], "clean")
        self.assertEqual(report["protocol"], "93")
        self.assertIn("AC_BRIDGE_SIM_ONLY=1", report["env"])

    def test_an_unreadable_log_degrades_instead_of_raising(self) -> None:
        path = _log(self.tmp, self.dead_pid, [f"{START_TICK} 7 {STATE}"])
        path.unlink()
        path.mkdir()  # a directory where a file is expected
        self.assertEqual(bridge_diag.exit_report_logic()["ok"], False)


if __name__ == "__main__":
    unittest.main()
