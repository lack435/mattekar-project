"""Behavior tests for PR 2 unchanged-exporter update speedups and safety invariants (#9913)."""

from __future__ import annotations

import hashlib
import os
import stat
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

from tools.biome import provider_catalog_v1 as restored_environment
from tools.harness.restored_texture_fixtures import write_restored_manifests
from tools.rendition import activation_v1 as activation
from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1 as catalog
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import cookless_export_cache_v1 as export_cache
from tools.rendition import cookless_install_v1
from tools.rendition import dat_source_v1 as dat_source
from tools.rendition import install_record_v1 as install_record
from tools.rendition import production_pack_v1 as production
from tools.rendition import settings_apply_v1 as settings_apply
from tools.rendition import tier_files_v1 as tier_files
from tools.rendition.combined_install_v1 import build_combined_catalog


def _write_minimal_loose_root(cache: Path) -> Path:
    """Create a minimal complete loose root matching RUNTIME_LOOSE_FILES."""
    loose_root = cache / "AcAssets"
    for name in production.RUNTIME_LOOSE_FILES:
        path = loose_root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"x" + name.encode("ascii"))
    (loose_root / restored_environment.BINDINGS_RELATIVE_PATH).write_bytes(
        (Path(__file__).resolve().parents[2] / "tools" / "biome" / "data"
         / "species_bindings_v1.json").read_bytes())
    write_restored_manifests(loose_root)
    return loose_root


