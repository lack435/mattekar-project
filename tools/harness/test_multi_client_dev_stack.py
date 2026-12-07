"""Two checkouts on one machine, each with its own live client (#4718).

A checkout's bridge instance comes from AC_BRIDGE_INSTANCE, else its own settings file, else 0.
Each instance has its own client slot, remembers its own account, refuses an account another
instance has in-world, and never counts another instance's client as its own.
"""
import importlib
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import unittest
from contextlib import contextmanager
from pathlib import Path
from unittest import mock
from uuid import uuid4

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "stack"))

import checkout_settings  # noqa: E402


class CheckoutSettingsTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.ini = checkout_settings.user_layer(self.root)
        env = mock.patch.dict(os.environ, {}, clear=False)
        env.start()
        self.addCleanup(env.stop)
        os.environ.pop(checkout_settings.INSTANCE_ENV, None)

    def test_an_unconfigured_checkout_is_instance_zero_on_port_8000(self):
        self.assertEqual(checkout_settings.bridge_instance(self.root), 0)
        self.assertEqual(checkout_settings.editor_mcp_port(self.root), 8000)

    def test_the_checkout_setting_then_the_environment_decide_the_instance(self):
        checkout_settings.write_setting(self.ini, checkout_settings.CHECKOUT_SECTION,
                                        checkout_settings.BRIDGE_INSTANCE_KEY, "1")
        self.assertEqual(checkout_settings.bridge_instance(self.root), 1)
        with mock.patch.dict(os.environ, {checkout_settings.INSTANCE_ENV: "3"}):
            self.assertEqual(checkout_settings.bridge_instance(self.root), 3)
        with mock.patch.dict(os.environ, {checkout_settings.INSTANCE_ENV: "16"}):
            with self.assertRaises(ValueError):
                checkout_settings.bridge_instance(self.root)
        # A value the bridge would refuse in the file is ignored rather than guessed at.
        checkout_settings.write_setting(self.ini, checkout_settings.CHECKOUT_SECTION,
                                        checkout_settings.BRIDGE_INSTANCE_KEY, "99")
        self.assertEqual(checkout_settings.bridge_instance(self.root), 0)

    def test_writing_keeps_the_editors_other_settings(self):
        self.ini.parent.mkdir(parents=True)
        # The CRLF file the editor writes, byte for byte.
        self.ini.write_bytes(("[/Script/UnrealEd.EditorLoadingSavingSettings]\r\nbAutoSave=True\r\n"
                              f"[{checkout_settings.MCP_SETTINGS_SECTION}]\r\nServerPortNumber=8000\r\n"
                              "bAutoStartServer=True\r\n").encode("utf-8"))
        checkout_settings.write_setting(self.ini, checkout_settings.MCP_SETTINGS_SECTION,
                                        checkout_settings.MCP_PORT_KEY, "8010")
        checkout_settings.write_setting(self.ini, checkout_settings.CHECKOUT_SECTION,
                                        checkout_settings.BRIDGE_INSTANCE_KEY, "1")
        raw = self.ini.read_bytes()
        self.assertNotIn(b"\r\r\n", raw)            # line endings stay CRLF, never doubled
        # Five lines in, plus a blank line and the new two-line section; a second write
        # reading doubled endings as blank lines would grow this.
        self.assertEqual(raw.count(b"\r\n"), 8)
        text = raw.decode("utf-8")
        self.assertIn("bAutoSave=True", text)
        self.assertIn("bAutoStartServer=True", text)
        self.assertEqual(text.count("ServerPortNumber"), 1)
        self.assertEqual(checkout_settings.editor_mcp_port(self.root), 8010)
        self.assertEqual(checkout_settings.bridge_instance(self.root), 1)
        checkout_settings.write_setting(self.ini, checkout_settings.CHECKOUT_SECTION,
                                        checkout_settings.BRIDGE_INSTANCE_KEY, None)
        self.assertEqual(checkout_settings.bridge_instance(self.root), 0)
        self.assertIn("bAutoSave=True", self.ini.read_text(encoding="utf-8"))

    def test_the_editor_reads_the_same_section_and_key(self):
        # Mirror check: AcBridgeInstance.cpp's fallback and this module name one setting.
        cpp = (REPO / "ue" / "Plugins" / "AcBridge" / "Source" / "AcBridge" / "Private"
               / "AcBridgeInstance.cpp").read_text(encoding="ascii")
        section = re.search(r'CheckoutSection\s*=\s*TEXT\("([^"]+)"\)', cpp).group(1)
        key = re.search(r'BridgeInstanceKey\s*=\s*TEXT\("([^"]+)"\)', cpp).group(1)
        self.assertEqual(section, checkout_settings.CHECKOUT_SECTION)
        self.assertEqual(key, checkout_settings.BRIDGE_INSTANCE_KEY)


