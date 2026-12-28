"""Offline tests for the credential store (ADR 0019).

These run on the Linux CI runner, so they cover the portable half: the
non-secret index, the resolution order, the lease, and legacy migration
refusal. The Windows Credential Manager calls are exercised only when the
vault is actually reachable, and skipped otherwise -- a test that silently
passed by not touching the vault would be worse than an honest skip.

Nothing here uses a real credential.
"""
import importlib
import json
import os
import shutil
import sys
import tempfile
import unittest
import uuid
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "stack"))


def _unique_vault_profile(prefix):
    # The Credential Manager is one real, machine-wide store that other harness
    # runs (other worktrees, other sessions) write at the same time, so a fixed
    # target name lets one run delete another's entry mid-assert.
    return f"{prefix}-{uuid.uuid4().hex}"


class CredentialStoreTest(unittest.TestCase):
    def setUp(self):
        # Point the store at a temp home BEFORE import, since the paths are
        # module-level constants read from the environment.
        self.tmp = tempfile.mkdtemp(prefix="mattekar-cred-")
        self.index = os.path.join(self.tmp, "accounts.json")
        self.legacy = os.path.join(self.tmp, "credentials.json")
        self._env = {k: os.environ.get(k) for k in
                     ("AC_ACCOUNTS_FILE", "AC_CREDENTIALS_FILE", "AC_ACCOUNT",
                       "AC_PASSWORD", "AC_CHAR", "AC_SERVER", "MATTEKAR_MCP_OWNER_PID",
                       "AC_BRIDGE_INSTANCE")}
        os.environ["AC_ACCOUNTS_FILE"] = self.index
        os.environ["AC_CREDENTIALS_FILE"] = self.legacy
        for var in ("AC_ACCOUNT", "AC_PASSWORD", "AC_CHAR", "AC_SERVER", "MATTEKAR_MCP_OWNER_PID"):
            os.environ.pop(var, None)
        # Instance 0 unless a test names another: the checkout running the suite may have its own.
        os.environ["AC_BRIDGE_INSTANCE"] = "0"
        import credential_store
        self.cs = importlib.reload(credential_store)

    def tearDown(self):
        for key, val in self._env.items():
            if val is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = val
        shutil.rmtree(self.tmp, ignore_errors=True)

    # ---- profile labels ----
    def test_label_rules_reject_path_and_glob_characters(self):
        # The label becomes a vault target and a lock filename, so traversal and
        # wildcards must be refused at the door rather than sanitised later.
        for bad in ("", "a/b", "..", "a\\b", "a*", "UPPER", "sp ace", "x" * 65):
            self.assertFalse(self.cs.valid_label(bad), f"{bad!r} should be rejected")
        for good in ("default", "re2", "alt-1", "alt_2"):
            self.assertTrue(self.cs.valid_label(good), f"{good!r} should be allowed")

    def test_put_profile_rejects_a_bad_label(self):
        with self.assertRaises(self.cs.CredentialError):
            self.cs.put_profile("../escape", "ACCT", "Char")

    # ---- the index ----
    def test_index_entry_carries_only_non_secret_fields(self):
        # Structural, not a string scan: put_profile takes no password parameter,
        # so the invariant to pin is that an entry can hold nothing else either.
        self.cs.put_profile("re2", "ACCT", "Charname", server="10.0.0.1:9000")
        entry = self.cs.load_index()["profiles"]["re2"]
        self.assertLessEqual(set(entry), {"account", "char", "server", "note", "client"})
        self.assertEqual(entry["account"], "ACCT")
        self.assertEqual(self.cs.load_index()["active"], "re2")

    @unittest.skipUnless(os.name == "nt", "needs the vault to store a secret at all")
    def test_migrated_password_reaches_the_vault_and_never_the_index(self):
        if not self.cs.vault_available():
            self.skipTest("vault unreachable")
        sentinel = "sentinel-not-a-real-password-9f3a"
        with open(self.legacy, "w", encoding="utf-8") as fh:
            json.dump({"AC_ACCOUNT": "MIGRACCT", "AC_PASSWORD": sentinel,
                       "AC_CHAR": "MigChar"}, fh)
        profile = _unique_vault_profile("mattekar-migrate-selftest")
        try:
            res = self.cs.import_legacy(profile)
            self.assertTrue(res["legacy_removed"])
            self.assertFalse(os.path.exists(self.legacy))
            with open(self.index, encoding="utf-8") as fh:
                self.assertNotIn(sentinel, fh.read())
            self.assertEqual(self.cs.vault_read(profile)[1], sentinel)
            creds, source = self.cs.resolve(profile)
            self.assertEqual(creds["AC_PASSWORD"], sentinel)
            self.assertEqual(source, f"profile:{profile}")
        finally:
            self.cs.vault_delete(profile)

    def test_second_profile_does_not_steal_active(self):
        self.cs.put_profile("re2", "A", "CharA")
        self.cs.put_profile("re3", "B", "CharB")
        self.assertEqual(self.cs.load_index()["active"], "re2")
        self.cs.select_profile("re3")
        self.assertEqual(self.cs.load_index()["active"], "re3")

    def test_select_unknown_profile_names_the_known_ones(self):
        self.cs.put_profile("re2", "A", "CharA")
        with self.assertRaises(self.cs.CredentialError) as ctx:
            self.cs.select_profile("nope")
        self.assertIn("re2", str(ctx.exception))

    def test_forget_reassigns_active(self):
        self.cs.put_profile("re2", "A", "CharA")
        self.cs.put_profile("re3", "B", "CharB")
        self.cs.forget_profile("re2")
        self.assertEqual(self.cs.load_index()["active"], "re3")

    # ---- generated test accounts (#5049) ----
    def _fake_vault(self, fail_on_write=None):
        """A dict standing in for the Credential Manager; patches the store's vault calls."""
        vault = {}
        writes = []

        def write(profile, account, password):
            writes.append(profile)
            if fail_on_write is not None and len(writes) == fail_on_write:
                raise self.cs.CredentialError("CredWriteW failed (fake)")
            vault[profile] = (account, password)

        def listing():
            return sorted((name, account) for name, (account, _secret) in vault.items())

        for name, fake in (("vault_write", write), ("vault_list", listing)):
            patcher = mock.patch.object(self.cs, name, side_effect=fake)
            patcher.start()
            self.addCleanup(patcher.stop)
        return vault

    def _run_cli(self, *argv):
        import contextlib
        import io
        tools_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
        if tools_dir not in sys.path:
            sys.path.insert(0, tools_dir)
        import ac_credentials
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = ac_credentials.main(list(argv))
        return code, out.getvalue(), err.getvalue()

    def test_add_generated_stores_secrets_only_in_the_vault(self):
        vault = self._fake_vault()
        self.cs.put_profile("fleet-01", "existingacct", "Existing")
        vault["fleet-01"] = ("existingacct", "kept-secret")

        code, out, err = self._run_cli("add-generated", "--prefix", "fleet", "--count", "3",
                                       "--server", "10.0.0.5:9000")

        self.assertEqual(code, 0, err)
        # The taken number is skipped, never overwritten.
        self.assertEqual(vault["fleet-01"], ("existingacct", "kept-secret"))
        new = ["fleet-02", "fleet-03", "fleet-04"]
        self.assertEqual(sorted(vault), ["fleet-01"] + new)
        index = self.cs.load_index()
        passwords = [vault[name][1] for name in new]
        accounts = [vault[name][0] for name in new]
        self.assertEqual(len(set(passwords)), 3)
        self.assertEqual(len({account.lower() for account in accounts + ["existingacct"]}), 4)
        for name, password in zip(new, passwords):
            self.assertEqual(len(password), 24)
            self.assertTrue(password.isalnum() and password.isascii())
            entry = index["profiles"][name]
            self.assertEqual(entry["account"], vault[name][0])
            self.assertTrue(entry["account"].startswith("fleet"))
            self.assertTrue(entry["char"].isalpha() and entry["char"][0].isupper())
            self.assertEqual(entry["server"], "10.0.0.5:9000")
        self.assertEqual(index["active"], "fleet-01")
        with open(self.index, encoding="utf-8") as fh:
            index_text = fh.read()
        for password in passwords:
            self.assertNotIn(password, index_text)
            self.assertNotIn(password, out + err)
        # list_accounts reads list_profiles: every new profile is there with its secret.
        rows = {row["profile"]: row for row in self.cs.list_profiles()["profiles"]}
        for name in new:
            self.assertTrue(rows[name]["has_secret"] and rows[name]["in_index"])

    def test_add_generated_index_save_failure_names_the_vault_only_profile(self):
        vault = self._fake_vault()
        real_save = self.cs.save_index
        saves = []

        def flaky_save(index):
            saves.append(1)
            if len(saves) == 2:
                raise OSError("disk full (fake)")
            real_save(index)

        with mock.patch.object(self.cs, "save_index", side_effect=flaky_save):
            with self.assertRaises(self.cs.CredentialError) as ctx:
                self.cs.add_generated_profiles("crew", 3)
        message = str(ctx.exception)
        self.assertIn("created 1 of 3", message)
        self.assertIn("vault holds 'crew-02' but its index entry was not saved", message)
        self.assertEqual(sorted(vault), ["crew-01", "crew-02"])
        self.assertEqual(sorted(self.cs.load_index()["profiles"]), ["crew-01"])
        for _account, password in vault.values():
            self.assertNotIn(password, message)

    def test_add_generated_failure_keeps_the_profiles_already_made(self):
        vault = self._fake_vault(fail_on_write=2)
        with self.assertRaises(self.cs.CredentialError) as ctx:
            self.cs.add_generated_profiles("crew", 3)
        self.assertIn("created 1 of 3", str(ctx.exception))
        self.assertEqual(sorted(vault), ["crew-01"])
        self.assertEqual(sorted(self.cs.load_index()["profiles"]), ["crew-01"])

    def test_add_generated_refuses_bad_arguments_before_the_vault(self):
        vault = self._fake_vault()
        for prefix, count in (("Bad Prefix", 2), ("ok", 0), ("ok", 101), ("x" * 62, 1)):
            with self.assertRaises(self.cs.CredentialError):
                self.cs.add_generated_profiles(prefix, count)
        self.assertEqual(vault, {})
        self.assertEqual(self.cs.vault_write.call_count, 0)

    def test_corrupt_index_degrades_to_empty_rather_than_raising(self):
        os.makedirs(os.path.dirname(self.index), exist_ok=True)
        with open(self.index, "w", encoding="utf-8") as fh:
            fh.write("{not json")
        self.assertEqual(self.cs.load_index(),
                         {"active": None, "profiles": {}, "active_by_instance": {}})

    # ---- resolution order ----
    def test_environment_wins_and_needs_no_vault(self):
        os.environ.update(AC_ACCOUNT="E", AC_PASSWORD="P", AC_CHAR="C")
        creds, source = self.cs.resolve()
        self.assertEqual(source, "environment")
        self.assertEqual(creds["AC_ACCOUNT"], "E")

    def test_environment_login_still_uses_the_profile_server(self):
        # Regression: environment credentials used to drop the profile's server, so the
        # launch went to localhost while preflight (default_server) named the profile's.
        with open(self.index, "w", encoding="utf-8") as fh:
            json.dump({"active": "default", "profiles": {"default": {
                "account": "A", "char": "C", "server": "10.0.0.5:9000"}}}, fh)
        os.environ.update(AC_ACCOUNT="E", AC_PASSWORD="P", AC_CHAR="C")
        creds, source = self.cs.resolve()
        self.assertEqual(source, "environment")
        self.assertEqual(creds["AC_SERVER"], "10.0.0.5:9000")
        self.assertEqual(self.cs.default_server(), creds["AC_SERVER"])

    def test_environment_server_applies_without_a_profile_server(self):
        os.environ.update(AC_ACCOUNT="E", AC_PASSWORD="P", AC_CHAR="C", AC_SERVER="10.0.0.6:9000")
        creds, _ = self.cs.resolve()
        self.assertEqual(creds["AC_SERVER"], "10.0.0.6:9000")
        os.environ.pop("AC_SERVER")
        creds, _ = self.cs.resolve()
        self.assertNotIn("AC_SERVER", creds)
        self.assertEqual(self.cs.default_server(), self.cs.DEFAULT_SERVER)

    def test_a_profile_client_resolves_as_ac_exe(self):
        # #8199: the profile's client reaches the launch as AC_EXE; none adds no key, so the
        # launcher's inherited AC_EXE (or the retail default) stays in force.
        client = os.path.join(self.tmp, "acclient.exe")
        open(client, "wb").close()
        self.cs.put_profile("dd", "A", "C", server="10.0.0.7:9000")
        os.environ.update(AC_ACCOUNT="E", AC_PASSWORD="P", AC_CHAR="C")
        self.assertNotIn("AC_EXE", self.cs.resolve()[0])
        self.cs.set_profile_client("dd", client)
        self.assertEqual(self.cs.resolve()[0]["AC_EXE"], os.path.normpath(client))
        rows = {row["profile"]: row for row in self.cs.list_profiles()["profiles"]}
        self.assertEqual(rows["dd"]["client"], os.path.normpath(client))
        self.cs.set_profile_client("dd", None)
        self.assertNotIn("AC_EXE", self.cs.resolve()[0])

    def test_a_profile_client_must_be_an_existing_absolute_file(self):
        self.cs.put_profile("dd", "A", "C")
        other = os.path.join(self.tmp, "notepad.exe")
        open(other, "wb").close()
        for bad in ("acclient.exe", os.path.join(self.tmp, "missing", "acclient.exe"), self.tmp, other):
            with self.assertRaises(self.cs.CredentialError):
                self.cs.set_profile_client("dd", bad)
        with self.assertRaises(self.cs.CredentialError):
            self.cs.set_profile_client("nobody", os.path.join(self.tmp, "acclient.exe"))
        self.assertNotIn("client", self.cs.load_index()["profiles"]["dd"])

    def test_re_adding_a_profile_keeps_its_current_client(self):
        # `add` re-stores a profile after its password prompt; a client set meanwhile (or before)
        # must survive, read under the lock rather than from a snapshot taken before the prompt.
        client = os.path.join(self.tmp, "acclient.exe")
        open(client, "wb").close()
        self.cs.put_profile("dd", "A", "C")
        self.cs.set_profile_client("dd", client)
        with mock.patch.object(self.cs, "vault_write"):
            entry = self.cs.store_profile("dd", "A", "C", "secret", server="10.0.0.8:9000")
        self.assertEqual(entry["client"], os.path.normpath(client))
        self.assertEqual(self.cs.configured_client("dd"), os.path.normpath(client))
        os.remove(client)
        with mock.patch.object(self.cs, "vault_write") as wrote:
            with self.assertRaises(self.cs.CredentialError):
                self.cs.store_profile("dd", "A", "C", "secret")
        wrote.assert_not_called()

    def test_presentation_scope_matches_achost_v1_contract(self):
        self.assertEqual(
            self.cs.derive_account_presentation_scope("127.0.0.1:9000", "RE3"),
            "v1-07e8e40b5d5c25d1")
        self.assertEqual(
            self.cs.derive_inventory_presentation_scope(
                "127.0.0.1:9000", "RE3", "Rethree"),
            "v1-1d114f844dcf5a3c")
        self.assertEqual(
            self.cs.derive_inventory_presentation_scope(
                "127.0.0.1:9000", "re3", "rethree"),
            "v1-1d114f844dcf5a3c")

    def test_partial_environment_does_not_count(self):
        # Two of three must NOT be treated as a usable environment, or a launch
        # would go out with a stale password from a half-set shell.
        os.environ.update(AC_ACCOUNT="E", AC_PASSWORD="P")
        with self.assertRaises(self.cs.CredentialError):
            self.cs.resolve()

    def test_no_profiles_gives_actionable_help(self):
        with self.assertRaises(self.cs.CredentialError) as ctx:
            self.cs.resolve()
        self.assertIn("ac_credentials.py add", str(ctx.exception))

    def test_legacy_file_is_never_a_silent_source(self):
        # Reading it silently would leave the plaintext on disk forever, which is
        # the whole thing being removed. It must be migrated explicitly.
        with open(self.legacy, "w", encoding="utf-8") as fh:
            json.dump({"AC_ACCOUNT": "L", "AC_PASSWORD": "P", "AC_CHAR": "C"}, fh)
        with self.assertRaises(self.cs.CredentialError) as ctx:
            self.cs.resolve()

    def test_list_profiles_flags_a_leftover_legacy_file(self):
        with open(self.legacy, "w", encoding="utf-8") as fh:
            json.dump({"AC_ACCOUNT": "L", "AC_PASSWORD": "P", "AC_CHAR": "C"}, fh)
        view = self.cs.list_profiles()
        self.assertEqual(view.get("legacy_file_present"), self.legacy)
        self.assertIn("import", view.get("next_step", ""))

    def test_import_refuses_an_incomplete_legacy_file(self):
        with open(self.legacy, "w", encoding="utf-8") as fh:
            json.dump({"AC_ACCOUNT": "L"}, fh)
        with self.assertRaises(self.cs.CredentialError):
            self.cs.import_legacy("default")

    def test_import_refuses_a_missing_legacy_file(self):
        with self.assertRaises(self.cs.CredentialError):
            self.cs.import_legacy("default")

    # ---- the machine's single client slot ----
    # The protected resource is the machine's one client slot, not a profile:
    # ac_login.py closes any running client, and the bridge's shared section has
    # no instance discriminator, so taking the slot evicts whoever is in it.
    def test_claim_then_second_claim_is_refused(self):
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok)
        self.assertIn("token", lease)
        ok2, holder = self.cs.claim_client_lease("re3", account="OTHER")
        self.assertFalse(ok2)
        self.assertEqual(holder["profile"], "re2")

    def test_live_lease_carries_opaque_scopes_without_character_or_password(self):
        scopes = {
            "MATTEKAR_ACCOUNT_SCOPE": "v1-22e596130d7052c0",
            "MATTEKAR_INVENTORY_SCOPE": "v1-1a4d7416cfb47511",
        }
        ok, lease = self.cs.claim_client_lease(
            "re2", account="ACCT", presentation_scopes=scopes)
        self.assertTrue(ok)
        self.assertEqual(lease["presentation_scopes"], scopes)
        with open(self.cs.LEASE_FILE, encoding="utf-8") as fh:
            persisted = json.load(fh)
        self.assertEqual(persisted["presentation_scopes"], scopes)
        expected = {
            "profile", "account", "what", "launcher_pid", "client_pid",
            "launcher_creation_time", "client_creation_time",
            "host", "computer_name", "token", "claimed_at", "presentation_scopes", "instance",
        }
        if self.cs._machine_id():
            expected.add("machine_id")
        self.assertEqual(set(persisted), expected)
        serialized = json.dumps(persisted)
        self.assertNotIn("SecretCharacterName", serialized)
        self.assertNotIn("AC_PASSWORD", serialized)

    def test_a_different_profile_cannot_take_a_held_slot(self):
        # The bug this pins: keying by profile would have let re3 through and
        # ac_login.py would then have closed re2's client.
        self.cs.claim_client_lease("re2", account="ACCT")
        ok, holder = self.cs.claim_client_lease("re3", account="ACCT")
        self.assertFalse(ok)
        self.assertEqual(holder["profile"], "re2")

    def test_handoff_to_the_client_pid_succeeds_and_outlives_the_launcher(self):
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok)
        self.assertTrue(self.cs.transfer_client_lease(lease["token"], os.getpid()))
        held = self.cs.client_lease_holder()
        self.assertEqual(held["client_pid"], os.getpid())
        self.assertEqual(held["what"], "acclient")
        # Launcher gone, client alive -> still held. This is the whole point of
        # the handoff, and the version keyed on the launcher pid got it wrong.
        held["launcher_pid"] = 2 ** 31 - 1
        self._write_lease(held)
        self.assertIsNotNone(self.cs.client_lease_holder())

    def test_handoff_requires_the_owner_token(self):
        ok, _lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok)
        self.assertFalse(self.cs.transfer_client_lease("not-the-token", os.getpid()))

    def test_reused_pid_is_reclaimable_but_matching_process_still_holds_lease(self):
        for owner in ("launcher", "client"):
            with self.subTest(owner=owner), \
                    mock.patch.object(self.cs, "_process_creation_time", return_value=1000):
                ok, lease = self.cs.claim_client_lease("re2")
                self.assertTrue(ok)
                if owner == "client":
                    self.assertTrue(self.cs.transfer_client_lease(lease["token"], os.getpid()))
                held = self.cs.client_lease_holder()
                self.assertEqual(held[f"{owner}_creation_time"], 1000)
                self.assertFalse(self.cs.claim_client_lease("re3")[0])
                # The PID is live, but its previous occupant created the lease.
                held[f"{owner}_creation_time"] = 999
                self._write_lease(held)
                self.assertIsNone(self.cs.client_lease_holder())
                reclaimed, new_lease = self.cs.claim_client_lease("re3")
                self.assertTrue(reclaimed)
                self.assertNotEqual(lease["token"], new_lease["token"])
                self.assertTrue(self.cs.release_client_lease(new_lease["token"]))

    def test_missing_creation_time_or_unreadable_identity_keeps_live_lease(self):
        for legacy in (True, False):
            with self.subTest(legacy=legacy):
                with mock.patch.object(self.cs, "_process_creation_time", return_value=1000):
                    ok, lease = self.cs.claim_client_lease("re2")
                    self.assertTrue(ok)
                    self.assertTrue(self.cs.transfer_client_lease(lease["token"], os.getpid()))
                held = self.cs._read_lease()
                if legacy:
                    del held["client_creation_time"]
                    del held["launcher_creation_time"]
                    self._write_lease(held)
                with mock.patch.object(self.cs, "_process_creation_time", return_value=None):
                    self.assertIsNotNone(self.cs.client_lease_holder())
                    self.assertFalse(self.cs.claim_client_lease("re3")[0])
                self.assertTrue(self.cs.release_client_lease(lease["token"]))

    def test_handoff_records_client_identity_and_unbinding_clears_it(self):
        client_pid = 2 ** 31 - 2
        identities = {os.getpid(): 1000, client_pid: 2000, None: None}
        with mock.patch.object(self.cs, "_process_creation_time", side_effect=identities.get), \
                mock.patch.object(self.cs, "_pid_alive", return_value=True):
            ok, lease = self.cs.claim_client_lease("re2")
            self.assertTrue(ok)
            self.assertTrue(self.cs.transfer_client_lease(lease["token"], client_pid))
            held = self.cs.client_lease_holder()
            self.assertEqual(held["launcher_creation_time"], 1000)
            self.assertEqual(held["client_creation_time"], 2000)
            self.assertTrue(self.cs.transfer_client_lease(lease["token"], None))
            held = self.cs.client_lease_holder()
            self.assertIsNone(held["client_creation_time"])
            self.assertEqual(held["launcher_creation_time"], 1000)

    @unittest.skipUnless(os.name == "nt", "process creation FILETIME is Windows-only")
    def test_real_windows_process_identity_is_recorded_and_compared(self):
        creation_time = self.cs._process_creation_time(os.getpid())
        self.assertIsInstance(creation_time, int)
        self.assertGreater(creation_time, 0)
        ok, lease = self.cs.claim_client_lease("re2")
        self.assertTrue(ok)
        self.assertEqual(lease["launcher_creation_time"], creation_time)
        self.assertTrue(self.cs.transfer_client_lease(lease["token"], os.getpid()))
        held = self.cs.client_lease_holder()
        self.assertEqual(held["client_creation_time"], creation_time)
        self.assertFalse(self.cs.claim_client_lease("re3")[0])
        held["client_creation_time"] = creation_time - 1
        self._write_lease(held)
        self.assertTrue(self.cs.claim_client_lease("re3")[0])

    def test_release_requires_the_owner_token(self):
        # A losing racer must not be able to delete the winner's lock.
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok)
        self.assertFalse(self.cs.release_client_lease("not-the-token"))
        self.assertIsNotNone(self.cs.client_lease_holder())
        self.assertTrue(self.cs.release_client_lease(lease["token"]))
        self.assertIsNone(self.cs.client_lease_holder())

    def test_failed_launch_releases_so_the_slot_is_not_stranded(self):
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok)
        self.cs.release_client_lease(lease["token"])
        ok2, _ = self.cs.claim_client_lease("re3", account="OTHER")
        self.assertTrue(ok2)

    def test_dead_client_pid_makes_the_slot_reclaimable(self):
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.cs.transfer_client_lease(lease["token"], os.getpid())
        held = self.cs.client_lease_holder()
        held["client_pid"] = 2 ** 31 - 1      # cannot be running
        held["launcher_pid"] = 2 ** 31 - 1
        self._write_lease(held)
        self.assertIsNone(self.cs.client_lease_holder())
        ok2, _ = self.cs.claim_client_lease("re3", account="OTHER")
        self.assertTrue(ok2)

    def test_foreign_host_lease_is_reported_not_stolen(self):
        # We cannot check another machine's pid, so refusing is the safe answer.
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        held = self.cs.client_lease_holder()
        held["host"] = "some-other-box"
        held["machine_id"] = "00000000-0000-0000-0000-000000000000"
        held["launcher_pid"] = 2 ** 31 - 1
        self._write_lease(held)
        still = self.cs.client_lease_holder()
        self.assertIsNotNone(still)
        self.assertEqual(still["host"], "some-other-box")
        ok2, holder = self.cs.claim_client_lease("re3")
        self.assertFalse(ok2)
        self.assertEqual(holder["host"], "some-other-box")

    def test_renamed_pc_with_matching_machine_id_frees_dead_process(self):
        with mock.patch.object(self.cs, "_machine_id", return_value="aaaa-bbbb-cccc"):
            ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
            self.assertTrue(ok)
            self.assertEqual(lease["machine_id"], "aaaa-bbbb-cccc")
            held = self.cs.client_lease_holder()
            # PC renamed, process still alive -> stays held.
            held["host"] = "old-pc-name"
            held["computer_name"] = "OLD-PC-NAME"
            self._write_lease(held)
            self.assertIsNotNone(self.cs.client_lease_holder())
            # PC renamed, process dead -> slot frees automatically.
            held["launcher_pid"] = 2 ** 31 - 1
            self._write_lease(held)
            self.assertIsNone(self.cs.client_lease_holder())
            ok2, _ = self.cs.claim_client_lease("re3", account="OTHER")
            self.assertTrue(ok2)

    def test_slot_release_on_different_host_does_not_claim_live_pid(self):
        import io
        import contextlib
        import ac_credentials

        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok)
        self.assertTrue(self.cs.transfer_client_lease(lease["token"], 12345))
        held = self.cs._read_lease()
        held["host"] = "OLD-BOX"
        held["computer_name"] = "OLD-BOX"
        held.pop("machine_id", None)
        held["claimed_at"] = 1700000000
        self._write_lease(held)

        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(ac_credentials, "cs", self.cs), \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = ac_credentials.main(["slot", "--release"])
        self.assertEqual(rc, 1)
        self.assertNotIn("LIVE client pid", err.getvalue())
        self.assertIn("OLD-BOX", err.getvalue())
        self.assertIn("2023-11-14 22:13:20 UTC", err.getvalue())
        self.assertIn("--force", err.getvalue())

        out2, err2 = io.StringIO(), io.StringIO()
        with mock.patch.object(ac_credentials, "cs", self.cs), \
                contextlib.redirect_stdout(out2), contextlib.redirect_stderr(err2):
            rc2 = ac_credentials.main(["slot", "--release", "--force"])
        self.assertEqual(rc2, 0)
        self.assertIsNone(self.cs.client_lease_holder())

    def test_corrupt_lease_is_not_a_live_holder(self):
        os.makedirs(os.path.dirname(self.cs.LEASE_FILE), exist_ok=True)
        with open(self.cs.LEASE_FILE, "w", encoding="utf-8") as fh:
            fh.write("{not json")
        self.assertIsNone(self.cs.client_lease_holder())
        ok, _ = self.cs.claim_client_lease("re2")
        self.assertTrue(ok)

    def test_no_lease_reads_as_free(self):
        self.assertIsNone(self.cs.client_lease_holder())

    def test_transfer_without_a_client_pid_keeps_the_launcher_holding_it(self):
        # bridge=False parses no pid line. The slot must stay held rather than
        # silently freeing while a client is coming up.
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(self.cs.transfer_client_lease(lease["token"], None))
        held = self.cs.client_lease_holder()
        self.assertIsNotNone(held)
        self.assertIsNone(held["client_pid"])
        self.assertIsNone(held["client_creation_time"])

    def test_unbound_lease_survives_worker_refresh_and_belongs_to_frontend(self):
        owner = os.getpid()
        with mock.patch.dict(os.environ, {"MATTEKAR_MCP_OWNER_PID": str(owner)}):
            with mock.patch.object(os, "getpid", return_value=owner + 1):
                ok, lease = self.cs.claim_client_lease("re2")
                self.assertTrue(ok)
                self.assertEqual(lease["launcher_pid"], owner)
                self.assertEqual(lease["launcher_creation_time"],
                                 self.cs._process_creation_time(owner))
                self.assertTrue(self.cs.transfer_client_lease(lease["token"], None))
            with mock.patch.object(os, "getpid", return_value=owner + 2):
                self.assertIsNotNone(self.cs.client_lease_holder())
                self.assertFalse(self.cs.claim_client_lease("re3")[0])
                with mock.patch.dict(os.environ, {"MATTEKAR_MCP_OWNER_PID": str(owner + 3)}):
                    self.assertFalse(self.cs.release_own_unbound_lease())
                self.assertTrue(self.cs.release_own_unbound_lease())
                self.assertIsNone(self.cs.client_lease_holder())

    def test_concurrent_claims_produce_exactly_one_winner(self):
        # The guard file's OS lock is what makes this safe; the earlier
        # check-then-write let two racers both believe they had won the slot.
        import threading
        results, guard = [], threading.Lock()

        def claim(i):
            ok, info = self.cs.claim_client_lease(f"re{i}", account="ACCT")
            with guard:
                results.append((ok, info))

        threads = [threading.Thread(target=claim, args=(i,)) for i in range(8)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        winners = [info for ok, info in results if ok]
        self.assertEqual(len(winners), 1, f"expected exactly one winner, got {len(winners)}")
        # And the winner is the profile actually recorded in the lease.
        self.assertEqual(self.cs.client_lease_holder()["profile"], winners[0]["profile"])

    def test_concurrent_claims_against_a_STALE_lease_produce_one_winner(self):
        # The race the O_EXCL version could not survive: everyone sees the same
        # stale lease, and an already-decided remove deletes the new winner's file.
        ok, lease = self.cs.claim_client_lease("seed", account="ACCT")
        self.assertTrue(ok)
        held = self.cs.client_lease_holder()
        held["client_pid"] = 2 ** 31 - 1
        held["launcher_pid"] = 2 ** 31 - 1
        self._write_lease(held)
        self.assertIsNone(self.cs.client_lease_holder())   # confirmed stale

        import threading
        results, guard = [], threading.Lock()
        start = threading.Barrier(8)

        def claim(i):
            start.wait()                                    # maximise overlap
            ok_i, info = self.cs.claim_client_lease(f"re{i}", account="ACCT")
            with guard:
                results.append((ok_i, info))

        threads = [threading.Thread(target=claim, args=(i,)) for i in range(8)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        winners = [i for ok_i, i in results if ok_i]
        self.assertEqual(len(winners), 1, f"expected one winner, got {len(winners)}")
        # The surviving file must be the winner's, not a loser's overwrite.
        self.assertEqual(self.cs.client_lease_holder()["token"], winners[0]["token"])

    def test_readers_never_observe_a_half_written_lease(self):
        # A claimer that has created but not yet written the file used to look
        # "corrupt" to a reader, which then deleted a live claim.
        import threading
        seen, guard = [], threading.Lock()
        stop = threading.Event()

        def reader():
            while not stop.is_set():
                holder = self.cs.client_lease_holder()
                if holder is not None:
                    with guard:
                        seen.append(holder.get("token"))

        t = threading.Thread(target=reader, daemon=True)
        t.start()
        tokens = []
        for i in range(25):
            ok, lease = self.cs.claim_client_lease(f"re{i % 3}", account="ACCT")
            if ok:
                tokens.append(lease["token"])
                self.cs.release_client_lease(lease["token"])
        stop.set()
        t.join(timeout=5)
        # Every token a reader saw must be one actually issued -- never a partial
        # or torn record.
        for tok in seen:
            self.assertIn(tok, tokens)

    def test_atomic_lease_replace_retries_a_brief_windows_reader_collision(self):
        real_replace = os.replace
        attempts = []

        def briefly_locked(source, destination):
            attempts.append((source, destination))
            if len(attempts) < 3:
                raise PermissionError("reader still holds the destination")
            return real_replace(source, destination)

        with mock.patch.object(self.cs.os, "replace", side_effect=briefly_locked):
            ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok)
        self.assertEqual(len(attempts), 3)
        self.assertEqual(self.cs.client_lease_holder()["token"], lease["token"])

    def test_own_unbound_lease_is_reclaimable_so_the_slot_cannot_strand(self):
        # The strand: a failed launch that could not resolve a client pid retains
        # the lease with client_pid=None. Liveness then falls back to OUR pid, the
        # caller kept no token, and the server refused its own launches forever --
        # including the restart_client that is meant to be the way out.
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok)
        self.assertTrue(self.cs.transfer_client_lease(lease["token"], None))
        self.assertIsNotNone(self.cs.client_lease_holder())      # live, unbound
        blocked, _ = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertFalse(blocked, "the unbound lease should block a fresh claim")

        self.assertTrue(self.cs.release_own_unbound_lease())
        self.assertIsNone(self.cs.client_lease_holder())
        ok2, _ = self.cs.claim_client_lease("re2", account="ACCT")
        self.assertTrue(ok2, "the slot must be reclaimable once cleared")

    def test_reclaim_refuses_a_lease_bound_to_a_client(self):
        # Clearing a BOUND lease would let the next launch close a live client.
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.cs.transfer_client_lease(lease["token"], os.getpid())
        self.assertFalse(self.cs.release_own_unbound_lease())
        self.assertIsNotNone(self.cs.client_lease_holder())

    def test_reclaim_refuses_another_processes_lease(self):
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.cs.transfer_client_lease(lease["token"], None)
        held = self.cs.client_lease_holder()
        held["launcher_pid"] = os.getppid()      # live, but not us
        held["launcher_creation_time"] = self.cs._process_creation_time(os.getppid())
        self._write_lease(held)
        self.assertFalse(self.cs.release_own_unbound_lease())
        self.assertIsNotNone(self.cs.client_lease_holder())

    def test_reclaim_refuses_a_previous_occupants_unbound_lease(self):
        with mock.patch.object(self.cs, "_process_creation_time", return_value=1000):
            ok, lease = self.cs.claim_client_lease("re2")
            self.assertTrue(ok)
            lease["launcher_creation_time"] = 999
            self._write_lease(lease)
            self.assertFalse(self.cs.release_own_unbound_lease())
            self.assertIsNotNone(self.cs._read_lease())
            self.assertTrue(self.cs.claim_client_lease("re3")[0])

    def test_reclaim_refuses_a_foreign_host_lease(self):
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.cs.transfer_client_lease(lease["token"], None)
        held = self.cs.client_lease_holder()
        held["host"] = "some-other-box"
        held["machine_id"] = "00000000-0000-0000-0000-000000000000"
        self._write_lease(held)
        self.assertFalse(self.cs.release_own_unbound_lease())

    def test_force_release_clears_anything(self):
        # The operator escape hatch behind `ac_credentials.py slot --release`.
        ok, lease = self.cs.claim_client_lease("re2", account="ACCT")
        self.cs.transfer_client_lease(lease["token"], os.getpid())
        self.assertTrue(self.cs.release_client_lease(force=True))
        self.assertIsNone(self.cs.client_lease_holder())

    def _write_lease(self, data):
        with open(self.cs.LEASE_FILE, "w", encoding="utf-8") as fh:
            json.dump(data, fh)

    # ---- the vault, only where it exists ----
    @unittest.skipUnless(os.name == "nt", "Credential Manager is Windows-only")
    def test_vault_round_trip_and_delete(self):
        if not self.cs.vault_available():
            self.skipTest("vault unreachable")
        profile = _unique_vault_profile("mattekar-selftest")
        try:
            self.cs.vault_write(profile, "SELFTEST_ACCT", "selftest-not-real")
            account, secret = self.cs.vault_read(profile)
            self.assertEqual(account, "SELFTEST_ACCT")
            self.assertEqual(secret, "selftest-not-real")
            # Look up this test's own entry: the listing also holds the user's real
            # profiles, and a failing assertIn would print all of them.
            self.assertEqual(dict(self.cs.vault_list()).get(profile), "SELFTEST_ACCT")
        finally:
            self.cs.vault_delete(profile)
        self.assertEqual(self.cs.vault_read(profile), (None, None))

    @unittest.skipUnless(os.name == "nt", "Credential Manager is Windows-only")
    def test_vault_calls_wait_for_a_peer_holding_the_vault_lock(self):
        # Concurrent Cred* calls from separate processes lose updates, so every
        # vault call must queue behind whoever holds the lock. A second handle in
        # this process contends exactly like a peer process would.
        if not self.cs.vault_available():
            self.skipTest("vault unreachable")
        with mock.patch.object(self.cs, "VAULT_GUARD_FILE", os.path.join(self.tmp, "vault.lock")), \
                mock.patch.object(self.cs, "_GUARD_TIMEOUT", 0.05):
            with self.cs.vault_lock():
                for call in (lambda: self.cs.vault_read("mattekar-absent-profile"),
                             self.cs.vault_list,
                             lambda: self.cs.vault_delete("mattekar-absent-profile")):
                    with self.assertRaises(self.cs.CredentialError) as ctx:
                        call()
                    self.assertIn("timed out", str(ctx.exception))
            self.assertEqual(self.cs.vault_read("mattekar-absent-profile"), (None, None))

    @unittest.skipUnless(os.name == "nt", "Credential Manager is Windows-only")
    def test_missing_profile_reads_as_absent_not_an_error(self):
        if not self.cs.vault_available():
            self.skipTest("vault unreachable")
        self.assertEqual(self.cs.vault_read("mattekar-absent-profile"), (None, None))

    @unittest.skipIf(os.name == "nt", "checks the non-Windows guard")
    def test_vault_is_unavailable_off_windows_with_a_useful_message(self):
        self.assertFalse(self.cs.vault_available())
        with self.assertRaises(self.cs.CredentialError) as ctx:
            self.cs.vault_read("anything")
        self.assertIn("Windows-only", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()