class FastUnchangedUpdatesTests(unittest.TestCase):
    def _unseal(self, path: Path) -> None:
        if os.name == "nt":
            # Replace via copy+rename so the new file has no Everyone DENY ACE, or remove ACL.
            # For an in-place bitrot test we need the SAME inode, so use icacls on Windows.
            import subprocess
            subprocess.run(["icacls", str(path), "/remove:d", "*S-1-1-0"],
                           check=True, capture_output=True)
        else:
            os.chmod(path, stat.S_IRUSR | stat.S_IWUSR)

    def test_single_pass_hash_on_cold_and_zero_rehash_on_base_update(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            cache = repo / "cache"
            _write_minimal_loose_root(cache)
            base_v1 = hashlib.sha256(b"base-v1").hexdigest()
            base_v2 = hashlib.sha256(b"base-v2").hexdigest()
            slot_key = "2072-982-994-" + "1" * 64

            def run_install(version: str, base_id: str, *, previous_local: Path | None = None,
                            verify_local: bool = False) -> str:
                with mock.patch.object(production, "validated_base_content_id", return_value=base_id):
                    return cookless_install_v1._prepare_local_set(
                        repo, repo / version, base_id, cache_root=cache, source_key=slot_key,
                        previous_local_root=previous_local, verify_local=verify_local)

            with (mock.patch.object(cookless_install_v1, "_python_closure_fingerprint", return_value="recipe-v1"),
                  mock.patch.object(cookless_install_v1, "build_combined_catalog",
                                    wraps=build_combined_catalog) as build_mock,
                  mock.patch.object(tier_files, "sha256", wraps=tier_files.sha256) as sha_mock):
                # Cold install: assemble_local_candidate seals loose files before hashing them once,
                # so activation skips redundant re-hashing of the same sealed hardlinks.
                cid1 = run_install("v1", base_v1)
                self.assertEqual(build_mock.call_count, 1)
                self.assertEqual(sha_mock.call_count, 0,
                                 "cold install should not hash sealed loose files a second time in activate")

                # Base update with previous_local_root: catalog is not rebuilt and 0 loose files are re-hashed.
                v1_local = repo / "v1" / "Mattekar" / "Rendition" / "Local"
                cid2 = run_install("v2", base_v2, previous_local=v1_local)
                self.assertEqual(cid2, cid1)
                self.assertEqual(build_mock.call_count, 1,
                                 "Base-only update must not rebuild the combined catalog")
                self.assertEqual(sha_mock.call_count, 0,
                                 "Base-only update with unchanged sealed loose files must not re-hash them")
                _ptr, v2_record = activation.inspect_active(
                    repo / "v2" / "Mattekar" / "Rendition" / "Local" / slot_key)
                self.assertEqual(v2_record.value["built_against_base_content_id"], base_v2)

                # Setup repair (--verify-local) on a fresh root: bypasses previous_local_root
                # reuse and hashes every loose file once post-seal (in assemble), never twice.
                sha_mock.reset_mock()
                cid_repair = run_install("v2-repair", base_v2, previous_local=v1_local, verify_local=True)
                self.assertEqual(cid_repair, cid2)
                self.assertEqual(build_mock.call_count, 2, "repair rebuilds catalog and re-verifies")
                self.assertEqual(sha_mock.call_count, 0,
                                 "repair hashes each sealed loose file once in assemble, not twice in activate")

    def test_an_install_parses_its_catalog_once_and_still_catches_damage(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            _write_minimal_loose_root(repo / "cache")
            base = hashlib.sha256(b"base").hexdigest()

            def install(version: str) -> str:
                return cookless_install_v1._prepare_local_set(
                    repo, repo / version, base, cache_root=repo / "cache", verify_local=True)

            assemble = production.assemble_local_candidate

            def assemble_then_damage(**arguments):
                candidate = assemble(**arguments)
                path = candidate.sources[install_record.CATALOG_NAME]
                data = bytearray(path.read_bytes())
                data[-1] ^= 1
                path.write_bytes(data)
                return candidate

            with (mock.patch.object(production, "validated_base_content_id", return_value=base),
                  mock.patch.object(cookless_install_v1, "_python_closure_fingerprint", return_value="recipe"),
                  mock.patch.object(catalog, "parse_mtrd", wraps=catalog.parse_mtrd) as parse):
                install("v1")
                self.assertEqual(parse.call_count, 1)
                with (mock.patch.object(production, "assemble_local_candidate", side_effect=assemble_then_damage),
                      self.assertRaisesRegex(activation.ActivationError, "catalog")):
                    install("v2")

    def test_corrupted_truncated_edited_and_forged_mtime_cache_files_rebuilt(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            cache = root / "cache"
            loose_root = cache / "AcAssets"
            loose_root.mkdir(parents=True)
            target = loose_root / "runtime-item-icons.accontent"
            good_bytes = b"GOOD_ICONS_PAYLOAD_0123456789ABCDEF"
            good_digest = hashlib.sha256(good_bytes).digest()
            cache_path = cache / "export-cache-v1.json"

            writer_script = root / "write_good.py"
            writer_script.write_text(
                f"from pathlib import Path\nPath({str(target)!r}).write_bytes({good_bytes!r})\n",
                encoding="utf-8")
            step = pack.ExportStep(
                label="runtime item icons",
                command=(sys.executable, str(writer_script)),
                outputs=(target,),
                uses_datpipe=False,
                producer_script=writer_script,
            )

            def run_step(expected_loose, *, verify_outputs=False):
                timings = []
                ok = pack._run_cached_export_steps(
                    [step], cache_path, "d" * 64, "p" * 64, timings,
                    use_cache=True, max_workers=1,
                    expected_loose=expected_loose, verify_outputs=verify_outputs)
                self.assertTrue(ok)
                return timings

            # 1. Cold run produces good_bytes; seal it as activation does.
            timings = run_step({})
            self.assertEqual(target.read_bytes(), good_bytes)
            self.assertEqual(timings[-1][0], "runtime item icons")
            self.assertTrue(activation.seal_loose_source(target))
            st = target.stat()
            expected = {target: (len(good_bytes), good_digest, st.st_dev, st.st_ino)}

            # Warm hit skips re-export.
            timings = run_step(expected)
            self.assertEqual(timings[-1][0], "runtime item icons (cached)")

            # 2. Truncated file in cache -> caught and rebuilt on normal update.
            truncated = target.with_suffix(".trunc")
            truncated.write_bytes(good_bytes[:8])
            activation.replace_name(truncated, target)
            timings = run_step(expected)
            self.assertEqual(timings[-1][0], "runtime item icons", "truncated output must re-export")
            self.assertEqual(target.read_bytes(), good_bytes)
            self.assertTrue(activation.seal_loose_source(target))
            st = target.stat()
            expected = {target: (len(good_bytes), good_digest, st.st_dev, st.st_ino)}

            # 3. Replaced file with identical size AND forged mtime_ns -> caught via inode/seal
            # mismatch on normal update and rebuilt.
            forged = target.with_suffix(".forged")
            corrupt_bytes = b"EVIL" + good_bytes[4:]
            self.assertEqual(len(corrupt_bytes), len(good_bytes))
            forged.write_bytes(corrupt_bytes)
            os.utime(forged, ns=(st.st_atime_ns, st.st_mtime_ns))
            activation.replace_name(forged, target)
            self.assertEqual(target.stat().st_mtime_ns, st.st_mtime_ns)
            timings = run_step(expected)
            self.assertEqual(timings[-1][0], "runtime item icons",
                             "replaced file with forged size+mtime must be caught and rebuilt")
            self.assertEqual(target.read_bytes(), good_bytes)
            self.assertTrue(activation.seal_loose_source(target))
            st = target.stat()
            expected = {target: (len(good_bytes), good_digest, st.st_dev, st.st_ino)}

            # 4. In-place bitrot (same inode, same size, forged mtime_ns, re-sealed):
            # normal update trusts sealed inode+size+mtime; Setup repair (verify_outputs=True)
            # hashes every file, catches the bitrot, and rebuilds it.
            self._unseal(target)
            target.write_bytes(corrupt_bytes)
            os.utime(target, ns=(st.st_atime_ns, st.st_mtime_ns))
            self.assertTrue(activation.seal_loose_source(target))
            self.assertEqual((target.stat().st_dev, target.stat().st_ino), (st.st_dev, st.st_ino))
            self.assertEqual(target.stat().st_mtime_ns, st.st_mtime_ns)

            timings_repair = run_step(expected, verify_outputs=True)
            self.assertEqual(timings_repair[-1][0], "runtime item icons",
                             "repair must catch in-place bitrot even with intact seal and forged mtime")
            self.assertEqual(target.read_bytes(), good_bytes)

    def test_interrupted_update_leaves_previous_version_playable(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            cache = repo / "cache"
            _write_minimal_loose_root(cache)
            base_v1 = hashlib.sha256(b"base-v1").hexdigest()
            base_v2 = hashlib.sha256(b"base-v2").hexdigest()
            slot_key = "2072-982-994-" + "2" * 64

            with mock.patch.object(cookless_install_v1, "_python_closure_fingerprint", return_value="recipe-v1"):
                with mock.patch.object(production, "validated_base_content_id", return_value=base_v1):
                    cid1 = cookless_install_v1._prepare_local_set(
                        repo, repo / "v1", base_v1, cache_root=cache, source_key=slot_key)

                v1_local = repo / "v1" / "Mattekar" / "Rendition" / "Local"
                # Simulate an interrupted update that fails mid-activation after staging.
                with (mock.patch.object(production, "validated_base_content_id", return_value=base_v2),
                      mock.patch.object(activation, "_publish_bytes",
                                        side_effect=OSError("simulated power loss"))):
                    with self.assertRaises(OSError):
                        cookless_install_v1._prepare_local_set(
                            repo, repo / "v2", base_v2, cache_root=cache, source_key=slot_key,
                            previous_local_root=v1_local)

                # Previous version remains completely intact and valid.
                pointer, record = activation.inspect_active(v1_local / slot_key)
                self.assertEqual(pointer.content_id, cid1)
                self.assertEqual(record.value["built_against_base_content_id"], base_v1)

                # Retrying the update succeeds and cleans up any interrupted staging directory.
                with mock.patch.object(production, "validated_base_content_id", return_value=base_v2):
                    cid2 = cookless_install_v1._prepare_local_set(
                        repo, repo / "v2", base_v2, cache_root=cache, source_key=slot_key,
                        previous_local_root=v1_local)
                self.assertEqual(cid2, cid1)
                v2_slot = repo / "v2" / "Mattekar" / "Rendition" / "Local" / slot_key
                self.assertFalse(any((v2_slot / activation.STAGING_NAME).iterdir()))

    def test_shared_corpora_hashed_once_cold_and_zero_warm_sealed(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            shared_file = root / "runtime-bound-mesh-corpus.accontent"
            shared_file.write_bytes(b"shared-corpus-bytes" * 1024)
            self.assertTrue(activation.seal_loose_source(shared_file))
            cache_file = root / export_cache.INPUT_HASH_CACHE_NAME

            # Cold run with memo + sealed cache: two callers share one disk read.
            memo: dict = {}
            sealed_cache = export_cache.SealedInputHashCache(cache_file)
            open_calls = 0
            real_open = Path.open

            def counting_open(path_self, *args, **kwargs):
                nonlocal open_calls
                if Path(path_self).resolve() == shared_file.resolve():
                    open_calls += 1
                return real_open(path_self, *args, **kwargs)

            with mock.patch.object(Path, "open", counting_open):
                d1 = export_cache._hash_paths([shared_file], root=root, memo=memo, sealed_cache=sealed_cache)
                d2 = export_cache._hash_paths([shared_file], root=root, memo=memo, sealed_cache=sealed_cache)
            self.assertEqual(d1, d2)
            self.assertEqual(open_calls, 1, "shared input must be hashed once per run, not twice")
            sealed_cache.save()

            # Second run (fresh process, empty memo, persisted sealed cache): 0 disk reads!
            open_calls = 0
            sealed_cache_2 = export_cache.SealedInputHashCache(cache_file)
            with mock.patch.object(Path, "open", counting_open):
                d3 = export_cache._hash_paths([shared_file], root=root, memo={}, sealed_cache=sealed_cache_2)
            self.assertEqual(d3, d1)
            self.assertEqual(open_calls, 0, "persisted sealed input hash cache must avoid re-reading sealed file")

            # Repair (verify=True): bypasses sealed cache and re-hashes.
            open_calls = 0
            with mock.patch.object(Path, "open", counting_open):
                d4 = export_cache._hash_paths([shared_file], root=root, memo={},
                                              sealed_cache=sealed_cache_2, verify=True)
            self.assertEqual(d4, d1)
            self.assertEqual(open_calls, 1, "verify=True must bypass sealed input hash cache")

    def test_concurrent_register_slot_preserves_all_slots(self):
        with tempfile.TemporaryDirectory() as temporary:
            local_root = Path(temporary).resolve() / "Local"
            errors: list[Exception] = []
            barrier = threading.Barrier(6)

            def register(index: int):
                try:
                    barrier.wait()
                    source = {
                        "key": f"2072-982-{index}-" + f"{index:064x}",
                        "dat": str(local_root.parent / f"dat-{index}"),
                        "overlay": None,
                        "dat_files": {},
                        "overlay_files": {},
                    }
                    dat_source.register_slot(local_root, source, make_default=(index == 0))
                except Exception as exc:
                    errors.append(exc)

            threads = [threading.Thread(target=register, args=(i,)) for i in range(6)]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
            self.assertEqual(errors, [])
            state = dat_source.strict_json.loads((local_root / dat_source.LOCAL_SOURCES_NAME).read_bytes())
            self.assertEqual(len(state["slots"]), 6, "concurrent register_slot calls must not lose slots")
            self.assertEqual(state["default"], "2072-982-0-" + "0" * 64)

    @unittest.skipUnless(os.name == "nt", "Windows byte locks also refuse writes")
    def test_new_lock_file_held_by_another_caller_is_waited_for(self):
        import msvcrt
        with tempfile.TemporaryDirectory() as temporary:
            for name, lock in (
                    ("sources.lock", lambda path: dat_source._file_lock(path, timeout=10.0)),
                    (settings_apply.LOCK_NAME, lambda path: settings_apply.writer_lock(path.parent))):
                with self.subTest(name=name):
                    path = Path(temporary) / name
                    released = threading.Event()
                    with path.open("a+b") as other:
                        # Another caller created the file and took the lock; the file is still empty.
                        msvcrt.locking(other.fileno(), msvcrt.LK_NBLCK, 1)

                        def release():
                            released.set()
                            msvcrt.locking(other.fileno(), msvcrt.LK_UNLCK, 1)

                        timer = threading.Timer(0.1, release)
                        timer.start()
                        try:
                            with lock(path):
                                self.assertTrue(released.is_set(), "the lock was taken while another caller held it")
                                # An older version writes the byte before it locks, so it must find one.
                                self.assertEqual(path.stat().st_size, 1)
                        finally:
                            timer.join()

    def test_dat_observation_cache_hits_and_invalidates_on_stamp_or_replacement(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            cache = root / "cache"
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat-content-" + name.encode("ascii"))
            stamps = {
                "dat_files": dat_source.observation_stamps(dat / name for name in pack.REQUIRED_DATS),
                "overlay_files": {},
            }
            self.assertIsNotNone(stamps["dat_files"])
            digest = "a" * 64
            datpipe_fp = "b" * 64
            self.assertIsNone(dat_source.load_dat_observation(cache, str(dat), None, stamps))

            dat_source.save_dat_observation(
                cache, str(dat), None, stamps,
                iterations="2072-982-994", digest=digest,
                check_dats_passed=datpipe_fp)
            loaded = dat_source.load_dat_observation(cache, str(dat), None, stamps)
            self.assertIsNotNone(loaded)
            self.assertEqual(loaded["iterations"], "2072-982-994")
            self.assertEqual(loaded["digest"], digest)
            self.assertEqual(loaded["check_dats_passed"], datpipe_fp)

            # Replacing a DAT file with a brand-new file of the exact same size and forged mtime
            # must miss because the OS file identity (dev, ino) changed.
            portal = dat / "client_portal.dat"
            orig_stat = portal.stat()
            replacement = dat / "client_portal.new"
            replacement.write_bytes(b"X" * orig_stat.st_size)
            os.utime(replacement, ns=(orig_stat.st_atime_ns, orig_stat.st_mtime_ns))
            os.replace(replacement, portal)
            os.utime(portal, ns=(orig_stat.st_atime_ns, orig_stat.st_mtime_ns))
            replaced_stamps = {
                "dat_files": dat_source.observation_stamps(dat / name for name in pack.REQUIRED_DATS),
                "overlay_files": {},
            }
            self.assertIsNone(
                dat_source.load_dat_observation(cache, str(dat), None, replaced_stamps),
                "same-size forged-mtime file replacement must invalidate DAT observation cache")

            # Missing/zero file identity fails closed and never hits cache.
            zero_id_stamps = {
                "dat_files": {name: {**row, "ino": 0} for name, row in stamps["dat_files"].items()},
                "overlay_files": {},
            }
            self.assertIsNone(dat_source.load_dat_observation(cache, str(dat), None, zero_id_stamps))

    def test_slot_work_lock_serializes_same_key_and_cleans_legacy_scoped_base(self):
        with tempfile.TemporaryDirectory() as temporary:
            cache = Path(temporary).resolve() / "cache"
            slot_key = "2072-982-994-" + "c" * 64
            events = []

            def worker(tag):
                with dat_source.slot_work_lock(cache, slot_key, timeout=10.0):
                    events.append(f"enter-{tag}")
                    time.sleep(0.1)
                    events.append(f"exit-{tag}")

            t1 = threading.Thread(target=worker, args=("a",))
            t2 = threading.Thread(target=worker, args=("b",))
            t1.start()
            t2.start()
            t1.join()
            t2.join()
            self.assertIn(events, (["enter-a", "exit-a", "enter-b", "exit-b"],
                                   ["enter-b", "exit-b", "enter-a", "exit-a"]),
                          "same-slot workers must never overlap inside slot_work_lock")

            legacy = cache / "scoped-base"
            legacy.mkdir(parents=True)
            (legacy / "rendition_catalog.bin").write_bytes(b"old-base")
            slot_cache = cache / "dat-sources" / ("d" * 32)
            slot_cache.mkdir(parents=True)
            dat_source.cleanup_legacy_scoped_base(cache, slot_cache)
            self.assertFalse(legacy.exists(), "legacy cache/scoped-base orphan must be removed")


if __name__ == "__main__":
    unittest.main()