class InstanceLeaseTest(unittest.TestCase):
    """The per-instance client slot and account rules in credential_store."""

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mattekar-instances-")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        env = mock.patch.dict(os.environ, {"AC_ACCOUNTS_FILE": os.path.join(self.tmp, "accounts.json"),
                                           checkout_settings.INSTANCE_ENV: "0"})
        env.start()
        self.addCleanup(env.stop)
        for name in ("AC_ACCOUNT", "AC_PASSWORD", "AC_CHAR", "MATTEKAR_MCP_OWNER_PID"):
            os.environ.pop(name, None)
        import credential_store
        self.cs = importlib.reload(credential_store)

    def as_instance(self, instance):
        return mock.patch.dict(os.environ, {checkout_settings.INSTANCE_ENV: str(instance)})

    def test_each_instance_has_its_own_slot(self):
        with self.as_instance(0):
            ok0, _ = self.cs.claim_client_lease("default", account="Re")
        with self.as_instance(1):
            ok1, lease1 = self.cs.claim_client_lease("alt", account="DanTwo")
            self.assertEqual(self.cs.client_lease_holder()["account"], "DanTwo")
            self.assertEqual(set(self.cs.other_instance_leases()), {0})
        self.assertTrue(ok0)
        self.assertTrue(ok1)
        self.assertEqual(lease1["instance"], 1)
        self.assertTrue(os.path.isfile(self.cs.LEASE_FILE))
        self.assertTrue(os.path.isfile(self.cs.lease_file(1)))
        with self.as_instance(1):
            again, holder = self.cs.claim_client_lease("alt", account="DanTwo")
        self.assertFalse(again)                    # one client per instance, as before
        self.assertNotIn("conflict", holder)

    def test_an_account_in_world_on_another_instance_is_refused(self):
        with self.as_instance(0):
            self.assertTrue(self.cs.claim_client_lease("default", account="Re")[0])
        with self.as_instance(1):
            ok, holder = self.cs.claim_client_lease("other", account="re")
        self.assertFalse(ok)
        self.assertEqual(holder["conflict"], "account")
        self.assertEqual(holder["instance"], 0)

    def test_a_lease_that_does_not_say_its_account_conflicts_with_any(self):
        with self.as_instance(0):
            self.assertTrue(self.cs.claim_client_lease("default", account=None)[0])
        with self.as_instance(1):
            ok, holder = self.cs.claim_client_lease("alt", account="DanTwo")
        self.assertFalse(ok)
        self.assertEqual(holder["conflict"], "account")

    def test_each_instance_remembers_its_own_account(self):
        self.cs.put_profile("default", "Re", "Re")
        self.cs.put_profile("alt", "DanTwo", "DanTwo")
        with self.as_instance(1):
            self.cs.select_profile("alt")
            self.assertEqual(self.cs.active_profile(self.cs.load_index()), "alt")
        # The first checkout's choice (the machine-wide one) is untouched by the second's.
        with self.as_instance(0):
            self.assertEqual(self.cs.active_profile(self.cs.load_index()), "default")
        # A further instance with no selection of its own falls back to the machine-wide one.
        with self.as_instance(2):
            self.assertEqual(self.cs.active_profile(self.cs.load_index()), "default")
        with open(self.cs.INDEX_FILE, encoding="utf-8") as fh:
            self.assertEqual(json.load(fh)["active_by_instance"], {"1": "alt"})

    def test_a_further_checkouts_own_choice_beats_user_wide_environment_credentials(self):
        self.cs.put_profile("alt", "DanTwo", "DanTwo")
        environment = {"AC_ACCOUNT": "Re", "AC_PASSWORD": "x", "AC_CHAR": "Re"}
        with mock.patch.dict(os.environ, environment),                 mock.patch.object(self.cs, "vault_read", return_value=("DanTwo", "secret")):
            with self.as_instance(1):
                self.assertEqual(self.cs.resolve()[0]["AC_ACCOUNT"], "Re")  # no choice yet
                self.cs.select_profile("alt")
                creds, source = self.cs.resolve()
                self.assertEqual((creds["AC_ACCOUNT"], source), ("DanTwo", "profile:alt"))
            with self.as_instance(0):                                # unchanged for the first
                self.assertEqual(self.cs.resolve()[1], "environment")

    def test_the_editor_reads_the_same_lease_name(self):
        # Mirror check: AcLocalSettingsScope.cpp formats instance n's lease as this module does.
        cpp = (REPO / "ue" / "Plugins" / "AcBridge" / "Source" / "AcBridge" / "Private"
               / "AcLocalSettingsScope.cpp").read_text(encoding="ascii")
        pattern = re.search(r'TEXT\("(active-client\.i%u\.lock)"\)', cpp).group(1)
        self.assertEqual(os.path.basename(self.cs.lease_file(3)), pattern.replace("%u", "3"))
        self.assertEqual(os.path.basename(self.cs.lease_file(0)), "active-client.lock")


