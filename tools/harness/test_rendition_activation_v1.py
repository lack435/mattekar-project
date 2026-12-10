import contextlib
import errno
import hashlib
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.rendition import activation_v1 as activation
from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1 as catalog
from tools.rendition import envelope_v1 as envelope
from tools.rendition import install_record_v1 as install


def slot(path: Path, name: str) -> artifact.ArtifactEntry:
    data = path.read_bytes()
    return artifact.ArtifactEntry(name, len(data), hashlib.sha256(data).digest())


# POSIX root ignores write permission bits, so the seal is only observable for other users.
WRITES_ARE_CHECKED = os.name == "nt" or os.geteuid() != 0
LOOSE = "AcAssets/terrain_world.bin"


def extended(path) -> Path:
    """The test's own view of a path past MAX_PATH: absolute, with the Windows ``\\\\?\\`` prefix."""
    absolute = os.path.abspath(path)
    return Path("\\\\?\\" + absolute if os.name == "nt" else absolute)


def link_directory(link: Path, target: Path) -> bool:
    """A junction on Windows (no privilege needed), a directory symlink elsewhere."""
    try:
        if os.name == "nt":
            import _winapi
            _winapi.CreateJunction(str(target), str(link))
        else:
            link.symlink_to(target, target_is_directory=True)
    except (OSError, NotImplementedError, AttributeError):
        return False
    return True


