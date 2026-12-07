"""Guards for ue/Tools/manifest_io.py -- the shared atomic-write / fail-loud-read
helper the static, GFX, and skeletal importers checkpoint their manifests through.

Two regressions these exist to prevent, both of which shipped for months:

- a torn checkpoint. The importers write their manifests after every chunk so a
  killed run keeps its progress; a truncating in-place write made that checkpoint
  the thing a kill destroyed.
- a silently swallowed read. Returning {} for an unreadable manifest made every
  incremental skip miss, so one corrupt file re-imported a whole family with no
  diagnostic instead of reporting that the incremental state was gone.
"""

import importlib.util
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock


REPO = pathlib.Path(__file__).resolve().parents[2]
TOOLS = REPO / "ue" / "Tools"


def load_module(name="manifest_io"):
    import sys
    sys.path.insert(0, str(TOOLS))
    try:
        spec = importlib.util.spec_from_file_location(
            f"{name}_test", TOOLS / f"{name}.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    finally:
        sys.path.pop(0)


manifest_io = load_module()


class WriteJsonAtomicTests(unittest.TestCase):
    def test_creates_the_destination_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "nested", "deeper", "map.json")
            manifest_io.write_json_atomic(path, {"a": 1}, indent=1)
            with open(path, encoding="utf-8") as fh:
                self.assertEqual(json.load(fh), {"a": 1})

    def test_a_failed_write_leaves_the_previous_content_intact(self):
        """The whole point: a reader sees fully-old or fully-new, never a prefix."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            manifest_io.write_json_atomic(path, {"first": "value"}, indent=1)

            # A value json cannot serialize fails mid-dump, after the temp file is
            # open -- exactly the shape of a kill partway through a large manifest.
            with self.assertRaises(TypeError):
                manifest_io.write_json_atomic(path, {"bad": {1, 2, 3}}, indent=1)

            with open(path, encoding="utf-8") as fh:
                self.assertEqual(json.load(fh), {"first": "value"})

    def test_a_failed_write_strands_no_temp_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            with self.assertRaises(TypeError):
                manifest_io.write_json_atomic(path, {"bad": {1, 2, 3}}, indent=1)
            self.assertEqual(os.listdir(tmp), [])

    def test_a_kill_during_the_write_strands_no_temp_file(self):
        """BaseException, not just Exception: KeyboardInterrupt must clean up too."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            with mock.patch.object(manifest_io.json, "dump",
                                   side_effect=KeyboardInterrupt):
                with self.assertRaises(KeyboardInterrupt):
                    manifest_io.write_json_atomic(path, {"a": 1}, indent=1)
            self.assertEqual(os.listdir(tmp), [])

    def test_publishes_by_rename_rather_than_writing_in_place(self):
        """A rename is what makes the update atomic; an in-place write is not."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            manifest_io.write_json_atomic(path, {"first": "value"}, indent=1)
            with mock.patch.object(manifest_io.os, "replace") as replace:
                manifest_io.write_json_atomic(path, {"second": "value"}, indent=1)
            self.assertEqual(replace.call_count, 1)
            # The destination still holds the old content: nothing was written to it
            # directly, so the rename is genuinely the publishing step.
            with open(path, encoding="utf-8") as fh:
                self.assertEqual(json.load(fh), {"first": "value"})

    def test_replace_retries_past_a_transient_watcher_handle(self):
        """On Windows a file watcher / the Search indexer momentarily holding the destination makes
        os.replace raise PermissionError; the write must retry rather than fail the run."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            real_replace = os.replace
            calls = {"n": 0}

            def flaky(src, dst):
                calls["n"] += 1
                if calls["n"] <= 2:
                    raise PermissionError(13, "Access is denied")
                return real_replace(src, dst)

            with mock.patch.object(manifest_io.os, "name", "nt"), \
                    mock.patch.object(manifest_io.os, "replace", side_effect=flaky), \
                    mock.patch.object(manifest_io.time, "sleep") as sleep:
                manifest_io.write_json_atomic(path, {"a": 1}, indent=1)
            self.assertEqual(calls["n"], 3)        # two transient failures, then success
            self.assertEqual(sleep.call_count, 2)  # one backoff per retry
            with open(path, encoding="utf-8") as fh:
                self.assertEqual(json.load(fh), {"a": 1})
            self.assertEqual([f for f in os.listdir(tmp)
                              if f.endswith(manifest_io._TEMP_SUFFIX)], [])

    def test_a_persistent_replace_denial_gives_up_bounded_and_preserves_content(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            manifest_io.write_json_atomic(path, {"first": "value"}, indent=1)  # prior content
            attempts = len(manifest_io._REPLACE_RETRY_DELAYS) + 1
            with mock.patch.object(manifest_io.os, "name", "nt"), \
                    mock.patch.object(manifest_io.os, "replace",
                                      side_effect=PermissionError(13, "Access is denied")) as replace, \
                    mock.patch.object(manifest_io.time, "sleep") as sleep:
                with self.assertRaises(PermissionError):
                    manifest_io.write_json_atomic(path, {"second": "value"}, indent=1)
            self.assertEqual(replace.call_count, attempts)      # bounded, not unbounded spin
            self.assertEqual(sleep.call_count, attempts - 1)    # one backoff per retry, none after the last
            # Temp cleaned up AND the prior destination is intact -- a reader still sees fully-old.
            self.assertEqual(os.listdir(tmp), ["map.json"])
            with open(path, encoding="utf-8") as fh:
                self.assertEqual(json.load(fh), {"first": "value"})

    def test_a_posix_permission_error_is_not_retried(self):
        """The retry is a Windows watcher/indexer workaround; on POSIX a PermissionError from
        rename is a genuine permissions failure and must surface immediately, not spin for ~3s."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            with mock.patch.object(manifest_io.os, "name", "posix"), \
                    mock.patch.object(manifest_io.os, "replace",
                                      side_effect=PermissionError(13, "denied")), \
                    mock.patch.object(manifest_io.time, "sleep") as sleep:
                with self.assertRaises(PermissionError):
                    manifest_io.write_json_atomic(path, {"a": 1}, indent=1)
            sleep.assert_not_called()

    def test_concurrent_writers_do_not_collide_on_one_temp_name(self):
        """Parallel shard/cohort workers can target the same path; temp names are unique."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            seen = []
            real_replace = manifest_io.os.replace

            def capture(src, dst):
                seen.append(src)
                return real_replace(src, dst)

            with mock.patch.object(manifest_io.os, "replace", side_effect=capture):
                manifest_io.write_json_atomic(path, {"a": 1}, indent=1)
                manifest_io.write_json_atomic(path, {"a": 2}, indent=1)
            self.assertEqual(len(seen), 2)
            self.assertNotEqual(seen[0], seen[1])

    def test_byte_format_matches_what_each_caller_wrote_before(self):
        """These manifests stage into pakchunk1, so their bytes are part of the chunk
        hash. The shared writer must not normalize the callers' formats."""
        with tempfile.TemporaryDirectory() as tmp:
            # static/GFX form: indent, platform text defaults.
            static_path = os.path.join(tmp, "static.json")
            manifest_io.write_json_atomic(static_path, {"a": 1}, indent=1)
            with open(static_path, "rb") as fh:
                static_bytes = fh.read()
            expected_static = os.path.join(tmp, "expected_static.json")
            with open(expected_static, "w") as fh:
                json.dump({"a": 1}, fh, indent=1)
            with open(expected_static, "rb") as fh:
                self.assertEqual(static_bytes, fh.read())

            # skeletal compact form: indent=None -> separators, utf-8, LF, trailing \n.
            skel_path = os.path.join(tmp, "skel.json")
            manifest_io.write_json_atomic(skel_path, {"a": 1}, indent=None,
                                          encoding="utf-8", newline="\n",
                                          trailing_newline=True)
            with open(skel_path, "rb") as fh:
                self.assertEqual(fh.read(), b'{"a":1}\n')

    def test_optional_strict_sorted_json_preserves_previous_file_on_nan(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "strict.json")
            manifest_io.write_json_atomic(
                path, {"b": 2, "a": 1}, indent=2, encoding="ascii", newline="\n",
                trailing_newline=True, sort_keys=True, allow_nan=False)
            with open(path, "rb") as fh:
                expected = b'{\n  "a": 1,\n  "b": 2\n}\n'
                self.assertEqual(fh.read(), expected)
            with self.assertRaises(ValueError):
                manifest_io.write_json_atomic(
                    path, {"value": float("nan")}, indent=2, allow_nan=False)
            with open(path, "rb") as fh:
                self.assertEqual(fh.read(), expected)


class StaleTempSweepTests(unittest.TestCase):
    """A hard kill (taskkill /f) bypasses every Python cleanup path, so a temp file can
    survive next to a manifest. ue/Config/DefaultGame.ini stages the whole manifests
    directory into pakchunk1, so a survivor would ship to players and change the chunk
    hash -- which is why this is swept rather than tolerated.

    Sweeping is by OWNERSHIP, not age: the temp name carries the writing pid, so a
    live worker's in-flight file is never taken and a dead one's is always taken,
    however recently it was written."""

    def temp_named_for(self, directory, pid, tag="a1"):
        path = os.path.join(directory, f"map.json.{pid}.{tag}{manifest_io._TEMP_SUFFIX}")
        with open(path, "w", encoding="utf-8") as fh:
            fh.write("partial")
        return path

    def dead_pid(self):
        """A pid that is almost certainly not running: spawn one and reap it."""
        proc = subprocess.Popen([sys.executable, "-c", "pass"])
        proc.wait()
        return proc.pid

    def test_removes_a_temp_whose_writer_is_gone(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self.temp_named_for(tmp, self.dead_pid())
            self.assertEqual(manifest_io.sweep_stale_temps(tmp), 1)
            self.assertFalse(os.path.exists(path))

    def test_removes_it_however_recently_it_was_written(self):
        """The age gate this replaced defeated cleanup exactly when it was needed:
        killed at T, recovered at T+5min, temp too young to sweep, cook packages it."""
        with tempfile.TemporaryDirectory() as tmp:
            path = self.temp_named_for(tmp, self.dead_pid())
            self.assertAlmostEqual(os.path.getmtime(path), time.time(), delta=5)
            self.assertEqual(manifest_io.sweep_stale_temps(tmp), 1)

    def test_leaves_a_live_workers_in_flight_temp_alone(self):
        """Sharded static workers share a manifests directory; taking a live worker's
        temp would break its rename."""
        with tempfile.TemporaryDirectory() as tmp:
            worker = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(30)"])
            try:
                path = self.temp_named_for(tmp, worker.pid)
                self.assertEqual(manifest_io.sweep_stale_temps(tmp), 0)
                self.assertTrue(os.path.exists(path))
            finally:
                worker.kill()
                worker.wait()

    def test_leaves_this_processs_own_in_flight_temp_alone(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self.temp_named_for(tmp, os.getpid())
            self.assertEqual(manifest_io.sweep_stale_temps(tmp), 0)
            self.assertTrue(os.path.exists(path))

    def test_removes_a_temp_with_no_recoverable_owner(self):
        """Written by an older build whose names carried no pid: nobody claims it."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, f"map.json.deadbeef{manifest_io._TEMP_SUFFIX}")
            with open(path, "w", encoding="utf-8") as fh:
                fh.write("partial")
            self.assertEqual(manifest_io.sweep_stale_temps(tmp), 1)

    def test_never_touches_real_manifests(self):
        with tempfile.TemporaryDirectory() as tmp:
            keep = os.path.join(tmp, "setup_meshes.json")
            with open(keep, "w", encoding="utf-8") as fh:
                fh.write("{}")
            self.assertEqual(manifest_io.sweep_stale_temps(tmp), 0)
            self.assertTrue(os.path.exists(keep))

    def test_a_write_names_its_temp_after_this_process(self):
        with tempfile.TemporaryDirectory() as tmp:
            seen = []
            real_replace = manifest_io.os.replace

            def capture(src, dst):
                seen.append(os.path.basename(src))
                return real_replace(src, dst)

            with mock.patch.object(manifest_io.os, "replace", side_effect=capture):
                manifest_io.write_json_atomic(os.path.join(tmp, "m.json"), {"a": 1}, indent=1)
            self.assertEqual(manifest_io._temp_owner_pid(seen[0]), os.getpid())

    def test_a_write_sweeps_its_directory_once(self):
        with tempfile.TemporaryDirectory() as tmp:
            stale = self.temp_named_for(tmp, self.dead_pid(), tag="old")
            manifest_io._swept_directories.discard(tmp)
            manifest_io.write_json_atomic(os.path.join(tmp, "map.json"), {"a": 1}, indent=1)
            self.assertFalse(os.path.exists(stale))
            self.assertEqual(sorted(os.listdir(tmp)), ["map.json"])


class OwnerLivenessTests(unittest.TestCase):
    """Both platform branches, forced regardless of the host.

    These exist because the first version implemented liveness on Windows only and
    returned True everywhere else, which silently turned the sweep into a no-op on
    Linux. Local runs are Windows and never took that branch; CI is Linux and
    caught it only because three unrelated tests expected a file to be removed.
    A platform-conditional branch needs a test that forces the branch."""

    def test_a_live_process_is_reported_alive(self):
        self.assertTrue(manifest_io._owner_is_alive(os.getpid()))

    def test_a_dead_process_is_reported_dead(self):
        proc = subprocess.Popen([sys.executable, "-c", "pass"])
        proc.wait()
        self.assertFalse(manifest_io._owner_is_alive(proc.pid))

    def test_nonsense_pids_are_not_alive(self):
        self.assertFalse(manifest_io._owner_is_alive(0))
        self.assertFalse(manifest_io._owner_is_alive(-1))
        self.assertFalse(manifest_io._owner_is_alive(None))

    def test_the_posix_branch_uses_signal_zero(self):
        with mock.patch.object(manifest_io.os, "name", "posix"):
            with mock.patch.object(manifest_io.os, "kill") as kill:
                kill.side_effect = ProcessLookupError
                self.assertFalse(manifest_io._owner_is_alive(1234))

                kill.side_effect = None
                self.assertTrue(manifest_io._owner_is_alive(1234))
                kill.assert_called_with(1234, 0)

                # Exists but owned by another user: still alive.
                kill.side_effect = PermissionError
                self.assertTrue(manifest_io._owner_is_alive(1234))

    @unittest.skipUnless(os.name == "nt", "Windows probe")
    def test_an_inaccessible_process_counts_as_alive(self):
        """The direction that matters. OpenProcess returning NULL also means ACCESS
        DENIED -- a process that exists and is merely protected from us. An earlier
        version read every NULL as dead, which would delete a LIVE worker's
        in-flight temp. Only ERROR_INVALID_PARAMETER ("no such pid") is death."""
        with mock.patch.object(manifest_io.ctypes, "WinDLL") as windll:
            windll.return_value.OpenProcess.return_value = None
            with mock.patch.object(manifest_io.ctypes, "get_last_error",
                                   return_value=5):        # ERROR_ACCESS_DENIED
                self.assertTrue(manifest_io._owner_is_alive(4242))
            with mock.patch.object(manifest_io.ctypes, "get_last_error",
                                   return_value=87):       # ERROR_INVALID_PARAMETER
                self.assertFalse(manifest_io._owner_is_alive(4242))

    @unittest.skipUnless(os.name == "nt", "Windows probe")
    def test_an_unanswered_wait_counts_as_alive(self):
        """WAIT_FAILED is not WAIT_TIMEOUT, and an earlier version returned
        `wait == WAIT_TIMEOUT`, so a failed wait read as dead. Only an explicitly
        signaled handle means terminated."""
        with mock.patch.object(manifest_io.ctypes, "WinDLL") as windll:
            kernel32 = windll.return_value
            kernel32.OpenProcess.return_value = 1234
            for result, expected in ((0x00000000, False),    # WAIT_OBJECT_0: exited
                                     (0x00000102, True),     # WAIT_TIMEOUT: running
                                     (0xFFFFFFFF, True)):    # WAIT_FAILED: unknown
                kernel32.WaitForSingleObject.return_value = result
                self.assertIs(manifest_io._owner_is_alive(4242), expected)

    def test_the_posix_branch_actually_sweeps(self):
        """The regression in one line: on the platform CI runs, the sweep must
        remove a dead owner's temp rather than quietly doing nothing."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, f"m.json.4242.aa{manifest_io._TEMP_SUFFIX}")
            with open(path, "w", encoding="utf-8") as fh:
                fh.write("partial")
            with mock.patch.object(manifest_io.os, "name", "posix"), \
                    mock.patch.object(manifest_io.os, "kill",
                                      side_effect=ProcessLookupError):
                self.assertEqual(manifest_io.sweep_stale_temps(tmp), 1)
            self.assertFalse(os.path.exists(path))


class ListTempFilesTests(unittest.TestCase):
    def test_a_missing_directory_is_empty(self):
        self.assertEqual(manifest_io.list_temp_files("no-such-directory-here"), [])

    def test_an_unreadable_directory_raises_rather_than_reporting_clean(self):
        """The pre-cook gate uses this to PROVE the staged directory is clean.
        Swallowing an enumeration error would let that proof pass unlooked."""
        with mock.patch.object(manifest_io.os, "listdir",
                               side_effect=PermissionError("denied")):
            with self.assertRaises(PermissionError):
                manifest_io.list_temp_files("anywhere")

    def test_sees_only_our_temps(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("setup_meshes.json", "notes.txt",
                         f"a.json.1.b{manifest_io._TEMP_SUFFIX}"):
                with open(os.path.join(tmp, name), "w", encoding="utf-8") as fh:
                    fh.write("x")
            self.assertEqual([os.path.basename(p) for p in manifest_io.list_temp_files(tmp)],
                             [f"a.json.1.b{manifest_io._TEMP_SUFFIX}"])


class CopyManifestTests(unittest.TestCase):
    """copy_manifest is a generic copier; its schema knowledge stays with its callers.

    It has call sites across seven schemas -- placements (objects/cells), setup lights
    (setups), weather profiles, surface response, coverage, surface slots. An earlier
    version hard-coded the placement objects/cells check, which made a CLEAN import
    raise on setup_lights.json: the regression class that breaks working installs."""

    def _copy(self, source_document, **kwargs):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        src, content = pathlib.Path(temp.name, "src"), pathlib.Path(temp.name, "Content")
        src.mkdir()
        name = "manifest.json"
        (src / name).write_text(json.dumps(source_document), encoding="ascii")
        unreal = mock.Mock()
        unreal.Paths.project_content_dir.return_value = str(content)
        with mock.patch.dict(sys.modules, {"unreal": unreal, "manifest_io": manifest_io}):
            module = load_module("import_assets_manifests")
            module.copy_manifest(str(src), name, "test", **kwargs)
        output = content / "AcAssets" / "manifests" / name
        return json.loads(output.read_text(encoding="ascii"))

    def test_schema_less_copy_accepts_any_object_root(self):
        lights = {"generator": "datpipe", "setups": {"0x02000001": []}}
        self.assertEqual(self._copy(lights), lights)

    def test_caller_supplied_section_is_enforced(self):
        placements = {"objects": {"0xA9B4FFFF": [{}, {}]}}
        self.assertEqual(self._copy(placements, section="objects"), placements)
        for bad in ({"cells": {}}, {"objects": []}):
            with self.subTest(document=bad):
                with self.assertRaises(manifest_io.ManifestReadError):
                    self._copy(bad, section="objects")


class StateLoaderTests(unittest.TestCase):
    """Existing unreadable manifests must fail instead of re-importing a whole family.
    Both importers' loaders run with Unreal stubbed and the real manifest_io."""

    def _malformed(self, directory, name="state.json"):
        path = pathlib.Path(directory) / name
        path.write_text("{not json", encoding="ascii")
        return path

    def test_import_assets_load_map_raises_on_an_unreadable_map(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = pathlib.Path(temp) / "AcAssets" / "manifests"
            directory.mkdir(parents=True)
            path = self._malformed(directory)
            unreal = mock.Mock()
            unreal.Paths.project_content_dir.return_value = temp
            with mock.patch.dict(sys.modules, {"unreal": unreal, "manifest_io": manifest_io}):
                load_map = load_module("import_assets_manifests").load_map
            with self.assertRaises(manifest_io.ManifestReadError):
                load_map(path.name)
            path.unlink()
            self.assertEqual(load_map(path.name), (str(path), {}))


    def test_import_gfx_load_json_raises_on_an_unreadable_manifest(self):
        import types
        fake_unreal = types.ModuleType("unreal")
        fake_unreal.EditorAssetLibrary = object()
        with mock.patch.dict(sys.modules, {"unreal": fake_unreal}), \
                mock.patch.dict(os.environ, {"AC_IMPORT_GFX_LIBRARY": "1"}):
            sys.modules.pop("import_gfx", None)
            sys.path.insert(0, str(TOOLS))
            try:
                import import_gfx
            finally:
                sys.path.pop(0)
                sys.modules.pop("import_gfx", None)
        with tempfile.TemporaryDirectory() as temp:
            path = self._malformed(temp)
            # import_gfx binds the sys.path `manifest_io`, a different module object from
            # this file's importlib copy, so match the exception by name.
            with self.assertRaises(RuntimeError) as raised:
                import_gfx.load_json(str(path), {})
            self.assertEqual(type(raised.exception).__name__, "ManifestReadError")
            self.assertEqual(import_gfx.load_json(str(pathlib.Path(temp) / "absent.json"), {}), {})



class ReadJsonManifestTests(unittest.TestCase):
    def test_absent_manifest_returns_the_default(self):
        """An ordinary first run. Must stay quiet -- this is not an error."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "missing.json")
            self.assertEqual(manifest_io.read_json_manifest(path, default={}), {})

    def test_unreadable_manifest_raises_instead_of_degrading_to_empty(self):
        """The regression: {} here silently re-imports the entire family."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            with open(path, "w", encoding="utf-8") as fh:
                fh.write('{"truncated": ')
            with self.assertRaises(manifest_io.ManifestReadError):
                manifest_io.read_json_manifest(path, default={})

    def test_the_error_names_the_file_and_the_remedy(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "setup_meshes.json")
            with open(path, "w", encoding="utf-8") as fh:
                fh.write("not json at all")
            with self.assertRaises(manifest_io.ManifestReadError) as caught:
                manifest_io.read_json_manifest(path, default={},
                                               description="setup_meshes.json")
            message = str(caught.exception)
            self.assertIn("setup_meshes.json", message)
            self.assertIn("Delete the file", message)

    def test_wrong_toplevel_type_raises_when_a_type_is_expected(self):
        """A JSON list where the importers index a dict would fail far from the cause."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            with open(path, "w", encoding="utf-8") as fh:
                json.dump([1, 2, 3], fh)
            with self.assertRaises(manifest_io.ManifestReadError):
                manifest_io.read_json_manifest(path, default={}, expect=dict)
            # ... and is accepted when no type is demanded.
            self.assertEqual(manifest_io.read_json_manifest(path, default={}), [1, 2, 3])

    def test_the_remedy_is_caller_specific(self):
        """Deleting a regenerated manifest is a fix; deleting a datpipe export is not --
        the next run would treat it as absent and continue with missing data."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "palidx.json")
            with open(path, "w", encoding="utf-8") as fh:
                fh.write("{ broken")
            with self.assertRaises(manifest_io.ManifestReadError) as caught:
                manifest_io.read_json_manifest(
                    path, default={}, remedy=manifest_io.SOURCE_EXPORT_REMEDY)
            message = str(caught.exception)
            self.assertIn("Re-run the export", message)
            self.assertIn("Do NOT simply delete it", message)

            with self.assertRaises(manifest_io.ManifestReadError) as caught:
                manifest_io.read_json_manifest(path, default={})
            self.assertIn("Delete the file", str(caught.exception))

    def test_a_nested_section_of_the_wrong_shape_raises(self):
        """expect=dict validates only the ROOT. {"gfx": []} parses, passes that check,
        and then degrades to an empty mapping downstream -- a silent full re-import or
        an import proceeding with missing metadata."""
        document = {"gfx": []}
        with self.assertRaises(manifest_io.ManifestReadError) as caught:
            manifest_io.read_json_section(document, "gfx", "gfx_meshes.json")
        self.assertIn("'gfx' section that is a list", str(caught.exception))

    def test_a_missing_file_with_no_section_is_a_first_run(self):
        """Nothing on disk: quietly empty. This is the ordinary first run."""
        self.assertEqual(
            manifest_io.read_json_section({}, "assets", "no-such-file.json"), {})

    def test_an_existing_file_missing_a_required_section_raises(self):
        """The distinction the first version collapsed. A file that EXISTS but has no
        'assets' is not an empty first run -- something produced a document without
        the data it is defined to carry, and reading it as empty means a silent full
        re-import."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "assets.json")
            with open(path, "w", encoding="utf-8") as fh:
                json.dump({"generator": "fixture", "count": 0}, fh)
            with self.assertRaises(manifest_io.ManifestReadError) as caught:
                manifest_io.read_json_section({"generator": "x"}, "assets", path)
            self.assertIn("no 'assets' section", str(caught.exception))
            self.assertIn("not an empty first run", str(caught.exception))

    def test_a_genuinely_optional_section_may_be_absent(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "thing.json")
            with open(path, "w", encoding="utf-8") as fh:
                json.dump({}, fh)
            self.assertEqual(
                manifest_io.read_json_section({}, "extras", path, required=False), {})

    def test_a_present_section_is_returned(self):
        self.assertEqual(
            manifest_io.read_json_section({"assets": {"a": 1}}, "assets", "m.json"),
            {"a": 1})

    def test_round_trips_what_the_writer_produced(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "map.json")
            payload = {"0x02000001": "/Game/AcAssets/setup_0x02000001/x.x"}
            manifest_io.write_json_atomic(path, payload, indent=1)
            self.assertEqual(manifest_io.read_json_manifest(path, default={},
                                                            expect=dict), payload)


if __name__ == "__main__":
    unittest.main()
