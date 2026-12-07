"""Retail startup waits for the roster and retries a silent handshake only once."""

import os
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "stack"))
import preworld_startup  # noqa: E402


class StartupWaitTests(unittest.TestCase):
    def setUp(self):
        self.now = 0.0
        self.enterContext(patch.object(preworld_startup.time, "monotonic", lambda: self.now))
        self.enterContext(patch.object(preworld_startup.time, "sleep", self.advance))

    def advance(self, seconds):
        self.now += seconds

    def test_pending_cookie_without_sequence_stalls_at_fifteen_seconds(self):
        result = preworld_startup.wait_for_startup(lambda: ("cookie-pending", None), 60)
        self.assertEqual(result, ("stalled", None))
        self.assertEqual(self.now, 15.0)

    def test_traffic_resets_the_silence_interval(self):
        def observe():
            if 14.0 <= self.now < 16.0:
                return "waiting", None
            return "cookie-pending", None

        result = preworld_startup.wait_for_startup(observe, 30)
        self.assertEqual(result, ("timeout", None))
        self.assertEqual(self.now, 30)

    def test_roster_at_the_silence_boundary_prevents_a_retry(self):
        def observe():
            return ("ready" if self.now >= 15.0 else "cookie-pending"), None

        self.assertEqual(preworld_startup.wait_for_startup(observe, 60), ("ready", None))


@unittest.skipUnless(os.name == "nt", "ac_login binds Win32 at import")
class StartupRetryTests(unittest.TestCase):
    def setUp(self):
        self.enterContext(patch.object(sys, "path", [str(ROOT / "re/tools/frida"), *sys.path]))
        import ac_login

        self.login = ac_login
        self.args = SimpleNamespace(timeout=150.0, refuse_if_running=True, decal=False, bridge=True)
        self.start = self.enterContext(patch.object(ac_login, "_start_client",
                                                   side_effect=[(101, None), (202, None)]))
        self.wait = self.enterContext(patch.object(ac_login, "_wait_for_entry"))
        self.can_start = self.enterContext(patch.object(ac_login, "_can_start_client", return_value=True))
        self.lease = self.enterContext(patch.object(ac_login, "record_client_in_lease", return_value=True))
        self.close = self.enterContext(patch.object(ac_login, "_close_for_startup_retry", return_value=True))
        self.sleep = self.enterContext(patch.object(ac_login.time, "sleep"))
        self.enterContext(patch("builtins.print"))

    def launch(self):
        return self.login._launch_until_ready(self.args, None, [], True)

    def test_first_stall_closes_only_its_pid_and_retries(self):
        self.wait.side_effect = [("stalled", None), ("ready", None)]
        self.assertEqual(self.launch(), (202, None, None, 0))
        self.lease.assert_called_once_with(None)
        self.assertEqual(self.close.call_count, 1)
        self.assertEqual(self.close.call_args.args[0], 101)
        self.sleep.assert_called_once_with(5.0)
        self.assertEqual(self.can_start.call_count, 2)

    def test_second_stall_is_terminal(self):
        self.wait.return_value = "stalled", None
        self.assertEqual(self.launch(), (None, None, None, 1))
        self.assertEqual(self.start.call_count, 2)
        self.assertEqual(self.close.call_count, 1)

    def test_no_retry_if_close_cannot_confirm_exit(self):
        self.wait.return_value = "stalled", None
        self.close.return_value = False
        self.assertEqual(self.launch(), (None, None, None, 1))
        self.assertEqual(self.start.call_count, 1)
        self.assertEqual([entry.args for entry in self.lease.call_args_list], [(None,), (101,)])
        self.sleep.assert_not_called()

    def test_no_retry_on_disconnect(self):
        self.wait.return_value = "disconnected", None
        self.assertEqual(self.launch(), (None, None, None, 1))
        self.start.assert_called_once()
        self.close.assert_not_called()


if __name__ == "__main__":
    unittest.main()
