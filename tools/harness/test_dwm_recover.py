"""tools/dwm_recover.py (#4934): the task's request, its definition, and the trigger's wait."""

import os
import tempfile
import unittest
import xml.etree.ElementTree as ElementTree
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from tools import dwm_recover

TASK_NS = {"t": "http://schemas.microsoft.com/windows/2004/02/mit/task"}


class RequestTest(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory()
        self.path = Path(self.scratch.name) / "request.txt"

    def tearDown(self):
        self.scratch.cleanup()

    def test_the_request_lasts_until_its_run_finishes(self):
        dwm_recover.write_request("test", "abc123", self.path)
        mode, run_id, text = dwm_recover.read_request(self.path)
        self.assertEqual((mode, run_id), ("test", "abc123"))
        # While the run is going, a second trigger is refused rather than changing its mode.
        with self.assertRaises(dwm_recover.RequestPending):
            dwm_recover.write_request("restart", "second2", self.path)
        dwm_recover.finish_request(text, self.path)
        self.assertFalse(self.path.exists())

    def test_finishing_leaves_a_newer_request_alone(self):
        dwm_recover.write_request("test", "abc123", self.path)
        _mode, _run_id, text = dwm_recover.read_request(self.path)
        self.path.write_text("restart second2\n", encoding="ascii")
        dwm_recover.finish_request(text, self.path)
        dwm_recover.finish_request(None, self.path)  # a run started by hand read no request
        self.assertEqual(self.path.read_text(encoding="ascii"), "restart second2\n")

    def test_no_request_is_the_default_mode(self):
        # The task started by hand (Task Scheduler, a bare schtasks /run): dump, then restart.
        self.assertEqual(dwm_recover.read_request(self.path), ("dump-restart", "manual", None))

    def test_anything_else_is_refused(self):
        self.path.write_text("del C:\\ x&y\n", encoding="ascii")
        self.assertEqual(dwm_recover.read_request(self.path)[:2], ("invalid", "?"))
        with self.assertRaises(ValueError):
            dwm_recover.write_request("format", "abc", self.path)

    def test_a_pending_request_is_not_overwritten(self):
        dwm_recover.write_request("test", "first1", self.path)
        with self.assertRaises(dwm_recover.RequestPending):
            dwm_recover.write_request("restart", "second2", self.path)
        self.assertEqual(dwm_recover.read_request(self.path)[:2], ("test", "first1"))

    def test_a_stale_request_is_replaced(self):
        dwm_recover.write_request("test", "first1", self.path)
        old = self.path.stat().st_mtime - dwm_recover.STALE_REQUEST_S - 1
        os.utime(self.path, (old, old))
        dwm_recover.write_request("restart", "second2", self.path)
        self.assertEqual(dwm_recover.read_request(self.path)[:2], ("restart", "second2"))

    def test_an_invalid_request_runs_nothing(self):
        self.path.write_text("kill-everything 1\n", encoding="ascii")
        log = Path(self.scratch.name) / "log.txt"
        with mock.patch.object(dwm_recover, "REQUEST_PATH", self.path), \
                mock.patch.object(dwm_recover, "LOG_PATH", log), \
                mock.patch.object(dwm_recover, "processes", side_effect=AssertionError("ran")):
            self.assertEqual(dwm_recover.run(), 2)
        self.assertTrue(log.read_text(encoding="ascii").rstrip().endswith("Stopped"))
        self.assertFalse(self.path.exists())  # finished: the next trigger may run


class CaptureModesTest(unittest.TestCase):
    """dump and trace leave dwm.exe running."""

    def setUp(self):
        # GetSystemDirectory is Win32; the harness also runs on Linux.
        patcher = mock.patch.object(dwm_recover, "system_directory", return_value=Path("System32"))
        patcher.start()
        self.addCleanup(patcher.stop)

    def run_mode(self, mode, scratch, **patches):
        log = Path(scratch) / "logs" / "log.txt"
        untouched = mock.Mock()  # dwm.exe is never opened to end it
        untouched.OpenProcess.side_effect = AssertionError("opened dwm.exe")
        untouched.TerminateProcess.side_effect = AssertionError("ended dwm.exe")
        fakes = {"LOG_PATH": log, "this_session": mock.Mock(return_value=2),
                 "processes": mock.Mock(return_value=[(8380, 2, "dwm.exe")]),
                 "enable_debug_privilege": mock.Mock(return_value="enabled"),
                 "is_elevated": mock.Mock(return_value=True),
                 "dump_process": mock.Mock(return_value="wrote x.dmp (1 KB)"),
                 "_kernel32": mock.Mock(return_value=untouched), **patches}
        with mock.patch.multiple(dwm_recover, **fakes):
            code = dwm_recover.run_mode(mode, "feed1234")
        return code, log.read_text(encoding="ascii").splitlines()

    def test_dump_ends_nothing(self):
        with tempfile.TemporaryDirectory() as scratch:
            code, lines = self.run_mode("dump", scratch)
        self.assertEqual(code, 0)
        self.assertIn("dump: wrote x.dmp", lines[1])
        self.assertTrue(lines[-1].endswith("left running. Done"))

    def test_trace_records_after_the_dump_and_ends_nothing(self):
        with tempfile.TemporaryDirectory() as scratch:
            code, lines = self.run_mode("trace", scratch,
                                        record_trace=mock.Mock(return_value="wrote x.etl (40 MB, 15 s)"))
        self.assertEqual(code, 0)
        self.assertEqual([line.split("] ", 1)[1].split(":")[0] for line in lines[1:3]], ["dump", "trace"])
        self.assertTrue(lines[-1].endswith("left running. Done"))

    def test_a_capture_that_wrote_nothing_is_a_failure(self):
        refused = mock.Mock(return_value="wpr -start failed (1): The profiles are already running.")
        with tempfile.TemporaryDirectory() as scratch:
            code, lines = self.run_mode("trace", scratch, record_trace=refused)
        self.assertNotEqual(code, 0)
        # ". Stopped" is what trigger() reads as a failed run; dwm.exe was still left alone.
        self.assertTrue(lines[-1].endswith("left running. Stopped"))

    def test_a_trace_is_start_wait_stop(self):
        with tempfile.TemporaryDirectory() as scratch:
            target = Path(scratch) / "logs" / "t.etl"
            calls = []

            def run(command, **_kwargs):
                calls.append(command[1:])
                if command[1] == "-stop":
                    Path(command[2]).write_bytes(b"x" * (3 * 1024 * 1024))
                return SimpleNamespace(returncode=0, stdout="", stderr="")

            slept = []
            profile = Path(scratch) / "profile.wprp"
            said = dwm_recover.record_trace(target, seconds=15.0, run=run, sleep=slept.append, profile=profile)
            # The profile wpr is pointed at is the one this wrote, and it is well-formed XML.
            self.assertEqual(ElementTree.parse(profile).getroot().tag, "WindowsPerformanceRecorder")
        self.assertEqual(calls, [["-start", f"{profile}!DwmCpu", "-filemode"], ["-stop", str(target)]])
        self.assertEqual(slept, [15.0])
        self.assertIn("3 MB", said)

    def test_a_recording_already_running_is_left_alone(self):
        calls = []

        def run(command, **_kwargs):
            calls.append(command[1])
            return SimpleNamespace(returncode=1, stdout="", stderr="The profiles are already running.")

        with tempfile.TemporaryDirectory() as scratch:
            said = dwm_recover.record_trace(Path("unused.etl"), run=run, sleep=lambda _s: None,
                                            profile=Path(scratch) / "profile.wprp")
        self.assertEqual(calls, ["-start"])  # no stop, no cancel: the recording is not ours
        self.assertIn("already running", said)


class TaskDefinitionTest(unittest.TestCase):
    def test_on_demand_highest_privileges_as_the_user(self):
        xml = dwm_recover.task_xml("S-1-5-21-1", r"C:\Py & Co\pythonw.exe", r"C:\Program Files\Mattekar\dwm_recover.py")
        root = ElementTree.fromstring(xml.split("\n", 1)[1])  # ElementTree refuses the UTF-16 prolog on a str
        self.assertIsNone(root.find("t:Triggers", TASK_NS))
        principal = root.find("t:Principals/t:Principal", TASK_NS)
        self.assertEqual(principal.findtext("t:UserId", namespaces=TASK_NS), "S-1-5-21-1")
        self.assertEqual(principal.findtext("t:RunLevel", namespaces=TASK_NS), "HighestAvailable")
        self.assertEqual(principal.findtext("t:LogonType", namespaces=TASK_NS), "InteractiveToken")
        self.assertEqual(root.findtext("t:Settings/t:AllowStartOnDemand", namespaces=TASK_NS), "true")
        # A trigger during a run started by hand waits its turn rather than being dropped (IgnoreNew
        # would drop it while schtasks reports success).
        self.assertEqual(root.findtext("t:Settings/t:MultipleInstancesPolicy", namespaces=TASK_NS), "Queue")
        execute = root.find("t:Actions/t:Exec", TASK_NS)
        self.assertEqual(execute.findtext("t:Command", namespaces=TASK_NS), r"C:\Py & Co\pythonw.exe")
        self.assertEqual(execute.findtext("t:Arguments", namespaces=TASK_NS),
                         r'-I -S -B "C:\Program Files\Mattekar\dwm_recover.py" run')


class RuntimeCopyTest(unittest.TestCase):
    def test_copies_the_runtime_without_site_packages(self):
        with tempfile.TemporaryDirectory() as scratch:
            source = Path(scratch) / "python"
            for relative in ("python.exe", "pythonw.exe", "python314.dll", "readme.txt", "DLLs/_ctypes.pyd",
                             "Lib/os.py", "Lib/json/__init__.py", "Lib/json/__pycache__/x.pyc",
                             "Lib/site-packages/evil.py", "Lib/sitecustomize.py", "Lib/test/test_os.py", "Lib/email/test/data.txt",
                             "Scripts/pip.exe"):
                (source / relative).parent.mkdir(parents=True, exist_ok=True)
                (source / relative).write_text("x", encoding="ascii")
            target = Path(scratch) / "copy" / "python"
            (target / "stale").mkdir(parents=True)
            interpreter = dwm_recover.copy_runtime(source, target)
            copied = sorted(str(path.relative_to(target)).replace("\\", "/")
                            for path in target.rglob("*") if path.is_file())
        self.assertEqual(interpreter, target / "pythonw.exe")
        # Only the top-level skips apply: email/test is part of the package, not the test suite.
        self.assertEqual(copied, ["DLLs/_ctypes.pyd", "Lib/email/test/data.txt", "Lib/json/__init__.py",
                                  "Lib/os.py", "python.exe", "python314.dll", "pythonw.exe"])


class TriggerTest(unittest.TestCase):
    def test_waits_for_its_own_final_line(self):
        with tempfile.TemporaryDirectory() as scratch:
            log = Path(scratch) / "log.txt"
            request = Path(scratch) / "request.txt"

            def start(*args):
                # The task's lines, after an older run's: only the triggered run's count.
                log.write_text("[old00000] test: opened dwm.exe. Done\n"
                               "[feed1234] test: session 2, dwm.exe pid 8380, elevated True\n"
                               "[feed1234] test: opened dwm.exe for dump and terminate; a restart would work. Done\n",
                               encoding="ascii")
                return SimpleNamespace(returncode=0, stdout="", stderr="")

            echoed = []
            with mock.patch.object(dwm_recover, "LOG_PATH", log), \
                    mock.patch.object(dwm_recover, "REQUEST_PATH", request), \
                    mock.patch.object(dwm_recover, "schtasks", side_effect=start), \
                    mock.patch.object(dwm_recover.uuid, "uuid4", return_value=SimpleNamespace(hex="feed1234cafe")):
                self.assertEqual(dwm_recover.trigger("test", wait_s=5, echo=echoed.append), 0)
            self.assertEqual(request.read_text(encoding="ascii"), "test feed1234\n")
            self.assertEqual(len([line for line in echoed if "[feed1234]" in line]), 2)
            self.assertFalse(any("old00000" in line for line in echoed))

    def test_a_restart_that_times_out_is_a_failure(self):
        with tempfile.TemporaryDirectory() as scratch:
            log = Path(scratch) / "log.txt"

            def start(*args):
                log.write_text("[feed1234] ended dwm.exe pid 8380; waiting for Winlogon to start a new one\n"
                               "[feed1234] no new dwm.exe within 15 s (the old one may still be exiting). Stopped\n",
                               encoding="ascii")
                return SimpleNamespace(returncode=0, stdout="", stderr="")

            with mock.patch.object(dwm_recover, "LOG_PATH", log), \
                    mock.patch.object(dwm_recover, "REQUEST_PATH", Path(scratch) / "request.txt"), \
                    mock.patch.object(dwm_recover, "schtasks", side_effect=start), \
                    mock.patch.object(dwm_recover.uuid, "uuid4", return_value=SimpleNamespace(hex="feed1234cafe")):
                self.assertEqual(dwm_recover.trigger("restart", wait_s=5, echo=lambda line: None), 1)

    def test_a_second_trigger_waits_for_the_first(self):
        with tempfile.TemporaryDirectory() as scratch:
            request = Path(scratch) / "request.txt"
            dwm_recover.write_request("test", "first1", request)
            echoed = []
            with mock.patch.object(dwm_recover, "REQUEST_PATH", request), \
                    mock.patch.object(dwm_recover, "schtasks", side_effect=AssertionError("started")):
                self.assertEqual(dwm_recover.trigger("restart", echo=echoed.append), 1)
            self.assertIn("pending", echoed[0])
            self.assertEqual(request.read_text(encoding="ascii"), "test first1\n")

    def test_not_installed_says_how(self):
        with tempfile.TemporaryDirectory() as scratch:
            failed = SimpleNamespace(returncode=1, stdout="", stderr="ERROR: The system cannot find the file specified.")
            echoed = []
            with mock.patch.object(dwm_recover, "REQUEST_PATH", Path(scratch) / "request.txt"), \
                    mock.patch.object(dwm_recover, "schtasks", return_value=failed):
                self.assertEqual(dwm_recover.trigger(echo=echoed.append), 1)
            self.assertIn("install", echoed[0])
            self.assertFalse((Path(scratch) / "request.txt").exists())


if __name__ == "__main__":
    unittest.main()
