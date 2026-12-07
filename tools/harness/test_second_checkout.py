"""A second full checkout on one machine keeps its own nightly and project lock.

Each checkout registers a nightly named after its own path and treats only an editor of its own
uproject as holding the project. Its editor MCP port is test_editor_mcp_port.py (private).
"""
import sys
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
for entry in (ROOT, ROOT / "tools"):
    if str(entry) not in sys.path:
        sys.path.insert(0, str(entry))

import bootstrap  # noqa: E402
import setup_and_refresh  # noqa: E402
from tools.rendition import cookless_content_pack_v1 as cookless_pack  # noqa: E402


class NightlyTaskTest(unittest.TestCase):
    def test_each_checkout_gets_its_own_task_name(self):
        first = bootstrap.nightly_task_name(r"C:\src\mattekar")
        second = bootstrap.nightly_task_name(r"D:\src\mattekar")
        self.assertNotEqual(first, second)
        # Paths that flatten alike still get their own task.
        self.assertNotEqual(bootstrap.nightly_task_name(r"C:\src\my repo\mattekar"),
                            bootstrap.nightly_task_name(r"C:\src\my_repo\mattekar"))
        for name in (first, second):
            self.assertTrue(name.startswith(bootstrap.LEGACY_NIGHTLY_TASK + " ("))
            self.assertNotIn("\\", name)  # a backslash is a Task Scheduler folder

    def test_nightly_time_accepts_hh_mm_only(self):
        self.assertEqual(bootstrap.nightly_time("4:30"), "04:30")
        for bad in ("24:00", "4", "04:7", "noon"):
            with self.assertRaises(bootstrap.argparse.ArgumentTypeError):
                bootstrap.nightly_time(bad)

    def test_legacy_task_is_retired_only_when_it_runs_this_checkout(self):
        xml = ("<Exec><Command>\"C:\\Python\\python.exe\"</Command><Arguments>&quot;C:\\Src\\Mattekar\\"
               "tools\\setup_and_refresh.py&quot; --nightly-log</Arguments></Exec>")
        self.assertTrue(bootstrap.task_runs_script(xml, r"c:/src/mattekar/tools/setup_and_refresh.py"))
        self.assertFalse(bootstrap.task_runs_script(xml, r"D:\src\mattekar\tools\setup_and_refresh.py"))

        # The real document: namespaced, with entities a path may carry (&amp;).
        real = ('<?xml version="1.0" encoding="UTF-16"?><Task xmlns="http://schemas.microsoft.com/windows/'
                r'2004/02/mit/task"><Actions><Exec><Command>"C:\py\python.exe"</Command><Arguments>"C:\R&amp;D'
                r'\mattekar\tools\setup_and_refresh.py" --nightly-log</Arguments></Exec></Actions></Task>')
        self.assertTrue(bootstrap.task_runs_script(real, r"C:\R&D\mattekar\tools\setup_and_refresh.py"))
        # A path that merely ends like this one is another checkout's; garbage is never retired.
        self.assertFalse(bootstrap.task_runs_script(real, r"D\mattekar\tools\setup_and_refresh.py"))
        self.assertFalse(bootstrap.task_runs_script("not xml", r"C:\src\mattekar\tools\setup_and_refresh.py"))

        query = mock.Mock(returncode=0, stdout=xml)
        with mock.patch.object(bootstrap, "SETUP_REFRESH", r"D:\src\mattekar\tools\setup_and_refresh.py"), \
                mock.patch.object(bootstrap.subprocess, "run", return_value=query), \
                mock.patch.object(bootstrap.p, "run") as run:
            bootstrap.retire_legacy_nightly()
        run.assert_not_called()
        with mock.patch.object(bootstrap, "SETUP_REFRESH", r"C:\src\mattekar\tools\setup_and_refresh.py"), \
                mock.patch.object(bootstrap.subprocess, "run", return_value=query), \
                mock.patch.object(bootstrap.p, "run", return_value=0) as run, \
                mock.patch.object(bootstrap.p, "log"):
            bootstrap.retire_legacy_nightly()
        self.assertEqual(run.call_args.args[0],
                         ["schtasks", "/delete", "/f", "/tn", bootstrap.LEGACY_NIGHTLY_TASK])


class EditorHoldsProjectTest(unittest.TestCase):
    OURS = r"C:\src\mattekar\ue\Mattekar.uproject"

    def opens(self, command_line):
        return cookless_pack._command_line_opens_project(command_line, self.OURS)

    def test_this_checkouts_editor_counts_however_the_path_is_spelled(self):
        self.assertTrue(self.opens(r'"C:\src\mattekar\engine\UnrealEditor.exe" "C:\src\mattekar\ue\Mattekar.uproject" -unattended'))
        self.assertTrue(self.opens("UnrealEditor.exe c:/Src/Mattekar/ue/../ue/mattekar.uproject"))

    def test_another_checkouts_editor_does_not_count(self):
        self.assertFalse(self.opens(r'"D:\src\mattekar\engine\UnrealEditor.exe" "D:\src\mattekar\ue\Mattekar.uproject"'))
        self.assertFalse(self.opens(r"UnrealEditor.exe C:\src\other\ue\Mattekar.uproject"))
        self.assertFalse(self.opens("UnrealEditor.exe SomeOther.uproject"))

    def test_an_option_form_project_path_is_read_after_its_equals(self):
        self.assertFalse(self.opens(r"UnrealEditor.exe -project=D:\src\other\ue\Mattekar.uproject"))
        self.assertFalse(self.opens(r'UnrealEditor.exe "-project=D:\src\other\ue\Mattekar.uproject"'))
        self.assertTrue(self.opens(r"UnrealEditor.exe -project=C:\src\mattekar\ue\Mattekar.uproject"))
        # An '=' inside a path is part of it, not an option separator.
        self.assertFalse(self.opens(r'UnrealEditor.exe "D:\src\other=clone\ue\Mattekar.uproject"'))

    def test_a_relative_project_cannot_be_told_apart_so_it_counts(self):
        self.assertTrue(self.opens(r"UnrealEditor.exe ue\Mattekar.uproject"))

    def test_editor_holds_project_reads_one_command_line_per_editor(self):
        out = (r'"D:\src\mattekar\engine\UnrealEditor.exe" "D:\src\mattekar\ue\Mattekar.uproject"' + "\n")
        with mock.patch.object(cookless_pack.subprocess, "run", return_value=mock.Mock(stdout=out)):
            self.assertFalse(cookless_pack._editor_holds_project(self.OURS))
            self.assertTrue(cookless_pack._editor_holds_project(r"D:\src\mattekar\ue\Mattekar.uproject"))

    def test_precompute_guard_ignores_another_checkouts_run(self):
        other = mock.Mock(returncode=0, stderr="", stdout=(
            r'4242|"D:\src\mattekar\engine\UnrealEditor-Cmd.exe" "D:\src\mattekar\ue\Mattekar.uproject" -run=X'
            "\n"))
        with mock.patch.object(setup_and_refresh.os, "name", "nt"), \
                mock.patch.object(setup_and_refresh.subprocess, "run", return_value=other):
            self.assertFalse(setup_and_refresh._process_running_with("-run=X", project=self.OURS))
            self.assertTrue(setup_and_refresh._process_running_with(
                "-run=X", project=r"D:\src\mattekar\ue\Mattekar.uproject"))


if __name__ == "__main__":
    unittest.main()
