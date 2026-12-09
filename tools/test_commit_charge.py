#!/usr/bin/env python3
"""Tests for tools/commit_charge.py.

These exercise the pure threshold/formatting logic against synthetic
CommitStatus values, so they are deterministic and run on every platform
regardless of the machine's actual commit charge. The Windows-only
GlobalMemoryStatusEx path is not called here; on Windows the printed check
command is run once, read-only.

Run directly (as CI does):  python -B tools/test_commit_charge.py
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import commit_charge  # noqa: E402


class FractionTests(unittest.TestCase):
    def test_fraction_ratio(self) -> None:
        status = commit_charge.CommitStatus(committed_bytes=90, limit_bytes=100)
        self.assertAlmostEqual(status.fraction, 0.9)

    def test_zero_limit_is_safe(self) -> None:
        status = commit_charge.CommitStatus(committed_bytes=5, limit_bytes=0)
        self.assertEqual(status.fraction, 0.0)

    def test_worker_memory_uses_the_tighter_physical_or_commit_limit(self) -> None:
        for physical, commit in ((40, 30), (30, 40)):
            status = mock.Mock(ullAvailPhys=physical, ullAvailPageFile=commit)
            with mock.patch.object(commit_charge, "_memory_status", return_value=status):
                self.assertEqual(commit_charge.available_worker_memory(), 30)
        with mock.patch.object(commit_charge, "_memory_status", return_value=None):
            self.assertEqual(commit_charge.available_worker_memory(), 0)


class WarningTests(unittest.TestCase):
    def test_below_threshold_is_silent(self) -> None:
        status = commit_charge.CommitStatus(80, 100)
        self.assertIsNone(commit_charge.format_warning(status, 0.85))

    def test_at_threshold_warns(self) -> None:
        status = commit_charge.CommitStatus(85, 100)
        message = commit_charge.format_warning(status, 0.85)
        self.assertIsNotNone(message)
        assert message is not None
        self.assertIn("WARNING", message)
        self.assertIn("85%", message)
        # #3911: the warning hands over the check to run, not a guess at a service.
        self.assertIn(commit_charge.REMEDY, message)

    def test_above_threshold_reports_gib(self) -> None:
        gib = 1024 ** 3
        status = commit_charge.CommitStatus(100 * gib, 112 * gib)
        message = commit_charge.format_warning(status, 0.85)
        assert message is not None
        self.assertIn("100 of 112 GiB", message)


@unittest.skipUnless(sys.platform.startswith("win"), "the check is a Windows PowerShell pipeline")
class RemedyTests(unittest.TestCase):
    def test_remedy_lists_top_committers_with_their_services(self) -> None:
        # #3911: run the printed check as written; each row names its process and the
        # services it hosts (empty for a process that hosts none).
        result = subprocess.run(
            ["powershell", "-NoProfile", "-NonInteractive", "-Command",
             f"{commit_charge.REMEDY} | ConvertTo-Json"],
            capture_output=True, text=True, timeout=60, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = json.loads(result.stdout)
        rows = rows if isinstance(rows, list) else [rows]
        self.assertTrue(1 <= len(rows) <= 5, rows)
        for row in rows:
            self.assertEqual({"Name", "Id", "CommitGB", "Services"}, set(row), row)


class WarnEntryPointTests(unittest.TestCase):
    def test_warn_never_raises_when_unavailable(self) -> None:
        # commit_status() returns None off Windows; warn() must tolerate it.
        original = commit_charge.commit_status
        try:
            commit_charge.commit_status = lambda: None  # type: ignore[assignment]
            self.assertIsNone(commit_charge.warn())
        finally:
            commit_charge.commit_status = original  # type: ignore[assignment]


if __name__ == "__main__":
    unittest.main()