@unittest.skipUnless(os.name == "nt", "stack_process binds Win32 at import")
class SectionWriterIdentityTest(unittest.TestCase):
    def test_retained_section_rejects_a_recycled_process_identity(self):
        import message_ring
        import stack_process
        import win32_support

        pid = 14724
        legacy_section = "AC1Bridge.State.v174.i1"
        original_start = 1000
        ring = struct.pack("<13I", message_ring.MAGIC, message_ring.VERSION,
                           message_ring.HEADER_BYTES, message_ring.DATA_BYTES,
                           pid, 1, 0, 0, 0, 0, 0, original_start, 0)

        cases = (
            ("recycled into another executable", [20], 2000, False, {}),
            ("recycled into another acclient", [pid], 2000, True, {}),
            ("original acclient", [pid], original_start, True, {1: {pid}}),
            ("legacy live acclient", [pid], original_start, False, {1: {pid}}),
        )
        for label, clients, current_start, ring_exists, expected in cases:
            with self.subTest(label=label):
                @contextmanager
                def open_ring(instance_suffix, *, names):
                    if not ring_exists or names != (message_ring.NAME_LOCAL,):
                        raise FileNotFoundError
                    self.assertEqual(instance_suffix, ".i1")
                    yield ring, names[0] + instance_suffix

                state = win32_support.mmap.mmap(-1, win32_support.CONTROL)
                self.addCleanup(state.close)
                struct.pack_into("<4I", state, 0, win32_support.MAGIC, 174, 0, pid)
                with mock.patch.object(stack_process, "all_client_pids", return_value=clients), \
                     mock.patch.object(win32_support, "_namespace_dirs", return_value=[("unused", "Local")]), \
                     mock.patch.object(win32_support, "_enum_object_directory", return_value=([legacy_section], True)), \
                     mock.patch.object(win32_support._kernel32, "OpenFileMappingW", return_value=42), \
                     mock.patch.object(win32_support._kernel32, "CloseHandle"), \
                     mock.patch.object(win32_support.mmap, "mmap", return_value=state), \
                     mock.patch.object(win32_support, "_pid_alive", return_value=True), \
                     mock.patch.object(win32_support, "_proc_creation_time", return_value=current_start), \
                     mock.patch.object(message_ring, "open_view", side_effect=open_ring):
                    self.assertEqual(win32_support.section_writers_by_instance(), expected)


