"""Client-slot behaviour of launch_client (ADR 0019).

Windows-only, and honestly so: stack_tools binds kernel32/user32 at import, so it
cannot even be imported on the Linux CI runner. The portable half of the slot
logic is covered in test_credential_store.py; what is here is the wiring that
only stack_tools has -- the process-list checks around the claim.

No client is launched: ac_login.py is stubbed out, and every assertion is about
what happens BEFORE it would run.
"""
import importlib
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "stack"))


@unittest.skipUnless(os.name == "nt", "stack_tools binds Win32 at import")
class LaunchClientSlotTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mattekar-slot-")
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        # Restored by a cleanup, which runs even when the rest of setUp raises (tearDown does not).
        environment = mock.patch.dict(os.environ)
        environment.start()
        self.addCleanup(environment.stop)
        os.environ.pop("MATTEKAR_MCP_OWNER_PID", None)
        os.environ["AC_ACCOUNTS_FILE"] = os.path.join(self.tmp, "accounts.json")
        os.environ["AC_CREDENTIALS_FILE"] = os.path.join(self.tmp, "credentials.json")
        # Env-sourced credentials keep the vault out of these tests entirely.
        os.environ.update(AC_ACCOUNT="ACCT", AC_PASSWORD="pw", AC_CHAR="Char")
        os.environ["AC_SERVER"] = "example.test:9000"

        # The machine-wide view of other checkouts (#4743): this test is instance 0, and no other
        # bridge instance has a live section or a claim, whatever is really running here. Other
        # instances' leases already live under the temp AC_ACCOUNTS_FILE directory.
        import checkout_settings
        import win32_support
        os.environ[checkout_settings.INSTANCE_ENV] = "0"
        self.writers = {}
        self.claimed = set()
        for patcher in (
                mock.patch.object(win32_support, "section_writers_by_instance",
                                  side_effect=lambda: self.writers),
                mock.patch.object(win32_support, "claimed_instances",
                                  side_effect=lambda: self.claimed)):
            patcher.start()
            self.addCleanup(patcher.stop)

        import credential_store
        self.cs = importlib.reload(credential_store)
        import stack_tools
        self.st = importlib.reload(stack_tools)
        import stack_job_launch
        self.job_launch = stack_job_launch
        self.st.credential_store = self.cs
        self.real_job_mode = self.st._decal_job_launch_mode
        self.st._decal_job_launch_mode = lambda: "direct"

        self.ran = []
        self.envs = []
        self.creationflags = []

        def fake_run(cmd, timeout, cwd=self.st.ROOT, env=None, output_limit=2000,
                     creationflags=0):
            self.ran.append(cmd)
            self.envs.append(env)
            self.creationflags.append(creationflags)
            return (0, "")
        self.st._run = fake_run

    def _pids(self, *sequence):
        """Stub client_pids() with one answer per call, last value repeating."""
        calls = list(sequence)

        def fake():
            value = calls.pop(0) if len(calls) > 1 else calls[0]
            if isinstance(value, OSError):
                raise value
            return list(value)
        self.st.client_pids = fake

    def test_refuses_an_unmanaged_client_up_front(self):
        # A client nobody holds is a manual launch or a crash orphan. ac_login
        # would close it; that session is live, so refuse instead.
        self._pids([4242])
        out = self.st._launch_client()
        self.assertFalse(out["ok"])
        self.assertIn("no session holds", out["error"])
        self.assertIn("restart_client", out["error"])
        self.assertEqual(self.ran, [], "must not reach ac_login")

    def test_refuses_a_client_that_appears_after_the_claim(self):
        # The TOCTOU: empty at the front-door check, then a client appears before
        # ac_login runs. Without the re-check that client would be closed.
        self._pids([], [4242])
        out = self.st._launch_client()
        self.assertFalse(out["ok"])
        self.assertIn("started outside this tool", out["error"])
        self.assertEqual(self.ran, [], "must not reach ac_login")
        # And the slot must be handed back, not left held by the refusal.
        self.assertIsNone(self.cs.client_lease_holder())

    def test_refuses_when_enumeration_fails_after_the_claim(self):
        self._pids([], OSError("snapshot failed"))
        out = self.st._launch_client()
        self.assertFalse(out["ok"])
        self.assertIn("UNKNOWN client state", out["error"])
        self.assertIsNone(self.cs.client_lease_holder())

    def test_refuses_when_another_session_holds_the_slot(self):
        ok, _lease = self.cs.claim_client_lease("other", account="OTHER")
        self.assertTrue(ok)
        self.cs.transfer_client_lease(_lease["token"], os.getpid())
        self._pids([])
        out = self.st._launch_client()
        self.assertFalse(out["ok"])
        self.assertIn("client slot is in use", out["error"])
        self.assertEqual(self.ran, [])

    def test_refuses_while_another_checkouts_client_has_no_account_on_record(self):
        # #4718: a second login of that client's account would end its session, and with no lease
        # naming the account the claim cannot tell, so the launch refuses before claiming.
        cases = (
            ({1: {67036}}, set(), [67036]),                       # a live section, no lease
            ({}, {3}, ["instance 3 (claimed, starting)"]),         # a host starting its client
            ({}, {0}, ["this checkout's own instance 0 (claimed by another process, "
                       "e.g. a MattekarHost game)"]),
        )
        for writers, claimed, expected in cases:
            with self.subTest(writers=writers, claimed=claimed):
                self.writers, self.claimed = writers, claimed
                self._pids([])
                out = self.st._launch_client()
                self.assertFalse(out["ok"])
                self.assertEqual(out["unaccounted_clients"], expected)
                self.assertEqual(self.ran, [], "must not reach ac_login")
                self.assertIsNone(self.cs.client_lease_holder())

    def test_passes_no_close_so_ac_login_never_evicts_a_client(self):
        # The belt to the re-check's braces: even if a client slipped through,
        # ac_login must not be the thing that closes it.
        self._pids([])
        self.st._shmem_settle = lambda **kw: None
        self.st.preflight_logic = lambda server=None: {"ok": True}
        out = self.st._launch_client(bridge=False)
        self.assertTrue(out["ok"], out)
        self.assertEqual(len(self.ran), 1)
        self.assertIn("--no-close", self.ran[0])
        # And the final in-ac_login gate, immediately before process creation.
        # Our re-check is a process spawn earlier, which is a real window; and
        # --no-close alone does not make a late arrival harmless, because a second
        # login for the SAME account disconnects the first session server-side.
        self.assertIn("--refuse-if-running", self.ran[0])

    def test_decal_launch_inside_a_job_uses_the_out_of_job_broker(self):
        self._pids([])
        self.st._decal_job_launch_mode = lambda: "broker"
        brokered = []

        def fake_broker(cmd, timeout, cwd=self.st.ROOT, env=None, output_limit=2000):
            brokered.append((cmd, env))
            return (0, "")

        self.st._run_outside_job = fake_broker
        self.st._shmem_settle = lambda **kw: None
        self.st.preflight_logic = lambda server=None: {"ok": True}
        out = self.st._launch_client(decal=True, bridge=False)
        self.assertTrue(out["ok"], out)
        self.assertEqual(self.ran, [], "the known-bad in-job path must not run")
        self.assertEqual(len(brokered), 1)
        self.assertIn("--decal", brokered[0][0])
        self.assertEqual(brokered[0][1]["AC_PASSWORD"], "pw")

    def test_both_launches_return_the_stall_error_and_retain_the_client(self):
        stall = "pre-world stall: retail transport connected, 0 inbound"
        for launch in (self.st.launch_client_logic, self.st.launch_preworld_client_logic):
            with self.subTest(launch=launch.__name__):
                pid = os.getpid()
                self._pids([], [], [pid])
                self.st._run = lambda *args, **kwargs: (
                    1, f"injected: acbridge.dll @ 0xFF (pid {pid})\nERROR: {stall}\n")
                result = launch()
                self.assertFalse(result["ok"])
                self.assertEqual(result["error"], stall)
                self.assertEqual(result["client_slot_retained"]["client_pid"], pid)
                self.cs.release_client_lease(self.cs.client_lease_holder()["token"])

    def test_plain_launch_inside_a_job_stays_on_the_direct_path(self):
        self._pids([])
        self.st._decal_job_launch_mode = lambda: "broker"
        self.st._run_outside_job = lambda *a, **kw: self.fail(
            "non-Decal launch must not use the broker")
        self.st._shmem_settle = lambda **kw: None
        self.st.preflight_logic = lambda server=None: {"ok": True}
        out = self.st._launch_client(decal=False, bridge=False)
        self.assertTrue(out["ok"], out)
        self.assertEqual(len(self.ran), 1)

    def test_decal_launch_uses_direct_breakaway_when_the_job_permits_it(self):
        self._pids([])
        self.st._decal_job_launch_mode = lambda: "breakaway"
        self.st._probe_job_escape = lambda flags: True
        self.st._run_outside_job = lambda *a, **kw: self.fail(
            "a breakaway-capable job must not use WMI")
        self.st._shmem_settle = lambda **kw: None
        self.st.preflight_logic = lambda server=None: {"ok": True}
        out = self.st._launch_client(decal=True, bridge=False)
        self.assertTrue(out["ok"], out)
        self.assertEqual(
            self.creationflags,
            [self.st.CREATE_BREAKAWAY_FROM_JOB | self.st.CREATE_NO_WINDOW])

    def test_nested_job_detection_routes_breakaway_through_the_broker(self):
        self.st._decal_job_launch_mode = lambda: "breakaway"
        self.st._probe_job_escape = lambda flags: False
        self.st._run = lambda *a, **kw: self.fail(
            "ac_login must not run until the probe proves a complete escape")
        self.st._run_outside_job = lambda *a, **kw: (0, "brokered")
        self.assertEqual(
            self.st._run_client_login(["ignored"], 5, decal=True),
            (0, "brokered"))

    def test_denied_breakaway_falls_back_without_raising(self):
        self.st._decal_job_launch_mode = lambda: "breakaway"
        self.st._probe_job_escape = lambda flags: True
        denied = PermissionError("breakaway denied")
        denied.winerror = 5
        self.st._run = lambda *a, **kw: (_ for _ in ()).throw(denied)
        self.st._run_outside_job = lambda *a, **kw: (0, "brokered")
        self.assertEqual(
            self.st._run_client_login(["ignored"], 5, decal=True),
            (0, "brokered"))

    def test_post_creation_oserror_never_triggers_a_duplicate_broker_launch(self):
        self.st._decal_job_launch_mode = lambda: "breakaway"
        self.st._probe_job_escape = lambda flags: True
        self.st._run = lambda *a, **kw: (_ for _ in ()).throw(
            OSError("wait failed after creation"))
        self.st._run_outside_job = lambda *a, **kw: self.fail(
            "an ambiguous post-create failure must not start ac_login again")
        rc, output = self.st._run_client_login(["ignored"], 5, decal=True)
        self.assertIsNone(rc)
        self.assertIn("refusing a duplicate broker launch", output)

    def test_job_limit_flags_decode_every_launch_mode(self):
        def query_with(flags):
            def fake_query(_job, _class, info, _size, _returned):
                info._obj.LimitFlags = flags
                return True
            return fake_query

        with mock.patch.object(self.job_launch, "_is_process_in_job", return_value=False):
            self.assertEqual(self.real_job_mode(), "direct")
        cases = [
            (0, "broker"),
            (self.st.JOB_OBJECT_LIMIT_BREAKAWAY_OK, "breakaway"),
            (self.st.JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK, "silent"),
            (self.st.JOB_OBJECT_LIMIT_BREAKAWAY_OK |
             self.st.JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK, "silent"),
        ]
        for flags, expected in cases:
            with self.subTest(flags=flags), \
                    mock.patch.object(self.job_launch, "_is_process_in_job", return_value=True), \
                    mock.patch.object(self.st._kernel32, "QueryInformationJobObject",
                                      side_effect=query_with(flags)):
                self.assertEqual(self.real_job_mode(), expected)

    def test_broker_forwards_only_ac_and_mattekar_environment(self):
        filtered = self.st._broker_env_overrides({
            "AC_ACCOUNT": "account",
            "ac": r"C:\Turbine\Asheron's Call",
            "MATTEKAR_TEST": "yes",
            "OPENAI_API_KEY": "must-not-cross",
            "PATH": "safe-runtime-path",
        })
        self.assertEqual(filtered, {
            "AC_ACCOUNT": "account",
            "ac": r"C:\Turbine\Asheron's Call",
            "MATTEKAR_TEST": "yes",
            "PATH": "safe-runtime-path",
        })

    def test_decal_launch_uses_the_broker_if_job_limits_are_unknown(self):
        def unknown_job():
            raise OSError("job query failed")

        self.st._decal_job_launch_mode = unknown_job
        self.st._run_outside_job = lambda *a, **kw: (0, "brokered")
        rc, output = self.st._run_client_login(
            ["ignored"],
            5, decal=True)
        self.assertEqual((rc, output), (0, "brokered"))

    def test_broker_worker_runs_with_the_requested_environment(self):
        import decal_launch_broker

        result = decal_launch_broker.run_request({
            "cmd": [sys.executable, "-c",
                    "import os; print(os.environ['AC_BROKER_TEST'])"],
            "cwd": self.tmp,
            "env": {"AC_BROKER_TEST": "connected"},
            "timeout": 5,
            "output_limit": 2000,
        })
        self.assertEqual(result["returncode"], 0, result)
        self.assertEqual(result["output"].strip(), "connected")

    def test_broker_worker_explicitly_removes_an_ambient_cert_token(self):
        import decal_launch_broker

        os.environ[self.st.CERT_TOKEN_ENV] = "ambient"
        self.addCleanup(os.environ.pop, self.st.CERT_TOKEN_ENV, None)
        result = decal_launch_broker.run_request({
            "cmd": [sys.executable, "-c",
                    "import os; print('present' if 'AC_CURSOR_CERT_TOKEN' in os.environ else 'absent')"],
            "cwd": self.tmp,
            "env": {},
            "unset": [self.st.CERT_TOKEN_ENV],
            "timeout": 5,
            "output_limit": 2000,
        })
        self.assertEqual(result["returncode"], 0, result)
        self.assertEqual(result["output"].strip(), "absent")

    def test_real_pipe_transport_round_trips_without_pickle_or_command_line_secrets(self):
        brokers = []
        command_lines = []

        def start_locally(command_line):
            command_lines.append(command_line)
            proc = subprocess.Popen(
                command_line, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                creationflags=self.st.CREATE_NO_WINDOW)
            brokers.append(proc)
            return True, proc.pid

        with mock.patch.object(self.job_launch, "_start_process_via_wmi",
                               side_effect=start_locally):
            rc, output = self.st._run_outside_job(
                [sys.executable, "-c",
                 "import os; print(os.environ['AC_BROKER_TEST'])"],
                5, cwd=self.tmp, env={"AC_BROKER_TEST": "pipe-connected"})
        self.assertEqual(rc, 0, output)
        self.assertEqual(output.strip(), "pipe-connected")
        self.assertEqual(len(brokers), 1)
        self.assertNotIn("AC_BROKER_TEST", command_lines[0])
        self.assertNotIn("pipe-connected", command_lines[0])
        brokers[0].wait(timeout=5)
        self.assertEqual(brokers[0].returncode, 0)

    def test_parent_rejects_a_named_pipe_server_with_the_wrong_pid(self):
        brokers = []

        def start_with_wrong_reported_pid(command_line):
            proc = subprocess.Popen(
                command_line, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                creationflags=self.st.CREATE_NO_WINDOW)
            brokers.append(proc)
            return True, proc.pid + 1

        with mock.patch.object(self.job_launch, "_start_process_via_wmi",
                               side_effect=start_with_wrong_reported_pid):
            rc, output = self.st._run_outside_job(
                [sys.executable, "-c", "raise SystemExit('must not run')"], 5,
                cwd=self.tmp, env={"AC_PASSWORD": "must-not-cross"})
        self.assertIsNone(rc)
        self.assertIn("peer mismatch", output)
        brokers[0].wait(timeout=5)
        self.assertNotEqual(brokers[0].returncode, 0)

    def test_broker_rejects_a_named_pipe_client_with_the_wrong_pid(self):
        pipe_name = rf"\\.\pipe\Mattekar.DecalLaunch.Test.{self.st.uuid.uuid4().hex}"
        proc = subprocess.Popen(
            [self.st._broker_python_executable(), self.st.DECAL_LAUNCH_BROKER,
             "--pipe", pipe_name, "--parent-pid", "1"],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL, creationflags=self.st.CREATE_NO_WINDOW)
        connection = None
        try:
            deadline = self.st.time.monotonic() + 5
            while self.st.time.monotonic() < deadline:
                try:
                    connection = self.st.multiprocessing.connection.Client(
                        pipe_name, family="AF_PIPE", authkey=None)
                    break
                except OSError:
                    self.st.time.sleep(0.05)
            self.assertIsNotNone(connection, "broker never created its pipe")
            connection.close()
            connection = None
            proc.wait(timeout=5)
            self.assertEqual(proc.returncode, 2)
        finally:
            if connection is not None:
                connection.close()
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=5)

    def test_broker_prefers_the_windowless_python_interpreter(self):
        with mock.patch.object(self.st.sys, "executable", r"C:\Runtime\python.exe"), \
                mock.patch.object(self.st.os.path, "isfile", return_value=True):
            self.assertEqual(
                self.st._broker_python_executable(), r"C:\Runtime\pythonw.exe")

    def test_client_lease_carries_opaque_scopes_for_the_launched_identity(self):
        self._pids([])
        self.st._shmem_settle = lambda **kw: None
        self.st.preflight_logic = lambda server=None: {"ok": True}
        out = self.st._launch_client(bridge=False)
        self.assertTrue(out["ok"], out)
        scopes = self.cs.client_lease_holder()["presentation_scopes"]
        self.assertEqual(
            scopes["MATTEKAR_ACCOUNT_SCOPE"],
            self.cs.derive_account_presentation_scope("example.test:9000", "ACCT"))
        self.assertEqual(
            scopes["MATTEKAR_INVENTORY_SCOPE"],
            self.cs.derive_inventory_presentation_scope(
                "example.test:9000", "ACCT", "Char"))

    def _launch(self, **kwargs):
        self._pids([])
        self.st._shmem_settle = lambda **kw: None
        self.st.preflight_logic = lambda server=None: {"ok": True}
        out = self.st._launch_client(bridge=False, **kwargs)
        self.assertTrue(out["ok"], out)
        return self.envs[-1]

    def test_the_cursor_cert_token_reaches_the_client_only_when_asked(self):
        # ADR 0024: the injected bridge reads the environment the client process
        # was CREATED with, so the token has to travel through this launch or
        # certification cannot be enabled at all. An ordinary launch must stay a
        # no-op run with no journal producer.
        self.assertNotIn(self.st.CERT_TOKEN_ENV, self._launch())
        env = self._launch(cert_token="deadbeef")
        self.assertEqual(env[self.st.CERT_TOKEN_ENV], "deadbeef")

    def test_an_ambient_cursor_cert_token_never_leaks_into_a_client(self):
        # The server's own environment must not silently enable the journal for
        # every client it starts; certification is opt-in per launch.
        os.environ[self.st.CERT_TOKEN_ENV] = "ambient"
        self.addCleanup(os.environ.pop, self.st.CERT_TOKEN_ENV, None)
        self.assertNotIn(self.st.CERT_TOKEN_ENV, self._launch())
        self.assertEqual(self._launch(cert_token="explicit")[self.st.CERT_TOKEN_ENV],
                         "explicit")

    def test_scene_ambience_reaches_the_client_only_when_asked(self):
        # #7255: a stock scene take opens retail's ambient gate through the bridge; a player's
        # client, or any launch that inherited the variable from this server, never does.
        os.environ[self.st.SCENE_AMBIENCE_ENV] = "1"
        self.addCleanup(os.environ.pop, self.st.SCENE_AMBIENCE_ENV, None)
        self.assertNotIn(self.st.SCENE_AMBIENCE_ENV, self._launch())
        self.assertEqual(self._launch(scene_ambience=True)[self.st.SCENE_AMBIENCE_ENV], "1")
        # Mirror check: the bridge reads the same variable name.
        header = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "bridge",
                              "src", "scene_ambience_policy.h")
        with open(header, encoding="ascii") as handle:
            defines = [line.split() for line in handle if line.startswith("#define AC_BRIDGE_SCENE_AMBIENCE_ENV ")]
        self.assertEqual([words[2].strip('"') for words in defines], [self.st.SCENE_AMBIENCE_ENV])

    def test_a_preworld_launch_carries_the_render_policy(self):
        # #2178: a pre-world launch must be able to start sim-only, or the client's
        # own character-select render contends with the editor for the GPU.
        self._pids([])
        self.st._shmem_settle = lambda **kw: None
        self.st.preflight_logic = lambda server=None: {"ok": True}
        out = self.st.launch_preworld_client_logic(
            bridge=False, render_policy="hidden_sim_only", requester_pid=77)
        self.assertTrue(out["ok"], out)
        self.assertEqual(out["render_policy"], "hidden-sim-only")
        env = self.envs[-1]
        self.assertEqual(env["AC_BRIDGE_SIM_ONLY"], "1")
        self.assertEqual(env["AC_BRIDGE_HIDE"], "1")
        self.assertEqual(env["AC_HOST_PID"], "77")
        launches = len(self.envs)
        bad = self.st.launch_preworld_client_logic(bridge=False, render_policy="bogus")
        self.assertFalse(bad["ok"])
        self.assertEqual(len(self.envs), launches, "a bad policy must not launch")

    def test_an_inherited_hide_still_watches_the_requester(self):
        # No policy named keeps the launcher's own AC_BRIDGE_* variables; an inherited
        # hide must still get the liveness watch, or a dead requester strands it hidden.
        for key in ("AC_BRIDGE_HIDE", "AC_HOST_PID"):
            self.addCleanup(os.environ.pop, key, None)
        os.environ["AC_BRIDGE_HIDE"] = "1"
        os.environ.pop("AC_HOST_PID", None)
        self.assertEqual(self._launch(requester_pid=77)["AC_HOST_PID"], "77")
        # A watch the launcher already carries is its own; keep it.
        os.environ["AC_HOST_PID"] = "55"
        self.assertEqual(self._launch(requester_pid=77)["AC_HOST_PID"], "55")
        # A visible launch gains no watch.
        os.environ.pop("AC_BRIDGE_HIDE")
        os.environ.pop("AC_HOST_PID")
        self.assertNotIn("AC_HOST_PID", self._launch(requester_pid=77))

    def test_every_lifecycle_entry_point_can_carry_the_cert_token(self):
        # A certified run must be able to REPLACE a client that is already up,
        # because the token cannot be turned on in a live process.
        import inspect
        for fn in (self.st.launch_client_logic, self.st.launch_preworld_client_logic,
                   self.st.restart_client_logic, self.st._launch_client,
                   self.st._restart_client):
            params = inspect.signature(fn).parameters
            self.assertIn("cert_token", params, fn.__name__)
            self.assertIsNone(params["cert_token"].default, fn.__name__)

    def test_clears_its_own_unbound_lease_when_nothing_is_running(self):
        # The strand: a previous failed launch in THIS process left the slot held
        # with no client pid. With no client running it must be reclaimable, or
        # the server refuses its own launches forever.
        ok, lease = self.cs.claim_client_lease("stale", account="ACCT")
        self.assertTrue(ok)
        self.cs.transfer_client_lease(lease["token"], None)
        self.assertIsNotNone(self.cs.client_lease_holder())
        self._pids([])
        self.st._shmem_settle = lambda **kw: None
        self.st.preflight_logic = lambda server=None: {"ok": True}
        out = self.st._launch_client(bridge=False)
        self.assertTrue(out["ok"], out)


