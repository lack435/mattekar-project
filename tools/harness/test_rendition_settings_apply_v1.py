import hashlib
import json
import os
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.rendition import settings_apply_v1 as settings
from tools.rendition import strict_json


BASE_GAME = b"[/Script/Engine.GameUserSettings]\nResolutionSizeX=1280\n"
BASE_LOCAL = b"[/Script/AcBridge.MattekarPlayerSettings]\nWorldArt=0\n"
CANDIDATE_GAME = b"[/Script/Engine.GameUserSettings]\nResolutionSizeX=1920\n"
CANDIDATE_LOCAL = b"[/Script/AcBridge.MattekarPlayerSettings]\nWorldArt=2\n"
DEFAULT_GAME = b"[/Script/Engine.GameUserSettings]\nResolutionSizeX=1600\n"
DEFAULT_LOCAL = b"[/Script/AcBridge.MattekarPlayerSettings]\nWorldArt=1\n"


class SettingsApplyV1Tests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        (self.root / settings.GAME_USER_NAME).write_bytes(BASE_GAME)
        (self.root / settings.MATTEKAR_USER_NAME).write_bytes(BASE_LOCAL)

    def tearDown(self):
        self.temp.cleanup()

    def active_pair_at(self, root):
        def optional(path):
            try:
                return path.read_bytes()
            except FileNotFoundError:
                return None
        return (
            optional(root / settings.GAME_USER_NAME),
            optional(root / settings.MATTEKAR_USER_NAME),
        )

    def active_pair(self):
        return self.active_pair_at(self.root)

    def recover(self):
        return settings.recover(self.root, DEFAULT_GAME, DEFAULT_LOCAL)

    def encode_tampered(self, value):
        body = dict(value)
        body.pop("checksum", None)
        value["checksum"] = hashlib.sha256(strict_json.canonical_bytes(
            body, max_bytes=settings.MAX_JOURNAL_BYTES,
            label="tampered settings record",
        )).hexdigest()
        return strict_json.canonical_bytes(
            value, max_bytes=settings.MAX_JOURNAL_BYTES,
            label="tampered settings record",
        )

    def test_normal_commit_is_canonical_and_round_trips(self):
        record = settings.commit_pair(
            self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, generation=7)
        self.assertEqual(self.active_pair(), (CANDIDATE_GAME, CANDIDATE_LOCAL))
        self.assertEqual(record.phase, settings.Phase.COMMITTED)
        self.assertEqual(record.committed_pair, settings.CommittedPair.CANDIDATE)
        encoded = (self.root / settings.JOURNAL_NAME).read_bytes()
        self.assertEqual(encoded, settings.encode_record(settings.parse_record(encoded)))
        self.assertEqual(self.recover().outcome, "validated_committed")

    def test_native_codec_golden_vector_stays_byte_identical(self):
        game_base = b"[Game]\nBase=1\n"
        mattekar_base = b"[Mattekar]\nBase=1\n"
        game_candidate = b"[Game]\nCandidate=2\n"
        mattekar_candidate = b"[Mattekar]\nCandidate=2\n"
        transaction_id = 42
        baseline = settings._active_ref((game_base, mattekar_base))
        record = settings.SettingsApplyRecord(
            transaction_id,
            7,
            settings.Phase.PREPARED,
            settings.CommittedPair.NONE,
            baseline,
            settings._pair_ref(
                settings._pair_paths(transaction_id, "backup"),
                (game_base, mattekar_base),
            ),
            settings._pair_ref(
                settings._pair_paths(transaction_id, "candidate"),
                (game_candidate, mattekar_candidate),
            ),
        )
        encoded = settings.encode_record(record)
        self.assertEqual(len(encoded), 1654)
        self.assertEqual(
            hashlib.sha256(encoded).hexdigest(),
            "6f54c65f1ef787fef549118d630fbcb8a4bf12446691fb58721dcdd5b9485952",
        )
        self.assertEqual(
            record.checksum(),
            "e9e75241aa5bac66edef613f9dc743914731c8856489776e8a8b668751b2b406",
        )

        maximum = strict_json.U64_MAX
        fresh_baseline = settings._active_ref((None, None))
        maximum_record = settings.SettingsApplyRecord(
            maximum,
            maximum,
            settings.Phase.COMMITTED,
            settings.CommittedPair.CANDIDATE,
            fresh_baseline,
            settings._pair_ref(
                settings._pair_paths(maximum, "backup"), (None, None)
            ),
            settings._pair_ref(
                settings._pair_paths(maximum, "candidate"),
                (game_candidate, mattekar_candidate),
            ),
        )
        maximum_encoded = settings.encode_record(maximum_record)
        self.assertEqual(len(maximum_encoded), 1697)
        self.assertEqual(
            hashlib.sha256(maximum_encoded).hexdigest(),
            "c2cd32b1449c2dca0b1676acd92961491feddd5d31449eca4d0c9abe0d5114cd",
        )
        self.assertEqual(
            maximum_record.checksum(),
            "c30c8dd93f7c40b7ec5a193183233939b7adcd1f142770cc1d30b1e44e544aa5",
        )

    def test_no_journal_does_not_rewrite_an_existing_pair(self):
        result = self.recover()
        self.assertEqual(result.outcome, "no_journal")
        self.assertIsNone(result.record)
        self.assertEqual(self.active_pair(), (BASE_GAME, BASE_LOCAL))

    def test_unjournaled_half_pair_preserves_the_surviving_file(self):
        (self.root / settings.MATTEKAR_USER_NAME).unlink()
        result = self.recover()
        self.assertEqual(result.outcome, "completed_unjournaled_pair")
        self.assertFalse(result.reported_corruption)
        self.assertEqual(self.active_pair(), (BASE_GAME, DEFAULT_LOCAL))
        self.assertEqual(result.record.settings_commit_generation, 1)

    def test_unjournaled_mattekar_half_pair_is_also_preserved(self):
        (self.root / settings.GAME_USER_NAME).unlink()
        result = self.recover()
        self.assertEqual(result.outcome, "completed_unjournaled_pair")
        self.assertFalse(result.reported_corruption)
        self.assertEqual(self.active_pair(), (DEFAULT_GAME, BASE_LOCAL))

    def test_zero_byte_unjournaled_half_pair_repairs_defaults(self):
        (self.root / settings.GAME_USER_NAME).write_bytes(b"")
        (self.root / settings.MATTEKAR_USER_NAME).unlink()
        result = self.recover()
        self.assertEqual(result.outcome, "incomplete_unjournaled_pair_defaults")
        self.assertTrue(result.reported_corruption)
        self.assertEqual(self.active_pair(), (DEFAULT_GAME, DEFAULT_LOCAL))

    def test_every_commit_crash_point_recovers_one_complete_pair(self):
        expected = {
            "after_prepared": (BASE_GAME, BASE_LOCAL),
            "after_first_replace": (BASE_GAME, BASE_LOCAL),
            "after_second_replace": (CANDIDATE_GAME, CANDIDATE_LOCAL),
            "after_files_replaced": (CANDIDATE_GAME, CANDIDATE_LOCAL),
            "after_committed": (CANDIDATE_GAME, CANDIDATE_LOCAL),
        }
        for failpoint, pair in expected.items():
            with self.subTest(failpoint=failpoint):
                with tempfile.TemporaryDirectory() as directory:
                    root = Path(directory)
                    (root / settings.GAME_USER_NAME).write_bytes(BASE_GAME)
                    (root / settings.MATTEKAR_USER_NAME).write_bytes(BASE_LOCAL)
                    with self.assertRaises(settings.InjectedCrash):
                        settings.commit_pair(
                            root, CANDIDATE_GAME, CANDIDATE_LOCAL, 2, failpoint)
                    result = settings.recover(root, DEFAULT_GAME, DEFAULT_LOCAL)
                    self.assertIn(result.outcome, {
                        "restored_baseline", "completed_candidate",
                        "validated_committed",
                    })
                    self.assertEqual(
                        ((root / settings.GAME_USER_NAME).read_bytes(),
                         (root / settings.MATTEKAR_USER_NAME).read_bytes()),
                        pair,
                    )

    def test_fresh_profile_crash_never_accepts_half_a_pair(self):
        (self.root / settings.GAME_USER_NAME).unlink()
        (self.root / settings.MATTEKAR_USER_NAME).unlink()
        with self.assertRaises(settings.InjectedCrash):
            settings.commit_pair(
                self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 1,
                "after_first_replace")
        result = self.recover()
        self.assertEqual(result.outcome, "restored_baseline")
        self.assertEqual(self.active_pair(), (None, None))
        self.assertEqual(self.recover().outcome, "validated_committed")

    def test_committed_drift_preserves_the_complete_active_pair(self):
        settings.commit_pair(self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 3)
        (self.root / settings.GAME_USER_NAME).write_bytes(b"corrupt")
        result = self.recover()
        self.assertEqual(result.outcome, "committed_active_preserved")
        self.assertTrue(result.reported_corruption)
        self.assertEqual(self.active_pair(), (b"corrupt", CANDIDATE_LOCAL))
        self.assertEqual(result.record.settings_commit_generation, 4)

    def test_committed_incomplete_active_pair_restores_the_baseline(self):
        settings.commit_pair(self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 3)
        (self.root / settings.MATTEKAR_USER_NAME).unlink()
        result = self.recover()
        self.assertEqual(
            result.outcome, "committed_corruption_restored_baseline")
        self.assertTrue(result.reported_corruption)
        self.assertEqual(self.active_pair(), (BASE_GAME, BASE_LOCAL))

    def test_committed_zero_byte_active_file_restores_the_baseline(self):
        settings.commit_pair(self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 3)
        (self.root / settings.GAME_USER_NAME).write_bytes(b"")
        result = self.recover()
        self.assertEqual(
            result.outcome, "committed_corruption_restored_baseline")
        self.assertTrue(result.reported_corruption)
        self.assertEqual(self.active_pair(), (BASE_GAME, BASE_LOCAL))

    def test_unjournaled_zero_byte_active_file_repairs_to_defaults(self):
        (self.root / settings.GAME_USER_NAME).write_bytes(b"")
        result = self.recover()
        self.assertEqual(result.outcome, "incomplete_unjournaled_pair_defaults")
        self.assertTrue(result.reported_corruption)
        self.assertEqual(self.active_pair(), (DEFAULT_GAME, DEFAULT_LOCAL))

    def test_unrecoverable_pair_is_quarantined_and_defaults_are_atomic(self):
        with self.assertRaises(settings.InjectedCrash):
            settings.commit_pair(
                self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 4,
                "after_first_replace")
        record = settings.parse_record(
            (self.root / settings.JOURNAL_NAME).read_bytes())
        (self.root / record.backup.game_user.path).write_bytes(b"bad")
        result = self.recover()
        self.assertEqual(result.outcome, "incomplete_pair_defaults")
        self.assertTrue(result.reported_corruption)
        self.assertEqual(self.active_pair(), (DEFAULT_GAME, DEFAULT_LOCAL))
        self.assertTrue((self.root / (
            settings.JOURNAL_NAME + ".quarantine.1")).exists())

    def test_invalid_journal_preserves_a_complete_active_pair(self):
        (self.root / settings.JOURNAL_NAME).write_bytes(b'{"schema":"broken"}')
        result = self.recover()
        self.assertEqual(result.outcome, "invalid_journal_active_preserved")
        self.assertTrue(result.reported_corruption)
        self.assertIsNotNone(result.record)
        self.assertEqual(result.record.settings_commit_generation, 1)
        self.assertEqual(self.active_pair(), (BASE_GAME, BASE_LOCAL))
        self.assertTrue((self.root / settings.JOURNAL_NAME).exists())
        self.assertTrue((self.root / (
            settings.JOURNAL_NAME + ".quarantine.corrupt")).exists())
        self.assertFalse((self.root / (
            settings.GAME_USER_NAME + ".quarantine.corrupt")).exists())

    def test_invalid_journal_zero_byte_active_file_repairs_to_defaults(self):
        (self.root / settings.JOURNAL_NAME).write_bytes(b'{"schema":"broken"}')
        (self.root / settings.GAME_USER_NAME).write_bytes(b"")
        result = self.recover()
        self.assertEqual(result.outcome, "invalid_journal_defaults")
        self.assertTrue(result.reported_corruption)
        self.assertEqual(self.active_pair(), (DEFAULT_GAME, DEFAULT_LOCAL))

    def test_invalid_journal_with_half_pair_repairs_defaults(self):
        (self.root / settings.MATTEKAR_USER_NAME).unlink()
        (self.root / settings.JOURNAL_NAME).write_bytes(b'{"schema":"broken"}')
        result = self.recover()
        self.assertEqual(result.outcome, "invalid_journal_defaults")
        self.assertEqual(self.active_pair(), (DEFAULT_GAME, DEFAULT_LOCAL))

    def test_oversized_journal_is_bounded_and_preserves_complete_active_pair(self):
        (self.root / settings.JOURNAL_NAME).write_bytes(
            b"x" * (settings.MAX_JOURNAL_BYTES + 1))
        result = self.recover()
        self.assertEqual(result.outcome, "invalid_journal_active_preserved")
        self.assertEqual(self.active_pair(), (BASE_GAME, BASE_LOCAL))
        self.assertEqual(result.record.settings_commit_generation, 1)

    def test_lost_or_invalid_journal_after_partial_commit_restores_backup_pair(self):
        for journal_state, expected_outcome in (
                ("missing", "orphaned_transaction_restored_backup"),
                ("invalid", "invalid_journal_restored_orphaned_backup")):
            with self.subTest(journal_state=journal_state):
                with tempfile.TemporaryDirectory() as directory:
                    root = Path(directory)
                    (root / settings.GAME_USER_NAME).write_bytes(BASE_GAME)
                    (root / settings.MATTEKAR_USER_NAME).write_bytes(BASE_LOCAL)
                    with self.assertRaises(settings.InjectedCrash):
                        settings.commit_pair(
                            root, CANDIDATE_GAME, CANDIDATE_LOCAL, 5,
                            "after_first_replace")
                    journal = root / settings.JOURNAL_NAME
                    if journal_state == "missing":
                        journal.unlink()
                    else:
                        journal.write_bytes(b'{"schema":"broken"}')
                    result = settings.recover(root, DEFAULT_GAME, DEFAULT_LOCAL)
                    self.assertEqual(result.outcome, expected_outcome)
                    self.assertEqual(
                        ((root / settings.GAME_USER_NAME).read_bytes(),
                         (root / settings.MATTEKAR_USER_NAME).read_bytes()),
                        (BASE_GAME, BASE_LOCAL),
                    )
                    self.assertEqual(result.record.settings_commit_generation, 1)

    def test_lost_or_invalid_journal_after_commit_republishes_candidate(self):
        for fresh_profile in (False, True):
            for journal_state, expected_outcome in (
                    ("missing", "orphaned_transaction_republished_candidate"),
                    ("invalid", "invalid_journal_republished_orphaned_candidate")):
                with self.subTest(
                        fresh_profile=fresh_profile, journal_state=journal_state):
                    with tempfile.TemporaryDirectory() as directory:
                        root = Path(directory)
                        if not fresh_profile:
                            (root / settings.GAME_USER_NAME).write_bytes(BASE_GAME)
                            (root / settings.MATTEKAR_USER_NAME).write_bytes(BASE_LOCAL)
                        settings.commit_pair(
                            root, CANDIDATE_GAME, CANDIDATE_LOCAL, 5)
                        journal = root / settings.JOURNAL_NAME
                        if journal_state == "missing":
                            journal.unlink()
                        else:
                            journal.write_bytes(b'{"schema":"broken"}')
                        result = settings.recover(
                            root, DEFAULT_GAME, DEFAULT_LOCAL)
                        self.assertEqual(result.outcome, expected_outcome)
                        self.assertEqual(
                            ((root / settings.GAME_USER_NAME).read_bytes(),
                             (root / settings.MATTEKAR_USER_NAME).read_bytes()),
                            (CANDIDATE_GAME, CANDIDATE_LOCAL),
                        )
                        self.assertEqual(
                            result.record.settings_commit_generation, 1)
                        self.assertFalse(any(
                            root.glob(
                                settings.GAME_USER_NAME + ".quarantine.*")))

    def test_oversized_active_file_is_quarantined_and_repaired(self):
        (self.root / settings.GAME_USER_NAME).write_bytes(
            b"x" * (settings.MAX_SETTINGS_FILE_BYTES + 1))
        result = self.recover()
        self.assertEqual(result.outcome, "incomplete_unjournaled_pair_defaults")
        self.assertEqual(self.active_pair(), (DEFAULT_GAME, DEFAULT_LOCAL))
        self.assertTrue((self.root / (
            settings.GAME_USER_NAME + ".quarantine.corrupt")).exists())

    def test_defaults_are_validated_before_recovery_mutates_the_profile(self):
        settings.commit_pair(
            self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, generation=7)
        active_before = self.active_pair()
        journal_before = (self.root / settings.JOURNAL_NAME).read_bytes()
        oversized = b"x" * (settings.MAX_SETTINGS_FILE_BYTES + 1)
        with self.assertRaisesRegex(settings.SettingsApplyError, "v1 bound"):
            settings.recover(self.root, oversized, DEFAULT_LOCAL)
        self.assertEqual(self.active_pair(), active_before)
        self.assertEqual(
            (self.root / settings.JOURNAL_NAME).read_bytes(), journal_before)

    def test_failed_writer_lock_acquisition_is_not_unlocked(self):
        if settings.os.name == "nt":
            import msvcrt
            with mock.patch.object(
                    msvcrt, "locking", side_effect=OSError("lock failed")) as locking:
                with self.assertRaisesRegex(OSError, "lock failed"):
                    with settings.writer_lock(self.root):
                        self.fail("an unacquired lock must not yield")
            self.assertEqual(locking.call_count, 1)
        else:
            import fcntl
            with mock.patch.object(
                    fcntl, "flock", side_effect=OSError("lock failed")) as flock:
                with self.assertRaisesRegex(OSError, "lock failed"):
                    with settings.writer_lock(self.root):
                        self.fail("an unacquired lock must not yield")
            self.assertEqual(flock.call_count, 1)

    def test_new_transaction_directories_flush_each_parent_boundary(self):
        with mock.patch.object(
                settings, "_sync_directory",
                wraps=settings._sync_directory) as sync_directory:
            record = settings.commit_pair(
                self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 1)
        flushed = {Path(call.args[0]) for call in sync_directory.call_args_list}
        work = self.root / settings.WORK_DIRECTORY
        self.assertIn(self.root, flushed)
        self.assertIn(work, flushed)
        self.assertIn(work / f"{record.transaction_id:020d}", flushed)

    def test_transactions_are_monotonic_and_retention_is_bounded(self):
        first = settings.commit_pair(
            self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 10)
        second = settings.commit_pair(
            self.root, DEFAULT_GAME, DEFAULT_LOCAL, 11)
        self.assertEqual(second.transaction_id, first.transaction_id + 1)
        directories = [entry.name for entry in (
            self.root / settings.WORK_DIRECTORY).iterdir() if entry.is_dir()]
        self.assertEqual(directories, [f"{second.transaction_id:020d}"])
        self.assertEqual(self.active_pair(), (DEFAULT_GAME, DEFAULT_LOCAL))

    def test_transaction_id_advances_when_only_the_journal_survives(self):
        first = settings.commit_pair(
            self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 10)
        shutil.rmtree(self.root / settings.WORK_DIRECTORY)
        non_ascii = self.root / settings.WORK_DIRECTORY / (chr(0x660) * 20)
        non_ascii.mkdir(parents=True)
        second = settings.commit_pair(
            self.root, DEFAULT_GAME, DEFAULT_LOCAL, 11)
        self.assertEqual(second.transaction_id, first.transaction_id + 1)
        third = settings.commit_pair(
            self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 11)
        self.assertEqual(third.settings_commit_generation, 12)
        self.assertEqual(self.active_pair(), (CANDIDATE_GAME, CANDIDATE_LOCAL))

    def test_rebaseline_crash_matrix_and_stale_generation_converge(self):
        for failpoint in (
                "after_prepared", "after_first_replace", "after_second_replace",
                "after_files_replaced", "after_committed"):
            with self.subTest(failpoint=failpoint):
                with tempfile.TemporaryDirectory() as directory:
                    root = Path(directory)
                    (root / settings.GAME_USER_NAME).write_bytes(BASE_GAME)
                    (root / settings.MATTEKAR_USER_NAME).write_bytes(BASE_LOCAL)
                    settings.commit_pair(
                        root, CANDIDATE_GAME, CANDIDATE_LOCAL, 7)
                    (root / settings.GAME_USER_NAME).write_bytes(BASE_GAME)
                    (root / settings.MATTEKAR_USER_NAME).write_bytes(BASE_LOCAL)
                    with self.assertRaises(settings.InjectedCrash):
                        settings.rebaseline_and_commit_pair(
                            root, DEFAULT_GAME, DEFAULT_LOCAL, 7, failpoint)
                    result = settings.recover(root, DEFAULT_GAME, DEFAULT_LOCAL)
                    self.assertIn(result.outcome, {
                        "restored_baseline", "completed_candidate",
                        "validated_committed",
                    })
                    self.assertIn(self.active_pair_at(root), {
                        (BASE_GAME, BASE_LOCAL),
                        (DEFAULT_GAME, DEFAULT_LOCAL),
                    })

        (self.root / settings.JOURNAL_NAME).unlink(missing_ok=True)
        shutil.rmtree(self.root / settings.WORK_DIRECTORY, ignore_errors=True)
        settings.commit_pair(
            self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 20)
        (self.root / settings.GAME_USER_NAME).unlink()
        with self.assertRaises(settings.InjectedCrash):
            settings.rebaseline_and_commit_pair(
                self.root, DEFAULT_GAME, DEFAULT_LOCAL, 20,
                "after_rebaseline_peer_fill")
        result = self.recover()
        self.assertEqual(result.outcome, "committed_active_preserved")
        self.assertEqual(
            self.active_pair(), (DEFAULT_GAME, CANDIDATE_LOCAL))
        self.assertEqual(result.record.settings_commit_generation, 21)

    def test_zero_generation_and_half_baseline_fail_before_publication(self):
        with self.assertRaises(settings.SettingsApplyError):
            settings.commit_pair(
                self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 0)
        self.assertFalse((self.root / settings.JOURNAL_NAME).exists())
        (self.root / settings.MATTEKAR_USER_NAME).unlink()
        with self.assertRaisesRegex(
                settings.SettingsApplyError, "baseline is an incomplete pair"):
            settings.commit_pair(
                self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 1)

    def test_strict_parser_rejects_unknown_duplicate_traversal_and_checksum(self):
        record = settings.commit_pair(
            self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 5)
        value = record.to_json()
        value["unknown"] = 1
        with self.assertRaisesRegex(settings.SettingsApplyError, "members"):
            settings.parse_record((json.dumps(value) + "\n").encode("ascii"))
        encoded = settings.encode_record(record)
        duplicate = encoded.replace(
            b'{\n  "backup":', b'{\n  "phase": "Prepared",\n  "backup":', 1)
        with self.assertRaisesRegex(settings.SettingsApplyError, "duplicate"):
            settings.parse_record(duplicate)
        value = record.to_json()
        value["backup"]["game_user"]["path"] = "../escape.ini"
        with self.assertRaisesRegex(settings.SettingsApplyError, "normalized relative"):
            settings.parse_record(self.encode_tampered(value))
        value = record.to_json()
        value["backup"]["game_user"]["path"] = "unicode-\u2603.ini"
        with self.assertRaisesRegex(settings.SettingsApplyError, "bounded ASCII"):
            settings.parse_record(self.encode_tampered(value))
        value = record.to_json()
        value["checksum"] = "f" * 64
        with self.assertRaisesRegex(settings.SettingsApplyError, "checksum mismatch"):
            settings.parse_record((json.dumps(value) + "\n").encode("ascii"))

    def test_recovery_crashes_between_restored_files_then_converges(self):
        for failpoint in (
                "after_recovery_first_replace", "after_recovery_second_replace"):
            with self.subTest(failpoint=failpoint):
                with tempfile.TemporaryDirectory() as directory:
                    root = Path(directory)
                    (root / settings.GAME_USER_NAME).write_bytes(BASE_GAME)
                    (root / settings.MATTEKAR_USER_NAME).write_bytes(BASE_LOCAL)
                    with self.assertRaises(settings.InjectedCrash):
                        settings.commit_pair(
                            root, CANDIDATE_GAME, CANDIDATE_LOCAL, 2,
                            "after_first_replace")
                    with self.assertRaises(settings.InjectedCrash):
                        settings.recover(
                            root, DEFAULT_GAME, DEFAULT_LOCAL,
                            failpoint=failpoint)
                    result = settings.recover(root, DEFAULT_GAME, DEFAULT_LOCAL)
                    self.assertEqual(result.outcome, "restored_baseline")
                    self.assertEqual(
                        ((root / settings.GAME_USER_NAME).read_bytes(),
                         (root / settings.MATTEKAR_USER_NAME).read_bytes()),
                        (BASE_GAME, BASE_LOCAL),
                    )

    def test_committed_baseline_reclassification_is_retention_bounded(self):
        record = settings.commit_pair(
            self.root, CANDIDATE_GAME, CANDIDATE_LOCAL, 3)
        (self.root / settings.GAME_USER_NAME).write_bytes(BASE_GAME)
        (self.root / settings.MATTEKAR_USER_NAME).write_bytes(BASE_LOCAL)
        (self.root / record.backup.game_user.path).write_bytes(b"bad")
        stale = self.root / settings.WORK_DIRECTORY / "00000000000000000000"
        stale.mkdir()
        result = self.recover()
        self.assertEqual(result.outcome, "committed_baseline_reclassified")
        self.assertEqual(self.active_pair(), (BASE_GAME, BASE_LOCAL))
        self.assertFalse(stale.exists())

    def test_quarantine_never_overwrites_an_earlier_copy(self):
        first_payload = b"x" * (settings.MAX_SETTINGS_FILE_BYTES + 1)
        (self.root / settings.GAME_USER_NAME).write_bytes(first_payload)
        (self.root / settings.MATTEKAR_USER_NAME).unlink()
        self.recover()
        first = self.root / (
            settings.GAME_USER_NAME + ".quarantine.corrupt")
        self.assertEqual(first.read_bytes(), first_payload)
        (self.root / settings.JOURNAL_NAME).unlink()
        shutil.rmtree(self.root / settings.WORK_DIRECTORY)
        (self.root / settings.MATTEKAR_USER_NAME).unlink()
        second_payload = b"y" * (settings.MAX_SETTINGS_FILE_BYTES + 1)
        (self.root / settings.GAME_USER_NAME).write_bytes(second_payload)
        self.recover()
        self.assertEqual(first.read_bytes(), first_payload)
        self.assertEqual((self.root / (
            settings.GAME_USER_NAME + ".quarantine.corrupt.1")).read_bytes(),
            second_payload)

    def test_quarantine_retains_only_the_two_newest_events(self):
        for event in range(3):
            journal = self.root / settings.JOURNAL_NAME
            if journal.exists():
                journal.unlink()
            work = self.root / settings.WORK_DIRECTORY
            if work.exists():
                shutil.rmtree(work)
            marker = f"event-{event}".encode("ascii")
            repeats = settings.MAX_SETTINGS_FILE_BYTES // len(marker) + 1
            (self.root / settings.GAME_USER_NAME).write_bytes(
                (marker * repeats)[:settings.MAX_SETTINGS_FILE_BYTES + 1])
            local = self.root / settings.MATTEKAR_USER_NAME
            if local.exists():
                local.unlink()
            self.recover()
        quarantines = sorted(self.root.glob(
            settings.GAME_USER_NAME + ".quarantine.*"))
        self.assertEqual(len(quarantines), settings.MAX_QUARANTINE_SETS)
        self.assertFalse((self.root / (
            settings.GAME_USER_NAME + ".quarantine.corrupt")).exists())

    def test_quarantine_groups_do_not_merge_and_empty_event_does_not_reap(self):
        first = self.root / (
            settings.GAME_USER_NAME + ".quarantine.corrupt")
        first.write_bytes(b"first")
        journal = self.root / settings.JOURNAL_NAME
        journal.write_bytes(b"invalid")
        suffix = settings._quarantine(
            self.root, 0, names=(settings.JOURNAL_NAME,))
        self.assertEqual(suffix, "corrupt.1")
        second = self.root / (
            settings.JOURNAL_NAME + ".quarantine.corrupt.1")
        self.assertTrue(first.exists())
        self.assertTrue(second.exists())
        settings._quarantine(
            self.root, 0, names=(settings.JOURNAL_NAME,))
        self.assertTrue(first.exists())
        self.assertTrue(second.exists())

    def test_quarantine_tie_break_uses_numeric_transaction_order(self):
        older = self.root / (
            settings.GAME_USER_NAME + ".quarantine.9")
        newer = self.root / (
            settings.GAME_USER_NAME + ".quarantine.10")
        older.write_bytes(b"older")
        newer.write_bytes(b"newer")
        tied_time = 1_000_000_000
        os.utime(older, ns=(tied_time, tied_time))
        os.utime(newer, ns=(tied_time, tied_time))
        (self.root / settings.JOURNAL_NAME).write_bytes(b"current")
        settings._quarantine(
            self.root, 11, names=(settings.JOURNAL_NAME,))
        self.assertFalse(older.exists())
        self.assertTrue(newer.exists())
        self.assertTrue((self.root / (
            settings.JOURNAL_NAME + ".quarantine.11")).exists())

    def test_candidate_and_journal_bounds_fail_before_publication(self):
        too_large = b"x" * (settings.MAX_SETTINGS_FILE_BYTES + 1)
        with self.assertRaises(settings.SettingsApplyError):
            settings.commit_pair(self.root, too_large, CANDIDATE_LOCAL, 1)
        self.assertFalse((self.root / settings.JOURNAL_NAME).exists())
        with self.assertRaises(settings.SettingsApplyError):
            settings.parse_record(b" " * (settings.MAX_JOURNAL_BYTES + 1))


if __name__ == "__main__":
    unittest.main()