@unittest.skipUnless(os.name == "nt", "stack_process binds Win32 at import")
class OwnClientsTest(unittest.TestCase):
    """Which running clients a checkout (instance 0 here) treats as its own."""

    def machine(self, clients, leases=None, writers=None, claimed=()):
        """Patch what the machine shows: running clients, other instances' live leases, live
        section writers by instance and claimed instances."""
        import contextlib
        import credential_store
        import stack_process
        import win32_support
        stack = contextlib.ExitStack()
        stack.enter_context(mock.patch.dict(os.environ, {checkout_settings.INSTANCE_ENV: "0"}))
        stack.enter_context(mock.patch.object(stack_process, "all_client_pids", return_value=clients))
        stack.enter_context(mock.patch.object(credential_store, "other_instance_leases",
                                              return_value=leases or {}))
        stack.enter_context(mock.patch.object(win32_support, "section_writers_by_instance",
                                              return_value=writers or {}))
        stack.enter_context(mock.patch.object(win32_support, "claimed_instances",
                                              return_value=set(claimed)))
        return stack

    def test_another_instances_client_is_never_ours(self):
        import stack_process
        leases = {1: {"client_pid": 200, "account": "DanTwo"}}
        with self.machine([100, 200, 300], leases=leases, writers={0: {100}, 2: {300}}, claimed={0, 1, 2}):
            # 200 by its lease, 300 by its section; our own section's writer stays ours.
            self.assertEqual(stack_process.client_pids(), [100])

    def test_a_client_another_instance_is_still_starting_makes_ownership_unknown(self):
        import stack_process
        # A dev launch on instance 2 whose lease has no client pid yet: 300 could be it.
        with self.machine([300], leases={2: {"client_pid": None, "account": "x"}}, claimed={2}):
            with self.assertRaises(OSError):
                stack_process.client_pids()
        # A MattekarHost game on instance 3 before its bridge loads: claimed, no lease, no section.
        with self.machine([300], claimed={3}):
            with self.assertRaises(OSError):
                stack_process.client_pids()
        # Once it is on record the same client is plainly theirs, and nothing is unknown.
        with self.machine([300], leases={2: {"client_pid": 300, "account": "x"}}, claimed={2}):
            self.assertEqual(stack_process.client_pids(), [])
        # Our own claim is not someone else starting.
        with self.machine([300], claimed={0}):
            self.assertEqual(stack_process.client_pids(), [300])

    def test_a_foreign_client_with_no_account_on_record_has_an_unknown_account(self):
        import stack_process
        leases = {1: {"client_pid": 100, "account": "DanTwo"}, 4: {"client_pid": 400}}
        with self.machine([], leases=leases, writers={0: {7}, 1: {100}, 2: {200}, 4: {400}}):
            # 200 has no lease (a packaged game); 400's lease predates the account field.
            self.assertEqual(stack_process.foreign_clients_without_lease(), [200, 400])

    def test_a_claim_with_no_lease_and_no_client_yet_is_an_unknown_account(self):
        import stack_process
        # MattekarHost claimed instance 3 before starting its client; instance 1 is a dev launch.
        with self.machine([], leases={1: {"client_pid": None, "account": "x"}}, claimed={0, 1, 3}):
            self.assertEqual(stack_process.foreign_claims_without_lease(), [3])

    def test_a_claim_on_our_own_instance_before_we_launch_is_someone_elses(self):
        import stack_process
        with self.machine([], claimed={0}):           # MattekarHost took instance 0 first
            self.assertTrue(stack_process.own_instance_claimed())
        with self.machine([], claimed={1}):
            self.assertFalse(stack_process.own_instance_claimed())

    def test_ac_login_uses_the_stacks_ownership_rule(self):
        sys.path.insert(0, str(REPO / "re" / "tools" / "frida"))
        import ac_login
        import stack_process
        # PROC = python.exe: ac_login's own process walk then finds this test process, so it
        # gets past "nothing running" to the ownership question the stack answers.
        with mock.patch.object(stack_process, "all_client_pids", return_value=[300]), \
                mock.patch.object(stack_process, "client_pids", side_effect=OSError("starting")), \
                mock.patch.object(ac_login, "PROC", "python.exe"):
            # Unknown ownership: the strict pre-launch gate refuses, the close path closes nothing.
            with self.assertRaises(OSError):
                ac_login.client_pids(strict=True)
            self.assertEqual(ac_login.client_pids(), [])
        with mock.patch.object(stack_process, "client_pids", return_value=[4242]), \
                mock.patch.object(ac_login, "PROC", "python.exe"):
            self.assertEqual(ac_login.client_pids(strict=True), [4242])

    def test_a_launch_reserves_its_instance_before_the_client_exists(self):
        sys.path.insert(0, str(REPO / "re" / "tools" / "frida"))
        import ac_login
        import win32_support
        # Use real Win32 claims under a test-only name so no live checkout can race this fixture.
        claim_template = f"{win32_support.CLAIM_NAME_TEMPLATE}.Test.{uuid4().hex}"
        with mock.patch.dict(os.environ, {}), \
                mock.patch.object(checkout_settings, "configured_bridge_instance", return_value=15), \
                mock.patch.object(win32_support, "CLAIM_NAME_TEMPLATE", claim_template):
            os.environ.pop(checkout_settings.INSTANCE_ENV, None)
            held, why = ac_login.reserve_instance()
            self.assertTrue(held, why)
            try:
                self.assertIn(15, win32_support.claimed_instances())
                # The client it starts inherits the reserved instance, terminal launch included.
                self.assertEqual(os.environ[checkout_settings.INSTANCE_ENV], "15")
                # While held, the next launch on that instance (or a host) finds it taken.
                again, reason = ac_login.reserve_instance()
                if again:
                    ac_login.kernel32.CloseHandle(again)
                self.assertIsNone(again)
                self.assertIn("already claimed", reason)
            finally:
                ac_login.kernel32.CloseHandle(held)
            self.assertNotIn(15, win32_support.claimed_instances())

    def test_the_claim_name_mirrors_the_bridge(self):
        import win32_support
        header = (REPO / "bridge" / "src" / "bridge_instance.h").read_text(encoding="ascii")
        fmt = re.search(r'"(%s\\\\AC1Bridge\.Instance\.v%u\.%u)"', header).group(1)
        self.assertEqual(fmt.replace("\\\\", "\\").replace("%s", "{scope}", 1)
                         .replace("%u", "{version}", 1).replace("%u", "{instance}", 1),
                         win32_support.CLAIM_NAME_TEMPLATE)


