"""A client blocked on a native dialog is named by window_state and answered by restart_client's
dialog pass (#3937), tested against real message boxes in a helper process.

The boxes open on a private, never-shown desktop that the test creates, and the test looks for and answers them from
a thread attached to it. On the user's own desktop (mirrored into the remote inbox) each harness run flashed a
"Game Error" modal that took the foreground from whatever they were typing in and played its sound.

Windows-only: stack_process binds kernel32/user32 at import."""
import ctypes
import os
import subprocess
import sys
import time
import unittest
import uuid
from concurrent.futures import ThreadPoolExecutor
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "stack"))

TITLE = "Game Error"
TEXT = "This program will not run in 256 color display modes."
STARTUP_ERROR = "There is a client already running on this machine."
# No icon: the retail box carries MB_ICONERROR, but the icon is what plays the Critical Stop sound (measured on the
# speaker meter: 0.28 peak with it, silence without), and the tests read only the title, text and buttons.
MB_OK, MB_YESNO = 0x0, 0x4
GENERIC_ALL = 0x10000000

# The helper attaches its thread to the test's desktop before it shows the box; exit 96 when it cannot, so the box
# never opens on the user's desktop instead.
_HELPER = """import ctypes, sys
# This helper needs no text input. Disable IME before opening its first window so Windows
# cannot add hidden input indicator or language-bar windows to the single-dialog fixture.
ctypes.windll.imm32.ImmDisableIME(ctypes.c_uint32(-1))
user32 = ctypes.windll.user32
user32.OpenDesktopW.restype = ctypes.c_void_p
user32.SetThreadDesktop.argtypes = [ctypes.c_void_p]
desktop = user32.OpenDesktopW(sys.argv[4], 0, False, 0x10000000)
if not desktop or not user32.SetThreadDesktop(desktop):
    sys.exit(96)
sys.exit(user32.MessageBoxW(None, sys.argv[1], sys.argv[2], int(sys.argv[3])))
"""


def _helper(style, desktop, text):
    """A process showing one message box on `desktop`; it exits with the box's answer (IDOK is 1)."""
    return [sys.executable, "-c", _HELPER, text, TITLE, str(style), desktop]