@unittest.skipUnless(os.name == "nt", "ac_login binds Win32 at import")
class AcLoginStrictPidsTest(unittest.TestCase):
    """The pre-launch refusal must FAIL CLOSED when the process list is unreadable.

    ac_login's client_pids() returns [] on snapshot failure, which is right for the
    close/poll paths that retry -- and exactly wrong for the refusal, where "cannot
    tell" must not read as "nothing running".
    """

    def setUp(self):
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                        "..", "..", "re", "tools", "frida"))
        import ac_login
        self.al = importlib.reload(ac_login)
        self._real = self.al.kernel32.CreateToolhelp32Snapshot
        self._first = self.al.kernel32.Process32FirstW
        self._next = self.al.kernel32.Process32NextW

    def tearDown(self):
        self.al.kernel32.CreateToolhelp32Snapshot = self._real
        self.al.kernel32.Process32FirstW = self._first
        self.al.kernel32.Process32NextW = self._next

    def test_strict_raises_when_the_snapshot_fails(self):
        self.al.kernel32.CreateToolhelp32Snapshot = lambda *a: 0
        with self.assertRaises(OSError):
            self.al.client_pids(strict=True)

    def test_non_strict_still_returns_empty_for_the_retrying_callers(self):
        self.al.kernel32.CreateToolhelp32Snapshot = lambda *a: 0
        self.assertEqual(self.al.client_pids(), [])

    def test_acinject_commands_never_open_the_default_terminal(self):
        with mock.patch.object(self.al.subprocess, "run") as run:
            self.al._run_acinject_command(["acinject.exe", "--help"])
        self.assertEqual(
            run.call_args.kwargs["creationflags"], self.al.CREATE_NO_WINDOW)
        self.assertTrue(run.call_args.kwargs["capture_output"])

    def test_strict_raises_when_the_walk_cannot_start(self):
        # A snapshot that opens but will not walk is still unknown.
        self.al.kernel32.Process32FirstW = lambda *a: 0
        with self.assertRaises(OSError):
            self.al.client_pids(strict=True)

    def test_strict_raises_when_the_walk_ends_abnormally(self):
        # Process32NextW returning false is normally just end-of-list; any other
        # error means the list is PARTIAL, and a partial list can miss the one
        # client the refusal exists to find.
        import ctypes
        self.al.kernel32.Process32FirstW = lambda *a: 1

        def bad_next(*_a):
            ctypes.set_last_error(5)      # ERROR_ACCESS_DENIED, not NO_MORE_FILES
            return 0
        self.al.kernel32.Process32NextW = bad_next
        with self.assertRaises(OSError):
            self.al.client_pids(strict=True)

    def test_strict_agrees_with_the_default_when_the_snapshot_works(self):
        # Both modes read the same controlled process list (#5651): two live snapshots taken one after
        # the other can differ whenever a client starts or exits elsewhere on the machine.
        import ctypes
        import types
        entries = [(4242, "acclient.exe"), (100, "explorer.exe")]
        walk = {}

        def write(arg, index):
            if index >= len(entries):
                ctypes.set_last_error(self.al.ERROR_NO_MORE_FILES)
                return 0
            walk["index"] = index
            arg._obj.th32ProcessID, arg._obj.szExeFile = entries[index]
            return 1

        self.al.kernel32.CreateToolhelp32Snapshot = lambda *a: 0x1234
        self.al.kernel32.Process32FirstW = lambda _snap, arg: write(arg, 0)
        self.al.kernel32.Process32NextW = lambda _snap, arg: write(arg, walk["index"] + 1)
        # Ownership is stack_process's rule (#4718); here every client found is this checkout's.
        owned = types.SimpleNamespace(client_pids=lambda: [4242])
        with mock.patch.object(self.al.kernel32, "CloseHandle", lambda _h: 1),                 mock.patch.object(self.al, "_stack", lambda: None),                 mock.patch.dict(sys.modules, {"stack_process": owned}):
            strict = self.al.client_pids(strict=True)
            default = self.al.client_pids()
        self.assertEqual(strict, [4242])
        self.assertEqual(default, strict)