@unittest.skipUnless(os.name == "nt", "stack_process binds Win32 at import")
class FridaTargetTest(unittest.TestCase):
    """re/tools/frida/ac_frida_target: scripts attach to this checkout's client, by pid."""

    def setUp(self):
        sys.path.insert(0, str(REPO / "re" / "tools" / "frida"))
        import ac_frida_target
        self.target = ac_frida_target

        class ProcessNotFoundError(Exception):
            pass

        # frida itself is the opt-in RE toolchain; a stand-in records what would be attached.
        self.frida = mock.Mock(ProcessNotFoundError=ProcessNotFoundError)
        patcher = mock.patch.dict(sys.modules, {"frida": self.frida})
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_attaches_to_this_checkouts_client_by_pid(self):
        import stack_process
        with mock.patch.object(stack_process, "client_pids", return_value=[4242]):
            self.target.attach()
        self.frida.attach.assert_called_once_with(4242)

    def test_no_client_is_frida_not_running_and_doubt_is_a_refusal(self):
        import stack_process
        with mock.patch.object(stack_process, "client_pids", return_value=[]):
            with self.assertRaises(self.frida.ProcessNotFoundError):
                self.target.attach()
        for answer in ([1, 2], OSError("another checkout is starting a client")):
            kwargs = {"side_effect": answer} if isinstance(answer, Exception) else {"return_value": answer}
            with mock.patch.object(stack_process, "client_pids", **kwargs):
                with self.assertRaises(self.target.AmbiguousClient):
                    self.target.attach()
        self.frida.attach.assert_not_called()

    def test_another_process_is_still_attached_by_name(self):
        self.target.attach("notepad.exe")
        self.frida.attach.assert_called_once_with("notepad.exe")


if __name__ == "__main__":
    unittest.main()