@unittest.skipUnless(os.name == "nt", "stack_process binds Win32 at import")
class ClientDialogTests(unittest.TestCase):
    def setUp(self):
        import stack_process
        import stack_tools
        import stack_client_close
        self.stack_process = stack_process
        self.stack_tools = stack_tools
        self.client_close = stack_client_close
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        user32.CreateDesktopW.restype = ctypes.c_void_p
        user32.CreateDesktopW.argtypes = [ctypes.c_wchar_p, ctypes.c_wchar_p, ctypes.c_void_p, ctypes.c_uint,
                                          ctypes.c_uint, ctypes.c_void_p]
        user32.SetThreadDesktop.argtypes = [ctypes.c_void_p]
        user32.CloseDesktop.argtypes = [ctypes.c_void_p]
        # One desktop per test, so parallel harness workers never share one. It is created and attached on a worker
        # thread (one that owns no windows), never the test's own thread: CreateDesktopW can attach its caller, and
        # CloseDesktop fails while any thread of this process still uses the desktop.
        user32.GetThreadDesktop.restype = ctypes.c_void_p
        user32.GetThreadDesktop.argtypes = [ctypes.c_uint]
        kernel32 = ctypes.WinDLL("kernel32")
        self.desktop = f"mattekar-dialog-test-{os.getpid()}-{uuid.uuid4().hex[:8]}"
        created, original = [], []

        def attach():
            original.append(user32.GetThreadDesktop(kernel32.GetCurrentThreadId()))
            handle = user32.CreateDesktopW(self.desktop, None, None, 0, GENERIC_ALL, None)
            if not handle:
                raise OSError(ctypes.get_last_error(), "CreateDesktopW failed")
            created.append(handle)
            if not user32.SetThreadDesktop(handle):
                raise OSError(ctypes.get_last_error(), "SetThreadDesktop failed")

        def detach():
            if not user32.SetThreadDesktop(original[0]):
                raise OSError(ctypes.get_last_error(), "SetThreadDesktop back failed")
        # The test's enumeration and posted answers run on this thread, attached to the private desktop.
        self.on_desktop = ThreadPoolExecutor(max_workers=1, initializer=attach)

        def close():
            # The worker returns to its own desktop before the pool ends, so nothing of this process still uses
            # the private one when it is closed (CloseDesktop fails with ERROR_BUSY otherwise).
            try:
                if created:
                    self.on_desktop.submit(detach).result()
            finally:
                self.on_desktop.shutdown()
            for handle in created:
                self.assertTrue(user32.CloseDesktop(handle), f"CloseDesktop failed ({ctypes.get_last_error()})")
        self.addCleanup(close)
        self.on_desktop.submit(int).result()  # create it now: a failed attach breaks the pool and fails here

    def _run(self, fn, *args):
        return self.on_desktop.submit(fn, *args).result()

    def _show(self, style, text=TEXT):
        helper = subprocess.Popen(_helper(style, self.desktop, text), stdin=subprocess.DEVNULL,
                                  creationflags=subprocess.CREATE_NO_WINDOW)
        self.addCleanup(self._stop, helper)
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            state = self._run(self.stack_process.window_state, helper.pid)
            if state["dialogs"]:
                return helper, state["dialogs"]
            self.assertIsNone(helper.poll(), "the helper exited before showing its dialog")
            time.sleep(0.05)
        self.fail("the helper's dialog never appeared")

    @staticmethod
    def _stop(helper):
        if helper.poll() is None:
            helper.kill()  # the helper, never a client
        helper.wait()

    def test_an_ok_only_dialog_is_named_and_answered(self):
        helper, dialogs = self._show(MB_OK)
        self.assertEqual([{"title": TITLE, "text": TEXT, "buttons": ["OK"]}], dialogs)
        self.assertEqual(f"{TITLE}: {TEXT}", self.stack_process.describe_dialogs(dialogs))

        state = {}
        self.assertTrue(self._run(self.stack_tools._answer_client_dialogs, helper.pid, state))
        self.assertEqual(1, helper.wait(timeout=10), "the dialog was not answered with OK")
        self.assertEqual([{"title": TITLE, "text": TEXT}], state["answered"])
        self.assertEqual([], state["left"])
        # Gone now: nothing new.
        self.assertFalse(self._run(self.stack_tools._answer_client_dialogs, helper.pid, state))

    def test_a_dialog_with_a_choice_is_reported_and_left_up(self):
        # Its WM_CLOSE would be its cancel answer: a choice that is not restart_client's to make.
        helper, dialogs = self._show(MB_YESNO)
        self.assertEqual(["Yes", "No"], dialogs[0]["buttons"])
        state = {}
        self.assertTrue(self._run(self.stack_tools._answer_client_dialogs, helper.pid, state))
        for _ in range(8):  # past the ~2 s resend
            self._run(self.stack_tools._answer_client_dialogs, helper.pid, state)
        time.sleep(0.5)
        self.assertIsNone(helper.poll(), "a Yes/No dialog was answered")
        self.assertEqual([], state["answered"])
        self.assertEqual([{"title": TITLE, "text": TEXT, "buttons": ["Yes", "No"]}], state["left"])

    def test_restart_acknowledges_a_modal_only_startup_error(self):
        helper, _ = self._show(MB_OK, STARTUP_ERROR)
        with mock.patch.object(self.stack_tools, "client_pids",
                               side_effect=lambda: [helper.pid] if helper.poll() is None else []), \
                mock.patch.object(self.client_close, "client_pids",
                                  side_effect=lambda: [helper.pid] if helper.poll() is None else []), \
                mock.patch.object(self.client_close, "_shmem_status", return_value={}), \
                mock.patch.object(self.stack_tools, "_clear_frida_quarantine", return_value={"ok": True}), \
                mock.patch.object(self.stack_tools, "_force_kill_windowless") as force:
            result = self._run(lambda: self.stack_tools.restart_client_logic(
                confirm=True, relaunch=False, pid=helper.pid))
            force.assert_not_called()
        self.assertTrue(result["ok"], result)
        self.assertTrue(result["closed"], result)
        self.assertEqual([{"title": TITLE, "text": STARTUP_ERROR}], result["dialogs_answered"])
        self.assertEqual(1, helper.wait(timeout=2))

    def test_restart_leaves_other_modals_and_live_sessions_alone(self):
        box = {"pid": 1, "hwnd": 77, "title": TITLE, "text": STARTUP_ERROR, "buttons": ["OK"]}
        for dialog, windows, status in (
                ({**box, "text": TEXT}, [77], {}),
                ({**box, "buttons": ["Yes", "No"]}, [77], {}),
                (box, [77, 78], {}),
                (box, [77], {"writer_pid": 1, "in_world": True})):
            with self.subTest(dialog=dialog, windows=windows, status=status), \
                    mock.patch.object(self.client_close, "_pin_process", return_value=(1, 1)), \
                    mock.patch.object(self.client_close._kernel32, "CloseHandle"), \
                    mock.patch.object(self.client_close, "process_dialogs", return_value=[dialog]), \
                    mock.patch.object(self.client_close, "_pid_windows", return_value=windows), \
                    mock.patch.object(self.client_close, "_shmem_status", return_value=status), \
                    mock.patch.object(self.client_close._user32, "PostMessageW") as post:
                self.assertIsNone(self.stack_tools._close_startup_error(1))
                post.assert_not_called()

    def test_only_an_ok_box_counts_as_an_acknowledgement(self):
        for buttons, expected in ((["OK"], True), (["Ok"], True), (["Cancel"], False),
                                  (["Yes", "No"], False), (["OK", "Cancel"], False), ([], False)):
            with self.subTest(buttons=buttons):
                self.assertEqual(expected, self.stack_process.is_acknowledgement({"buttons": buttons}))

    def test_a_handle_that_disappears_and_returns_is_a_new_dialog(self):
        # Windows recycles window handles, so the client's next dialog can reuse one.
        box = {"pid": 1, "hwnd": 77, "title": TITLE, "text": TEXT, "buttons": ["OK"]}
        polls = iter([[box], [], [box]])
        state = {}
        with mock.patch.object(self.client_close, "process_dialogs", lambda pids: next(polls)), \
                mock.patch.object(self.client_close._user32, "PostMessageW") as post:
            self.assertTrue(self.stack_tools._answer_client_dialogs(1, state))
            self.assertFalse(self.stack_tools._answer_client_dialogs(1, state))
            self.assertTrue(self.stack_tools._answer_client_dialogs(1, state))
        self.assertEqual(2, post.call_count)
        self.assertEqual(2, len(state["answered"]))


if __name__ == "__main__":
    unittest.main()