@unittest.skipUnless(os.name == "nt", "ac_login binds Win32 at import")
class AcLoginCredentialsTest(unittest.TestCase):
    """ac_login needs AC_ACCOUNT/AC_PASSWORD/AC_CHAR to launch, and nothing else does (#4746).

    The stack and its tests import it for its process helpers on a machine whose credentials
    live in a profile, so a missing variable must stop a launch, never an import."""

    def setUp(self):
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                        "..", "..", "re", "tools", "frida"))
        env = mock.patch.dict(os.environ)
        env.start()
        self.addCleanup(env.stop)
        for key in ("AC_ACCOUNT", "AC_PASSWORD", "AC_CHAR"):
            os.environ.pop(key, None)

    def test_imports_without_credentials(self):
        import ac_login
        self.assertEqual(importlib.reload(ac_login).PROC, "acclient.exe")

    def test_a_launch_without_credentials_exits_before_touching_a_client(self):
        import ac_login
        al = importlib.reload(ac_login)
        untouched = mock.Mock(side_effect=AssertionError("ran without credentials"))
        with mock.patch.object(al.sys, "argv", ["ac_login.py", "--bridge"]),                 mock.patch.object(al, "graceful_close", untouched),                 mock.patch.object(al, "reserve_instance", untouched),                 mock.patch.object(al.subprocess, "Popen", untouched):
            with self.assertRaises(SystemExit) as exited:
                al.main()
        self.assertIn("AC_ACCOUNT is required", str(exited.exception.code))
        untouched.assert_not_called()

    def test_the_client_gets_the_credentials_from_the_environment(self):
        import ac_login
        al = importlib.reload(ac_login)
        os.environ.update(AC_ACCOUNT="ACCT", AC_PASSWORD="pw", AC_CHAR="Char")
        character, arguments = al.login_config()
        self.assertEqual(character, "Char")
        self.assertEqual(arguments[arguments.index("-a") + 1], "ACCT")
        self.assertEqual(arguments[arguments.index("-v") + 1], "pw")
        self.assertEqual(arguments[arguments.index("-user") + 1], "Char")


if __name__ == "__main__":
    unittest.main()