class LocalActivationTests(unittest.TestCase):
    def make_candidate(self, root: Path, generation: int, marker: bytes):
        source = root / f"source-{generation}"
        source.mkdir()
        catalog_bytes = catalog.build_catalog((), (), {}).data + marker
        # Catalog parsing must succeed, so distinguish identities through the payload
        # table instead of mutating the catalog bytes.
        catalog_bytes = catalog.build_catalog((), (), {}).data
        catalog_path = source / install.CATALOG_NAME
        catalog_path.write_bytes(catalog_bytes)
        files = {
            "Paks/pakchunk1-Windows.pak": b"pak" + marker,
            "Paks/pakchunk1-Windows.utoc": b"utoc" + marker,
            "Paks/pakchunk1-Windows.ucas": b"ucas" + marker,
            "AcAssets/terrain_world.bin": b"terrain" + marker,
        }
        sources = {install.CATALOG_NAME: catalog_path}
        for name, data in files.items():
            path = source.joinpath(*name.split("/"))
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            sources[name] = path
        containers = tuple(slot(sources[name], name) for name in tuple(files)[:3])
        loose = (slot(sources["AcAssets/terrain_world.bin"], "AcAssets/terrain_world.bin"),)
        table = artifact.ArtifactTable(catalog.PackRole.LOCAL, containers, loose)
        pack = envelope.PackEnvelope.create(
            pack_id="test-local",
            role=catalog.PackRole.LOCAL,
            producer_id="tests",
            producer_version="1.0.0",
            content_contract_min=7,
            content_contract_max=7,
            catalog_bytes=catalog_bytes,
            artifact_table_sha256=table.table_hash(),
            provenance=envelope.catalog_provenance(catalog_bytes),
        )
        envelope_path = source / install.ENVELOPE_NAME
        envelope_path.write_bytes(pack.canonical_json())
        sources[install.ENVELOPE_NAME] = envelope_path
        record = install.InstallRecord.create(
            state=install.InstallState.COMPLETE,
            accepted_contract_revision=7,
            accepted_contract_min=7,
            accepted_contract_max=7,
            built_against_base_content_id=b"b" * 32,
            required_capabilities=(),
            local_pack_id="test-local",
            local_content_id=pack.value["pack_content_id"],
            envelope=slot(envelope_path, install.ENVELOPE_NAME),
            catalog_slot=slot(catalog_path, install.CATALOG_NAME),
            containers=containers,
            loose=loose,
            producer_id="tests",
            producer_version="1.0.0",
            corpus_id=hashlib.sha256(marker).digest(),
            commit_generation=generation,
        )
        return record, sources

    def test_activation_copies_exact_paths_and_rotates_last_known_good(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            first, first_sources = self.make_candidate(root, 1, b"one")
            first_result = activation.activate(local, first, first_sources)
            self.assertTrue(first_result.changed)
            copied = first_result.set_path / "AcAssets" / "terrain_world.bin"
            self.assertEqual(copied.read_bytes(), b"terrainone")
            self.assertFalse(copied.samefile(first_sources["AcAssets/terrain_world.bin"]))
            self.assertEqual(
                install.parse((first_result.set_path / install.RECORD_NAME).read_bytes()).state,
                install.InstallState.COMPLETE,
            )

            second, second_sources = self.make_candidate(root, 2, b"two")
            second_result = activation.activate(local, second, second_sources)
            self.assertTrue(second_result.changed)
            backup = activation.active_record.parse(
                (local / activation.BACKUP_NAME).read_bytes())
            self.assertEqual(backup.content_id, first_result.active.content_id)

            (local / activation.ACTIVE_NAME).write_bytes(b"corrupt")
            recovery = activation.recover(local)
            self.assertEqual(
                recovery.outcome, activation.RecoveryOutcome.ACTIVE_POINTER_RECOVERED)
            self.assertEqual(recovery.active.content_id, first_result.active.content_id)

    def assert_fresh_chain(self, local: Path, result, generation: int):
        self.assertTrue(result.changed)
        self.assertEqual(result.active.commit_generation, generation)
        self.assertIsNone(result.active.previous_content_id)
        self.assertFalse((local / activation.BACKUP_NAME).exists())
        self.assertEqual([path.name for path in (local / activation.SETS_NAME).iterdir()],
                         [result.active.content_id])
        recovery = activation.recover(local)
        self.assertEqual(recovery.outcome, activation.RecoveryOutcome.ACTIVE_VALID)
        self.assertEqual(recovery.active, result.active)

    def test_activation_and_inspection_accept_a_redirected_install_ancestor(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            volume = root / "volume"
            volume.mkdir()
            mount = root / "mount"
            if not link_directory(mount, volume):
                self.skipTest("directory links unavailable")
            local = mount / "game" / "Local"
            first, second = self.activate_series(root, local, (b"one", b"two"))
            pointer, _ = activation.inspect_active(local)
            self.assertEqual(pointer, second.active)
            self.assertEqual(pointer.previous_content_id, first.active.content_id)
            self.assertTrue((volume / "game" / "Local" / activation.ACTIVE_NAME).is_file())

    def test_activation_refuses_redirects_at_and_below_local_root(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            outside = root / "outside"
            outside.mkdir()
            local_link = root / "linked-local"
            local = root / "Local"
            local.mkdir()
            if not (link_directory(local_link, outside)
                    and link_directory(local / activation.STAGING_NAME, outside)):
                self.skipTest("directory links unavailable")
            record, sources = self.make_candidate(root, 1, b"one")
            with self.assertRaisesRegex(activation.ActivationError, "Local activation root"):
                activation.activate(local_link, record, sources)
            with self.assertRaisesRegex(activation.ActivationError, "Local activation root"):
                activation.inspect_active(local_link)
            with self.assertRaisesRegex(activation.ActivationError, "Staging"):
                activation.activate(local, record, sources)
            self.assertEqual(list(outside.iterdir()), [])

    def test_reactivating_an_earlier_set_starts_a_fresh_chain(self):
        # Switching a checkout back to a commit built before (#2610): A -> B -> A. The set A
        # already on disk names generation 1 and extending the chain would make it cyclic.
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            first, first_sources = self.make_candidate(root, 1, b"one")
            first_result = activation.activate(local, first, first_sources)
            activation.activate(local, *self.make_candidate(root, 2, b"two"))
            again, again_sources = self.make_candidate(root, 3, b"one")
            result = activation.activate(local, again, again_sources)
            self.assertEqual(result.active.content_id, first_result.active.content_id)
            self.assert_fresh_chain(local, result, 3)
            self.assertEqual(
                install.parse((result.set_path / install.RECORD_NAME).read_bytes()).value[
                    "commit_generation"], 3)

            # The fresh chain extends normally afterwards.
            later = activation.activate(local, *self.make_candidate(root, 4, b"two"))
            self.assertEqual(later.active.previous_content_id, result.active.content_id)
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)

    def activate_series(self, root: Path, local: Path, markers):
        return [activation.activate(local, *self.make_candidate(root, generation, marker))
                for generation, marker in enumerate(markers, start=1)]

    def sets_and_history(self, local: Path):
        return ({path.name for path in (local / activation.SETS_NAME).iterdir()},
                {path.name for path in (local / activation.HISTORY_NAME).iterdir()})

    def test_activation_retires_every_set_older_than_the_backup(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            a, b, c, d = self.activate_series(root, local, (b"a", b"b", b"c", b"d"))
            sets, history = self.sets_and_history(local)
            self.assertEqual(sets, {d.active.content_id, c.active.content_id})
            # The backup's predecessor is the one Retired terminal; nothing else is kept.
            self.assertEqual(history, {f"{b.active.content_id}-{2:020d}{activation.RETIRED_SUFFIX}"})
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)

            # The last-known-good still rolls back, and its ancestry ends at the terminal.
            (local / activation.ACTIVE_NAME).write_bytes(b"corrupt")
            recovery = activation.recover(local)
            self.assertEqual(recovery.outcome, activation.RecoveryOutcome.ACTIVE_POINTER_RECOVERED)
            self.assertEqual(recovery.active, c.active)
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)
            e = activation.activate(local, *self.make_candidate(root, 5, b"e"))
            self.assertEqual(self.sets_and_history(local)[0], {e.active.content_id, c.active.content_id})
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)

    def test_a_retired_set_activates_again(self):
        # A set retention removed is rebuilt as an ordinary new generation; one the ancestry still
        # names as its Retired terminal starts a fresh chain, since the walk must stay acyclic.
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            a, _b, _c, d = self.activate_series(root, local, (b"a", b"b", b"c", b"d"))
            again = activation.activate(local, *self.make_candidate(root, 5, b"a"))
            self.assertEqual(again.active.content_id, a.active.content_id)
            self.assertEqual(again.active.previous_content_id, d.active.content_id)
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            self.activate_series(root, local, (b"a", b"b", b"c"))
            result = activation.activate(local, *self.make_candidate(root, 4, b"a"))
            self.assert_fresh_chain(local, result, 4)

    def test_a_corrupt_retired_terminal_is_never_treated_as_retired(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            self.activate_series(root, local, (b"a", b"b", b"c"))
            (terminal,) = (local / activation.HISTORY_NAME).iterdir()
            terminal.write_bytes(b"{}")
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.REPAIR_REQUIRED)

    def test_a_retirement_that_cannot_remove_a_set_never_fails_the_activation(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            a, _b = self.activate_series(root, local, (b"a", b"b"))
            with mock.patch.object(activation, "_remove_entry",
                                   side_effect=OSError("in use")), \
                    contextlib.redirect_stderr(io.StringIO()) as stderr:
                c = activation.activate(local, *self.make_candidate(root, 3, b"c"))
            self.assertIn("left for the next activation", stderr.getvalue())
            self.assertIn(a.active.content_id, self.sets_and_history(local)[0])
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)
            # The next activation removes what was left.
            d = activation.activate(local, *self.make_candidate(root, 4, b"d"))
            self.assertEqual(self.sets_and_history(local)[0], {d.active.content_id, c.active.content_id})

    def test_an_activation_past_the_ancestry_depth_bound_starts_a_fresh_chain(self):
        # A backstop: retention keeps the walk at two links plus a Retired edge, so only a bound
        # this small reaches it. The terminal edge counts toward the bound.
        with tempfile.TemporaryDirectory() as temporary, \
                mock.patch.object(activation.active_record, "MAX_ANCESTRY_DEPTH", 3):
            root = Path(temporary)
            local = root / "Local"
            for generation in (1, 2, 3):
                activation.activate(local, *self.make_candidate(root, generation, b"%d" % generation))
            result = activation.activate(local, *self.make_candidate(root, 4, b"4"))
            self.assert_fresh_chain(local, result, 4)

    def test_an_orphan_set_naming_another_generation_is_replaced(self):
        # An activation that died after renaming its set into place, before the pointer commit,
        # leaves a set whose install record names that run's generation.
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            activation.activate(local, *self.make_candidate(root, 1, b"one"))
            committed = (local / activation.ACTIVE_NAME).read_bytes()
            orphan = activation.activate(local, *self.make_candidate(root, 2, b"two"))
            (local / activation.ACTIVE_NAME).write_bytes(committed)
            activation.activate(local, *self.make_candidate(root, 3, b"three"))

            again, again_sources = self.make_candidate(root, 4, b"two")
            result = activation.activate(local, again, again_sources)
            self.assertEqual(result.active.content_id, orphan.active.content_id)
            self.assertEqual(result.active.commit_generation, 4)
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)

    def test_candidate_digest_mismatch_never_changes_active(self):
        # A resized source fails before staging; a same-size edit fails the staged set's
        # post-seal validation. Neither publishes anything.
        for tamper in (b"changed", b"terrainTWO"):
            for hardlink in (False, True):
                with self.subTest(tamper=tamper, hardlink_loose=hardlink), \
                        tempfile.TemporaryDirectory() as temporary:
                    root = Path(temporary)
                    local = root / "Local"
                    record, sources = self.make_candidate(root, 1, b"one")
                    sources[LOOSE].write_bytes(tamper)
                    with self.assertRaisesRegex(activation.ActivationError, "differs"):
                        activation.activate(local, record, sources, hardlink_loose=hardlink)
                    self.assertFalse((local / activation.ACTIVE_NAME).exists())
                    sets = local / activation.SETS_NAME
                    self.assertEqual(list(sets.iterdir()) if sets.exists() else [], [])

    def test_a_staged_artifact_modified_after_staging_is_rejected(self):
        # The staged set is validated once, after staging (and sealing), before it is marked
        # Complete: a byte changed between the copy and that validation must never go live.
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            first, first_sources = self.make_candidate(root, 1, b"one")
            activation.activate(local, first, first_sources)
            second, second_sources = self.make_candidate(root, 2, b"two")
            stage = activation._stage_sources

            def stage_then_modify(staging, sources, linked):
                stage(staging, sources, linked)
                # The staged copy is sealed, so the change arrives the way the seal still allows:
                # a same-length file renamed over the name.
                staged = staging.joinpath(*LOOSE.split("/"))
                replacement = staged.with_name("replacement.tmp")
                replacement.write_bytes(b"terrainTWO")
                os.replace(replacement, staged)

            with mock.patch.object(activation, "_stage_sources", side_effect=stage_then_modify):
                with self.assertRaisesRegex(activation.ActivationError, "staged artifact differs"):
                    activation.activate(local, second, second_sources)
            recovery = activation.recover(local)
            self.assertEqual(recovery.outcome, activation.RecoveryOutcome.ACTIVE_VALID)
            self.assertEqual(recovery.active.commit_generation, 1)
            self.assertFalse(
                (local / activation.SETS_NAME / second.value["local_content_id"]).exists())
            self.assertEqual(list((local / activation.STAGING_NAME).iterdir()), [])

    def test_reparse_backed_source_is_refused_before_linking(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            record, sources = self.make_candidate(root, 1, b"one")
            real = sources[LOOSE].with_name("real.bin")
            sources[LOOSE].rename(real)
            try:
                sources[LOOSE].symlink_to(real)
            except (OSError, NotImplementedError):
                self.skipTest("symlink creation unavailable")
            with self.assertRaisesRegex(activation.ActivationError, "reparse-backed"):
                activation.activate(root / "Local", record, sources, hardlink_loose=True)
            self.assertFalse((root / "Local" / activation.SETS_NAME).exists())

    def assert_in_place_writes_refused(self, path: Path):
        if not WRITES_ARE_CHECKED:
            return
        for mode in ("r+b", "ab", "wb"):
            with self.assertRaises(PermissionError, msg=mode):
                with open(path, mode):
                    pass

    def test_linked_loose_artifacts_are_sealed_and_the_cache_only_replaces_them(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            record, sources = self.make_candidate(root, 1, b"one")
            cached = sources[LOOSE]
            result = activation.activate(local, record, sources, hardlink_loose=True)
            staged = result.set_path / "AcAssets" / "terrain_world.bin"
            self.assertTrue(staged.samefile(cached))
            for name in (install.CATALOG_NAME, "Paks/pakchunk1-Windows.pak"):
                self.assertFalse(result.set_path.joinpath(*name.split("/")).samefile(sources[name]))
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)

            # An in-place write through the cache's name is refused ...
            self.assert_in_place_writes_refused(cached)
            self.assertEqual(staged.read_bytes(), b"terrainone")
            # ... while the cache's own update, a new file renamed over the name, still works and
            # never reaches the activated set.
            fresh = cached.with_name("fresh.tmp")
            fresh.write_bytes(b"re-exported")
            os.replace(fresh, cached)
            self.assertEqual(cached.read_bytes(), b"re-exported")
            self.assertEqual(staged.read_bytes(), b"terrainone")
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)

    def test_copied_artifacts_are_sealed_too(self):
        # The runtime bootstrap trusts a set's payload bytes at launch (issue #1973), so a copy --
        # every container, and every loose artifact of a non-linking activation -- is sealed too.
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            record, sources = self.make_candidate(root, 1, b"one")
            result = activation.activate(local, record, sources)
            for name in ("Paks/pakchunk1-Windows.ucas", LOOSE):
                staged = result.set_path.joinpath(*name.split("/"))
                self.assertFalse(staged.samefile(sources[name]))
                self.assert_in_place_writes_refused(staged)
                with open(sources[name], "r+b"):
                    pass  # the source keeps its own permissions
            self.assertEqual(activation.recover(local).outcome, activation.RecoveryOutcome.ACTIVE_VALID)
            shutil.rmtree(local)  # retirement still removes a sealed set

    def test_a_source_that_cannot_be_linked_or_sealed_is_copied(self):
        failures = {
            "another volume": mock.patch.object(
                activation.os, "link", side_effect=OSError(errno.EXDEV, "cross-device link")),
            "no seal": mock.patch.object(activation, "_seal", side_effect=OSError("no ACLs")),
        }
        for label, failure in failures.items():
            with self.subTest(label), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                local = root / "Local"
                record, sources = self.make_candidate(root, 1, b"one")
                with failure:
                    result = activation.activate(local, record, sources, hardlink_loose=True)
                staged = result.set_path / "AcAssets" / "terrain_world.bin"
                self.assertFalse(staged.samefile(sources[LOOSE]))
                self.assertEqual(os.stat(sources[LOOSE]).st_nlink, 1)
                self.assertEqual(activation.recover(local).outcome,
                                 activation.RecoveryOutcome.ACTIVE_VALID)
                with open(sources[LOOSE], "r+b"):
                    pass  # nothing links it, so nothing sealed it

    def test_linked_sets_retire_roll_back_and_clear_like_copies(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            record, sources = self.make_candidate(root, 1, b"one")
            cached = sources[LOOSE]
            # Two version folders activate the same content from one cache.
            old, current = root / "old" / "Local", root / "current" / "Local"
            activation.activate(old, record, sources, hardlink_loose=True)
            first = activation.activate(current, record, sources, hardlink_loose=True)
            self.assertEqual(os.stat(cached).st_nlink, 3)

            # Retiring a version deletes its whole folder; the other names keep the file sealed.
            shutil.rmtree(root / "old")
            self.assertEqual(os.stat(cached).st_nlink, 2)
            self.assert_in_place_writes_refused(cached)
            self.assertEqual(activation.recover(current).outcome,
                             activation.RecoveryOutcome.ACTIVE_VALID)

            # A newer linked generation, then a corrupt pointer, rolls back to the first set.
            second, second_sources = self.make_candidate(root, 2, b"two")
            activation.activate(current, second, second_sources, hardlink_loose=True)
            (current / activation.ACTIVE_NAME).write_bytes(b"corrupt")
            recovery = activation.recover(current)
            self.assertEqual(recovery.outcome, activation.RecoveryOutcome.ACTIVE_POINTER_RECOVERED)
            self.assertEqual(recovery.active.content_id, first.active.content_id)

            # An unrecoverable root is cleared, sealed links included; the cache keeps its file.
            (current / activation.ACTIVE_NAME).write_bytes(b"corrupt")
            (current / activation.BACKUP_NAME).write_bytes(b"corrupt")
            self.assertEqual(activation.reset_repair_required(current),
                             activation.RecoveryOutcome.REPAIR_REQUIRED)
            self.assertFalse((current / activation.SETS_NAME).exists())
            self.assertEqual(os.stat(cached).st_nlink, 1)
            self.assertEqual(cached.read_bytes(), b"terrainone")

    def test_activation_removes_staging_left_by_an_interrupted_run(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            record, sources = self.make_candidate(root, 1, b"one")
            cached = sources[LOOSE]
            # A player install killed after staging its sealed link, before its cleanup ran.
            with mock.patch.object(activation, "_replace_write_through",
                                   side_effect=RuntimeError("killed")), \
                    mock.patch.object(activation.shutil, "rmtree"):
                with self.assertRaisesRegex(RuntimeError, "killed"):
                    activation.activate(local, record, sources, hardlink_loose=True)
            staging = local / activation.STAGING_NAME
            (killed,) = staging.iterdir()
            self.assertTrue(killed.joinpath(*LOOSE.split("/")).samefile(cached))
            self.assert_in_place_writes_refused(cached)
            # A hand-made leftover, and links that lead out of the staging tree.
            outside = root / "outside"
            outside.mkdir()
            (outside / "keep.bin").write_bytes(b"keep")
            stale = staging / "stale"
            (stale / "AcAssets").mkdir(parents=True)
            (stale / "AcAssets" / "x.bin").write_bytes(b"x")
            linked = (link_directory(stale / "AcAssets" / "escape", outside)
                      and link_directory(staging / "escape", outside))

            log = io.StringIO()
            with contextlib.redirect_stderr(log):
                result = activation.activate(local, record, sources, hardlink_loose=True)

            self.assertEqual(list(staging.iterdir()), [])
            for name in (killed.name, "stale", *(("escape",) if linked else ())):
                self.assertIn(name, log.getvalue())
            self.assertTrue(result.changed)
            self.assertEqual(activation.inspect_active(local)[0].content_id,
                             result.active.content_id)
            self.assertTrue(result.set_path.joinpath(*LOOSE.split("/")).samefile(cached))
            self.assertEqual(cached.read_bytes(), b"terrainone")
            self.assertEqual(os.stat(cached).st_nlink, 2)  # the cache and the new set only
            self.assert_in_place_writes_refused(cached)
            self.assertEqual((outside / "keep.bin").read_bytes(), b"keep")

    def test_a_stale_staging_entry_that_cannot_be_removed_never_blocks_activation(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            stale = local / activation.STAGING_NAME / "held"
            stale.mkdir(parents=True)
            (stale / "x.bin").write_bytes(b"x")
            first, first_sources = self.make_candidate(root, 1, b"one")
            log = io.StringIO()
            with mock.patch.object(activation.shutil, "rmtree", side_effect=PermissionError("in use")), \
                    contextlib.redirect_stderr(log):
                self.assertTrue(activation.activate(local, first, first_sources).changed)
            self.assertIn("held", log.getvalue())
            self.assertTrue((stale / "x.bin").exists())
            self.assertEqual(activation.recover(local).outcome,
                             activation.RecoveryOutcome.ACTIVE_VALID)

            # The next activation retries.
            second, second_sources = self.make_candidate(root, 2, b"two")
            with contextlib.redirect_stderr(io.StringIO()):
                activation.activate(local, second, second_sources)
            self.assertFalse(stale.exists())

    def test_migration_callback_runs_before_pointer_commit(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            record, sources = self.make_candidate(root, 1, b"one")

            def interrupt_migration():
                self.assertFalse((local / activation.ACTIVE_NAME).exists())
                raise OSError("injected migration interruption")

            with self.assertRaisesRegex(OSError, "migration"):
                activation.activate(
                    local, record, sources,
                    before_pointer_commit=interrupt_migration)
            self.assertFalse((local / activation.ACTIVE_NAME).exists())
            self.assertTrue((local / activation.SETS_NAME /
                             record.value["local_content_id"]).is_dir())

    def test_install_state_rewrite_preserves_identity_fields(self):
        with tempfile.TemporaryDirectory() as temporary:
            record, _sources = self.make_candidate(Path(temporary), 1, b"one")
            incomplete = record.with_state(install.InstallState.INCOMPLETE)
            self.assertEqual(incomplete.state, install.InstallState.INCOMPLETE)
            self.assertEqual(
                incomplete.value["local_content_id"], record.value["local_content_id"])
            self.assertNotEqual(incomplete.canonical_json(), record.canonical_json())

    def test_bootstrap_receipt_or_payload_corruption_rolls_back(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            first, first_sources = self.make_candidate(root, 1, b"one")
            first_result = activation.activate(local, first, first_sources)
            second, second_sources = self.make_candidate(root, 2, b"two")
            second_result = activation.activate(local, second, second_sources)
            (second_result.set_path / activation.BOOTSTRAP_RECORD_NAME).write_bytes(b"corrupt")

            recovery = activation.recover(local)
            self.assertEqual(
                recovery.outcome, activation.RecoveryOutcome.ACTIVE_POINTER_RECOVERED)
            self.assertEqual(recovery.active.content_id, first_result.active.content_id)

    def test_install_lock_refuses_concurrent_activation(self):
        with tempfile.TemporaryDirectory() as temporary:
            local = Path(temporary) / "Local"
            with activation.exclusive_install_lock(local):
                with self.assertRaisesRegex(activation.ActivationError, "in use|owns"):
                        with activation.exclusive_install_lock(local):
                            self.fail("a second activator acquired install.lock")

    def test_dangling_active_pointer_requires_repair(self):
        with tempfile.TemporaryDirectory() as temporary:
            local = Path(temporary) / "Local"
            local.mkdir()
            dangling = local / activation.ACTIVE_NAME
            try:
                dangling.symlink_to(local / "missing-pointer-target")
            except (OSError, NotImplementedError):
                self.skipTest("symlink creation unavailable")
            recovery = activation.recover(local)
            self.assertEqual(
                recovery.outcome, activation.RecoveryOutcome.REPAIR_REQUIRED)
            self.assertTrue(dangling.is_symlink())

    def test_reset_repair_required_clears_only_unrecoverable_sets_under_lock(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            first, first_sources = self.make_candidate(root, 1, b"one")
            activation.activate(local, first, first_sources)
            second, second_sources = self.make_candidate(root, 2, b"two")
            activation.activate(local, second, second_sources)

            # A recoverable set (backup intact) is repaired, not cleared.
            (local / activation.ACTIVE_NAME).write_bytes(b"corrupt")
            self.assertEqual(
                activation.reset_repair_required(local),
                activation.RecoveryOutcome.ACTIVE_POINTER_RECOVERED)
            self.assertTrue((local / activation.SETS_NAME).exists())

            # Corrupt BOTH pointers -> REPAIR_REQUIRED -> the set state is cleared while the lock file is
            # preserved, leaving a clean NO_LOCAL_CONTENT root that activation can rebuild.
            (local / activation.ACTIVE_NAME).write_bytes(b"corrupt")
            (local / activation.BACKUP_NAME).write_bytes(b"corrupt")
            self.assertEqual(
                activation.reset_repair_required(local),
                activation.RecoveryOutcome.REPAIR_REQUIRED)
            self.assertTrue((local / activation.LOCK_NAME).exists())
            self.assertFalse((local / activation.ACTIVE_NAME).exists())
            self.assertFalse((local / activation.BACKUP_NAME).exists())
            self.assertFalse((local / activation.SETS_NAME).exists())
            self.assertEqual(
                activation.recover(local).outcome,
                activation.RecoveryOutcome.NO_LOCAL_CONTENT)

    def test_a_long_local_root_works_in_a_process_without_the_long_path_opt_in(self):
        # Issue #1894: most machines leave LongPathsEnabled off, so a Local set whose paths
        # pass MAX_PATH must not depend on it. This machine may be opted in, so the scenario
        # runs in a child process that first clears its own opt-in (the PEB bit
        # RtlAreLongPathsEnabled reads).
        if os.name != "nt":
            self.skipTest("MAX_PATH and the long-path opt-in are Windows-only")
        repository = Path(__file__).resolve().parents[2]
        child = subprocess.run(
            [sys.executable, "-B", "-c", _NOT_LONG_PATH_AWARE_CHILD, str(repository)],
            cwd=repository, capture_output=True, text=True, timeout=120)
        if child.returncode == _CHILD_SKIPPED:
            self.skipTest(child.stdout.strip())
        self.assertEqual(child.returncode, 0, child.stdout + child.stderr)

    def run_long_local_root_scenario(self):
        """The child's scenario: every activation step under a Local root whose set artifact
        paths pass MAX_PATH while its staged artifact paths do not (the #1894 shape)."""
        temporary = tempfile.mkdtemp()
        try:
            root = Path(temporary)
            local = root
            while len(str(local / "Local")) < LONG_LOCAL_ROOT_LENGTH:
                local /= "d" * min(60, LONG_LOCAL_ROOT_LENGTH - len(str(local / "Local")))
            local /= "Local"
            self.assertLess(len(str(local)), 200, "the temporary folder is too deep")
            record, sources = self.make_candidate(root, 1, b"one")
            cached = sources[LOOSE]

            first = activation.activate(local, record, sources, hardlink_loose=True)
            linked = local / activation.SETS_NAME / first.active.content_id / LOOSE
            self.assertGreater(len(str(linked)), 260)
            self.assertLess(len(str(local / activation.STAGING_NAME / ("0" * 32) / LOOSE)), 260)
            self.assertTrue(first.set_path.joinpath(*LOOSE.split("/")).samefile(cached))
            self.assertEqual(activation.inspect_active(local)[0].content_id,
                             first.active.content_id)
            self.assertEqual(activation.recover(local).outcome,
                             activation.RecoveryOutcome.ACTIVE_VALID)
            self.assert_in_place_writes_refused(cached)

            # A stale Staging leftover deeper than MAX_PATH goes with the next activation,
            # a second generation that rotates the backup pointer.
            stale = extended(local / activation.STAGING_NAME / "stale" / ("s" * 120))
            stale.mkdir(parents=True)
            (stale / "x.bin").write_bytes(b"x")
            second, second_sources = self.make_candidate(root, 2, b"two")
            with contextlib.redirect_stderr(io.StringIO()):
                activation.activate(local, second, second_sources, hardlink_loose=True)
            self.assertEqual(list(extended(local / activation.STAGING_NAME).iterdir()), [])
            self.assertEqual(activation.inspect_active(local)[0].content_id,
                             second.value["local_content_id"])
            (local / activation.ACTIVE_NAME).write_bytes(b"corrupt")
            recovery = activation.recover(local)
            self.assertEqual(recovery.outcome, activation.RecoveryOutcome.ACTIVE_POINTER_RECOVERED)
            self.assertEqual(recovery.active.content_id, first.active.content_id)

            # A Base rebind clears the whole root, then activates as the first generation.
            third, third_sources = self.make_candidate(root, 3, b"three")
            rebound = activation.activate(local, third, third_sources, hardlink_loose=True,
                                          rebind_base_content_id="0" * 64)
            self.assertTrue(rebound.changed)
            self.assertEqual(activation.inspect_active(local)[0].content_id,
                             rebound.active.content_id)

            # An unrecoverable root is cleared, deep sealed links included.
            (local / activation.ACTIVE_NAME).write_bytes(b"corrupt")
            (local / activation.BACKUP_NAME).write_bytes(b"corrupt")
            self.assertEqual(activation.reset_repair_required(local),
                             activation.RecoveryOutcome.REPAIR_REQUIRED)
            self.assertFalse(extended(local / activation.SETS_NAME).exists())
            self.assertEqual(os.stat(cached).st_nlink, 1)
        finally:
            shutil.rmtree(extended(temporary))


# Local roots this long give Sets paths past MAX_PATH and Staging paths short of it.
LONG_LOCAL_ROOT_LENGTH = 180
_CHILD_SKIPPED = 77
_NOT_LONG_PATH_AWARE_CHILD = f"""
import ctypes, sys, unittest
ntdll = ctypes.WinDLL("ntdll")
ntdll.RtlGetCurrentPeb.restype = ctypes.c_void_p
ntdll.RtlAreLongPathsEnabled.restype = ctypes.c_ubyte
# PEB byte 3, bit 7: IsLongPathAwareProcess, set from the manifest at process start.
flags = ctypes.c_ubyte.from_address(ntdll.RtlGetCurrentPeb() + 3)
flags.value &= 0x7F
if ntdll.RtlAreLongPathsEnabled():
    print("cannot clear this process's long-path opt-in")
    sys.exit({_CHILD_SKIPPED})
sys.path.insert(0, sys.argv[1])
from tools.harness import test_rendition_activation_v1 as tests
result = unittest.TextTestRunner(stream=sys.stdout, verbosity=2).run(
    tests.LocalActivationTests("run_long_local_root_scenario"))
sys.exit(0 if result.wasSuccessful() else 1)
"""


if __name__ == "__main__":
    unittest.main()
