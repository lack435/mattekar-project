"""ADR 0047 P0 content processor modes (tools/rendition/cookless_content_pack_v1.py):
--in-place processes a version folder's own game\\ without copying it and never changes a file
the release installed; --cache moves the generated export state to a folder shared by versions;
the export fingerprint is the same whichever folder a version lives in."""

import contextlib
import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.rendition import classic_runtime_policy_v1 as classic_runtime_policy
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import cookless_install_v1
from tools.rendition import dat_source_v1 as dat_source
from tools.rendition import activation_v1 as activation
from tools.rendition import authority_v1 as authority
from tools.rendition import artifact_v1 as artifact
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import representation_plan_v1 as representation


def _cache_globals():
    """Restore the module's cache paths after a test rebinds them."""
    return mock.patch.multiple(pack, CACHE_ROOT=pack.CACHE_ROOT, CONTENT_ACASSETS=pack.CONTENT_ACASSETS,
                               EXPORT_SOURCE_DIR=pack.EXPORT_SOURCE_DIR,
                               EXPORT_CACHE_PATH=pack.EXPORT_CACHE_PATH)


def _deny_this_account(path: Path, rights: str) -> None:
    account = f"{os.environ['USERDOMAIN']}\\{os.environ['USERNAME']}"
    subprocess.run(["icacls", str(path), "/deny", f"{account}:({rights})"], check=True, capture_output=True)


class InPlaceTests(unittest.TestCase):
    SOURCE_KEY = "2072-982-994-" + "1" * 64

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name).resolve()
        self.game = self.root / "versions" / "2026.09.26.1" / "game"
        self.base = self.game / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
        self.base.mkdir(parents=True)
        self.write_base()
        self.cache = self.root / "cache"
        self.source_cache = None

    def write_base(self, *tiers):
        def slot(name):
            data = name.encode("ascii")
            return artifact.ArtifactEntry(name, len(data), hashlib.sha256(data).digest())

        (self.base / base_manifest.CATALOG_NAME).write_bytes(b"test catalog")
        (self.base / authority.SIDECAR_NAME).write_bytes(b"test authority")
        base_manifest.BasePackManifest.create(
            content_contract_revision=9, content_contract_min=9, content_contract_max=9,
            base_pack_id="test-base", base_content_id=b"b" * 32,
            envelope=slot(base_manifest.ENVELOPE_NAME), catalog_slot=slot(base_manifest.CATALOG_NAME),
            containers=tuple(slot(name) for name in pack.production.BASE_CONTAINER_FILES),
            loose=tuple(slot(name) for name in (authority.SIDECAR_NAME, *tiers)),
        ).publish(self.base / base_manifest.MANIFEST_NAME)

    def tearDown(self):
        self.tmp.cleanup()

    def run_main(self, prepare_effect=None, tiers_match=True, missing_dats=0, answer=None, cached_source=True,
                 source_effect=None, extra=()):
        output = io.StringIO()
        if cached_source:
            self.source_cache = dat_source.prepare_cache(self.cache, self.SOURCE_KEY, adopt_legacy=False)
            pack._write_export_cache(self.source_cache / dat_source.EXPORT_CACHE_NAME,
                                     {"exported": {"fingerprint": "fixture", "outputs": []}})
        with contextlib.ExitStack() as stack:
            stack.enter_context(_cache_globals())
            stack.enter_context(mock.patch.object(pack, "base_game_source", return_value=self.game))
            stack.enter_context(mock.patch.object(pack, "validate", return_value=True))
            if missing_dats is not None:
                stack.enter_context(mock.patch.object(pack, "_check_player_dats", return_value=missing_dats))
            source = {"key": self.SOURCE_KEY, "dat": str(self.root / "dat"), "overlay": None,
                      "dat_files": {}, "overlay_files": {}}
            stack.enter_context(mock.patch.object(pack, "_prepare_dat_source", return_value=source,
                                                  side_effect=source_effect))
            stack.enter_context(mock.patch.object(pack, "_dat_source_stamps", return_value={
                "dat_files": {}, "overlay_files": {},
            }))
            if answer is not None:
                stack.enter_context(mock.patch.dict(os.environ, {pack.DAT_PROMPT_ENV: "1"}))
                stack.enter_context(mock.patch.object(sys, "stdin", io.StringIO(answer + "\n")))
            copier = stack.enter_context(mock.patch.object(pack, "install_base_game"))
            stack.enter_context(mock.patch.object(pack, "_installed_tier_matches_bundle",
                                                  return_value=tiers_match))
            stack.enter_context(mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES", ()))
            stack.enter_context(mock.patch.object(pack, "stage_envcell_slot_map",
                                                  return_value=self.root / "envcell.json"))
            stack.enter_context(mock.patch.object(pack.manifests, "stage_particle_playback_manifests",
                                                  return_value=()))
            stack.enter_context(mock.patch.object(pack.classic_runtime_policy, "scope_runtime_base"))
            stack.enter_context(mock.patch.object(pack.cookless_install_v1, "prepare_content_root",
                                                  side_effect=AssertionError("in place never publishes")))
            prepare = stack.enter_context(mock.patch.object(
                pack.cookless_install_v1, "activate_in_place", return_value="content-id",
                side_effect=prepare_effect))
            with contextlib.redirect_stdout(output):
                code = pack.main(["--dat", str(self.root / "dat"), "--in-place",
                                  "--cache", str(self.cache), "--skip-export", "--source-slot", *extra])
        return code, output.getvalue(), prepare, copier

    def test_processes_the_release_where_it_stands_with_a_shared_cache(self):
        code, output, prepare, copier = self.run_main()
        self.assertEqual(code, 0, output)
        copier.assert_not_called()  # nothing is copied in place
        for marker in ("phase=1/3 step=validate status=ok", "phase=2/3 step=base status=ok",
                       "phase=3/3 step=place status=ok"):
            self.assertIn(marker, output)
        # No Base is published: the release's Base is activated as installed; the scoped Base it
        # is checked against lives in the slot's own cache folder so parallel slots never race.
        prepare.assert_called_once_with(pack.REPO, self.game / "Mattekar" / "Content",
                                        self.source_cache / "scoped-base",
                                        cache_root=self.source_cache,
                                        source_record={"key": self.SOURCE_KEY, "dat": str(self.root / "dat"),
                                                       "overlay": None, "dat_files": {}, "overlay_files": {}},
                                        make_default=True)

    def test_the_cache_from_before_the_slots_goes_once_a_source_is_prepared(self):
        # #10448: it kept 1.4 GB that nothing read, beside names the slots link.
        def old_cache():
            for name in ("AcAssets/payload", "export-source/textures", "local-work", "scoped-base"):
                (self.cache / name).mkdir(parents=True, exist_ok=True)
                (self.cache / name / "old.bin").write_bytes(b"old")
            for name in ("export-cache-v1.json", "input-hash-cache-v1.json"):
                (self.cache / name).write_bytes(b"{}")

        def left():
            return {path.name for path in self.cache.iterdir()} - {
                dat_source.SOURCE_CACHE_DIRECTORY, dat_source.SLOT_LOCKS_DIRECTORY}

        old_cache()
        for name in ("retail-map-source-v1.json", "player.txt"):  # still used, or not Setup's
            (self.cache / name).write_bytes(b"kept")
        shared = self.cache / "AcAssets" / "corpus.bin"
        shared.write_bytes(b"corpus")
        slot = dat_source.prepare_cache(self.cache, self.SOURCE_KEY, adopt_legacy=False)
        (slot / "AcAssets").mkdir()
        os.link(shared, slot / "AcAssets" / "corpus.bin")
        activation._seal(shared)
        before = left()

        code, output, _prepare, _copier = self.run_main(prepare_effect=OSError("disk full"))
        self.assertEqual(code, 1, output)
        self.assertEqual(left(), before, "a source that failed proves nothing")

        with dat_source.slot_work_lock(self.cache, "2072-982-994-" + "2" * 64):
            code, output, _prepare, _copier = self.run_main()
        self.assertEqual(code, 0, output)
        self.assertEqual(left(), before, "another source is being prepared")

        with tempfile.TemporaryDirectory() as temporary, mock.patch.object(tempfile, "tempdir", temporary):
            name = dat_source._cache_slot_name("2072-982-994-" + "3" * 64)
            fallback = Path(temporary) / f"{dat_source._FALLBACK_LOCK_PREFIX}{name}.lock"
            with dat_source._file_lock(fallback, timeout=0):
                self.run_main()
            self.assertEqual(left(), before, "another source is being prepared under the fallback lock")

        with mock.patch.object(dat_source, "remove_tree", side_effect=PermissionError("in use")):
            code, output, _prepare, _copier = self.run_main()
        self.assertEqual(code, 0, output)
        self.assertIn("AcAssets", left())
        self.assertNotIn("export-cache-v1.json", left(), "no slot may adopt a part of it")

        code, output, _prepare, _copier = self.run_main()
        self.assertEqual(code, 0, output)
        self.assertEqual(left(), {"retail-map-source-v1.json", "player.txt"})
        self.assertEqual((slot / "AcAssets" / "corpus.bin").read_bytes(), b"corpus")
        self.assertNotIn("old export cache", self.run_main()[1])

    def test_fails_if_a_release_file_changed_anyway(self):
        def rewrite_base(*_args, **_kwargs):
            (self.base / "rendition_manifest.json").write_text('{"changed": 1}\n', encoding="ascii")
            return "content-id"

        code, output, _prepare, _copier = self.run_main(prepare_effect=rewrite_base)
        self.assertEqual(code, 1)
        self.assertIn("changed the release's Base files", output)
        self.assertIn("step=place status=fail", output)

    @unittest.skipUnless(os.name == "nt", "Windows sharing")
    def test_a_running_game_stops_it_before_any_work_and_names_the_lock(self):
        # #9473: Setup reads the marker, waits for a closing game and runs this again.
        slot = self.game / "Mattekar/Content/Mattekar/Rendition/Local" / self.SOURCE_KEY
        slot.mkdir(parents=True)
        lock = slot / activation.LOCK_NAME
        lock.write_bytes(b"\0")
        with lock.open("r+b"):  # Python shares read and write, as a game does
            code, output, prepare, _copier = self.run_main()
        self.assertNotEqual(code, 0)
        prefix = "[ACPACK] install_in_use "
        named = [line.removeprefix(prefix) for line in output.splitlines() if line.startswith(prefix)]
        self.assertEqual(len(named), 1, output)
        self.assertTrue(os.path.samefile(named[0], lock))
        self.assertNotIn("step=base status=start", output)
        prepare.assert_not_called()

        code, output, _prepare, _copier = self.run_main()
        self.assertEqual(code, 0, output)

        def game_started_meanwhile(*_args, **_kwargs):
            raise activation.InstallLockHeld("in use", lock)

        code, output, _prepare, _copier = self.run_main(prepare_effect=game_started_meanwhile)
        self.assertEqual(code, 1)
        self.assertIn(f"[ACPACK] install_in_use {lock}", output.splitlines())

    @unittest.skipUnless(os.name == "nt", "Windows sharing")
    def test_beside_a_running_game_a_folder_with_the_same_files_joins_its_finished_slot(self):
        local = self.game / "Mattekar/Content/Mattekar/Rendition/Local"
        (local / self.SOURCE_KEY).mkdir(parents=True)
        lock = local / self.SOURCE_KEY / activation.LOCK_NAME
        lock.write_bytes(b"\0")
        with lock.open("r+b"):
            code, output, _prepare, _copier = self.run_main(extra=["--reuse-held-slot"])
            self.assertNotEqual(code, 0, "a slot no index names may be unfinished")
            self.assertIn("[ACPACK] install_in_use", output)
            dat_source.register_slot(local, {"key": self.SOURCE_KEY, "dat": str(self.root / "first"), "overlay": None,
                                             "dat_files": {}, "overlay_files": {}}, make_default=True)
            code, output, prepare, _copier = self.run_main(extra=["--reuse-held-slot"])
        self.assertEqual(code, 0, output)
        prepare.assert_not_called()
        slots = json.loads((local / dat_source.LOCAL_SOURCES_NAME).read_bytes())["slots"]
        self.assertEqual({(slot["dat"], slot["key"]) for slot in slots},
                         {(str(self.root / name), self.SOURCE_KEY) for name in ("first", "dat")})

    def test_skip_export_requires_a_prepared_source_cache(self):
        code, output, prepare, _copier = self.run_main(cached_source=False)
        self.assertEqual(code, 2, output)
        self.assertIn("run without --skip-export to prepare it", output)
        self.assertFalse((self.cache / dat_source.SOURCE_CACHE_DIRECTORY).exists())
        prepare.assert_not_called()

    def test_dats_that_cannot_be_read_in_time_are_named_to_the_wizard(self):
        code, output, prepare, _copier = self.run_main(source_effect=pack.validation.DatReadTimeout())
        self.assertEqual(code, 2, output)
        self.assertIn(f"[ACPACK] dat_error {pack.validation.DatReadTimeout()}", output.splitlines())
        prepare.assert_not_called()

    def test_a_landblock_check_that_failed_runs_again_and_only_a_passed_one_is_remembered(self):
        # #10315: a failed check was stored as "nothing missing", so no later run looked again.
        dat = self.root / "dat"
        dat.mkdir()
        for name in pack.REQUIRED_DATS:
            (dat / name).write_bytes(b"dat")
        runs = self.root / "runs"
        script = self.root / "check.py"
        census = json.dumps({"missing": 0, "expected": 9, "examples": []})
        if os.name == "nt":
            datpipe = self.root / "datpipe.cmd"
            datpipe.write_text(f'@"{sys.executable}" "{script}"\n', encoding="utf-8")
        else:
            datpipe = self.root / "datpipe"
            datpipe.write_text(f"#!{sys.executable}\nimport runpy\nrunpy.run_path({str(script)!r})\n", encoding="utf-8")
            datpipe.chmod(0o755)

        def checks_after(body):
            script.write_text(f"open({str(runs)!r}, 'a').write('x')\n{body}\n", encoding="utf-8")
            code, output, _prepare, _copier = self.run_main(missing_dats=None)
            self.assertEqual(code, 0, output)
            return runs.stat().st_size

        with mock.patch.object(pack, "DATPIPE_PUBLISHED", datpipe), \
                mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="same datpipe"):
            self.assertEqual(checks_after("raise SystemExit('the drive went away')"), 1)
            self.assertEqual(checks_after(f"print({census!r})"), 2)
            self.assertEqual(checks_after(f"print({census!r})"), 2)

            # What the versions that stored a failed check left behind does not count as a pass.
            [observation] = (self.cache / dat_source.DAT_OBSERVATIONS_DIRECTORY).iterdir()
            stored = json.loads(observation.read_text(encoding="ascii"))
            stored.pop("check_dats_passed", None)
            stored.update(check_dats_datpipe="same datpipe", check_dats_missing=0)
            observation.write_text(json.dumps(stored), encoding="ascii")
            self.assertEqual(checks_after(f"print({census!r})"), 3)
            self.assertEqual(checks_after(f"print({census!r})"), 3)

    def test_incomplete_dats_pause_in_validation_for_the_wizard(self):
        code, output, prepare, _copier = self.run_main(missing_dats=12, answer="cancel")
        self.assertEqual(code, 2)
        self.assertIn("[ACPACK] dat_warning 12", output)
        self.assertIn("step=validate status=fail", output)
        self.assertNotIn("step=base status=start", output)
        prepare.assert_not_called()

        code, output, prepare, _copier = self.run_main(missing_dats=12, answer="continue")
        self.assertEqual(code, 0, output)
        self.assertLess(output.index("[ACPACK] dat_warning 12"), output.index("step=validate status=ok"))
        prepare.assert_called_once()

    @unittest.skipUnless(os.name == "nt", "Windows ACLs")
    def test_a_cached_scoped_base_this_account_cannot_write_is_replaced(self):
        stale = self.cache / "scoped-base" / base_manifest.CATALOG_NAME
        stale.parent.mkdir(parents=True)
        stale.write_bytes(b"left by an elevated run")
        _deny_this_account(stale, "W")
        with self.assertRaises(PermissionError):
            stale.write_bytes(b"x")
        with (mock.patch.object(pack, "authored_base_root", return_value=self.base),
              contextlib.redirect_stdout(io.StringIO()) as output):
            scoped = pack._scope_runtime_base(self.game, self.cache)
        self.assertEqual(scoped, self.cache / "scoped-base")
        self.assertIn("cannot be written", output.getvalue())
        self.assertEqual(stale.read_bytes(), b"test catalog")

    def test_refuses_a_release_whose_tiers_do_not_match_its_base(self):
        self.write_base(pack._SHIPPED_TIERS[0][0].SIDECAR_NAME)
        code, output, prepare, _copier = self.run_main(tiers_match=False)
        self.assertEqual(code, 2)
        self.assertIn("does not match its Base", output)
        prepare.assert_not_called()


class ActivateInPlaceTests(unittest.TestCase):
    NAMES = (base_manifest.CATALOG_NAME, authority.SIDECAR_NAME, representation.SIDECAR_NAME)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name).resolve()
        self.content = root / "game" / "Mattekar" / "Content"
        self.base = self.content / "Mattekar" / "Rendition" / "Base"
        self.scoped = root / "cache" / "scoped-base"
        for folder in (self.base, self.scoped):
            folder.mkdir(parents=True)
            for name in self.NAMES:
                (folder / name).write_bytes(name.encode("ascii"))

    def tearDown(self):
        self.tmp.cleanup()

    def test_activates_the_installed_base_without_publishing(self):
        with mock.patch.object(cookless_install_v1.production, "validated_base_content_id",
                               return_value="base-id") as validated,                 mock.patch.object(cookless_install_v1.production, "publish_base_identity",
                                  side_effect=AssertionError("never publishes")),                 mock.patch.object(cookless_install_v1, "_prepare_local_set",
                                  return_value="content") as local:
            self.assertEqual(cookless_install_v1.activate_in_place(
                Path("repo"), self.content, self.scoped, cache_root=Path("cache")), "content")
        validated.assert_called_once_with(self.base)
        local.assert_called_once_with(Path("repo"), self.content, "base-id", cache_root=Path("cache"))

    def test_a_base_that_is_not_the_scoped_one_fails_before_anything_changes(self):
        (self.scoped / representation.SIDECAR_NAME).write_bytes(b"another policy")
        before = {path.name: path.read_bytes() for path in self.base.iterdir()}
        with mock.patch.object(cookless_install_v1, "_prepare_local_set") as local,                 self.assertRaisesRegex(cookless_install_v1.production.ProductionPackError,
                                       "not the scoped runtime Base"):
            cookless_install_v1.activate_in_place(Path("repo"), self.content, self.scoped)
        local.assert_not_called()
        self.assertEqual({path.name: path.read_bytes() for path in self.base.iterdir()}, before)


class CacheAndFingerprintTests(unittest.TestCase):
    def test_refresh_slot_stamps_verifies_the_prepared_content(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            dat = root / "Asheron's Call"
            dat.mkdir()
            paths = [dat / name for name in pack.REQUIRED_DATS]
            for path in paths:
                path.write_bytes(b"retail")
            key = "2072-982-994-" + pack._hash_paths(paths, root=dat)
            recorded = dat_source.file_stamps(paths)
            dat_source.register_slot(root, {"dat": str(dat), "key": key, "overlay": None,
                                           "dat_files": recorded, "overlay_files": {}}, make_default=True)
            index = root / dat_source.LOCAL_SOURCES_NAME
            before = paths[0].stat()
            os.utime(paths[0], ns=(before.st_atime_ns, before.st_mtime_ns + 10_000_000_000))
            current = dat_source.file_stamps(paths)
            self.assertNotEqual(current, recorded)
            self.assertTrue(dat_source.refresh_slot_stamps(root, dat, pack.REQUIRED_DATS))
            refreshed = json.loads(index.read_bytes())
            self.assertEqual(refreshed["default"], key)
            self.assertEqual(refreshed["slots"][0]["dat_files"], current)
            with mock.patch.object(dat_source, "_hash_paths", side_effect=AssertionError("DAT was rehashed")):
                self.assertTrue(dat_source.refresh_slot_stamps(root, dat, pack.REQUIRED_DATS))

            paths[0].write_bytes(b"custom")
            self.assertFalse(dat_source.refresh_slot_stamps(root, dat, pack.REQUIRED_DATS))
            self.assertEqual(json.loads(index.read_bytes()), refreshed)

    def test_half_written_exports_of_an_ended_run_are_removed(self):
        with tempfile.TemporaryDirectory() as temporary:
            exports = Path(temporary) / "AcAssets"
            dat_source.sweep_interrupted_exports(Path(temporary))
            exports.mkdir()
            for name in ("textures.accontent", ".textures.accontent.0f3a.tmp", "terrain.bin.812.0f3a.tmp"):
                (exports / name).write_bytes(b"x")
            dat_source.sweep_interrupted_exports(Path(temporary))
            self.assertEqual(["textures.accontent"], [path.name for path in exports.iterdir()])

    def test_superseded_slots_are_removed_and_used_or_open_ones_stay(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            local, cache = root / "Local", root / "cache"
            keys = {name: "2072-982-994-" + digit * 64
                    for name, digit in (("retail", "1"), ("old", "2"), ("new", "3"), ("open", "4"),
                                        ("next", "5"), ("working", "6"))}
            caches = {}
            for name, key in keys.items():
                caches[name] = dat_source.prepare_cache(cache, key, adopt_legacy=False)
                if name not in ("next", "working"):
                    (local / key / "Sets").mkdir(parents=True)
                    (local / key / "Sets" / "corpus.bin").write_bytes(b"corpus")
            (local / "not-a-slot").mkdir()
            for name, overlay in (("retail", None), ("old", "server"), ("new", "server")):
                dat_source.register_slot(local, {"dat": "retail", "key": keys[name], "overlay": overlay,
                                                 "dat_files": {}, "overlay_files": {}}, make_default=False)
            # Another version of the install, prepared for its next start, shares the caches.
            next_local = root / "versions/2026.1.1.1/game/Mattekar/Content/Mattekar/Rendition/Local"
            next_local.mkdir(parents=True)
            dat_source.register_slot(next_local, {"dat": "retail", "key": keys["next"], "overlay": "server",
                                                  "dat_files": {}, "overlay_files": {}}, make_default=False)
            with (dat_source.exclusive_install_lock(local / keys["open"]),
                  dat_source.slot_work_lock(cache, keys["working"])):
                dat_source.remove_superseded_slots(local, cache)
            self.assertEqual({path.name for path in local.iterdir() if path.is_dir()},
                             {keys["retail"], keys["new"], keys["open"], "not-a-slot"})
            self.assertEqual({name for name, path in caches.items() if path.is_dir()}, {"retail", "new", "next", "working"})
            self.assertTrue((local / keys["new"] / "Sets" / "corpus.bin").is_file())

    def test_initial_slot_reuses_legacy_outputs_without_sharing_with_second_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp).resolve()
            source = cache / "AcAssets" / "corpus.bin"
            source.parent.mkdir()
            source.write_bytes(b"retail")
            pack._write_export_cache(cache / dat_source.EXPORT_CACHE_NAME, {
                "export": {"fingerprint": "retail-key", "outputs": pack._output_stats((source,))},
            })

            retail_key = "2072-982-994-" + "1" * 64
            retail = dat_source.prepare_cache(cache, retail_key, adopt_legacy=True)
            custom = dat_source.prepare_cache(cache, "2072-982-994-" + "2" * 64, adopt_legacy=True)
            self.assertEqual(len(retail.name), 32)
            self.assertEqual((retail / dat_source.SOURCE_CACHE_KEY_FILE).read_bytes(),
                             f"{retail_key}\n".encode("ascii"))
            self.assertEqual(dat_source.prepare_cache(cache, retail_key, adopt_legacy=True), retail)
            adopted = retail / "AcAssets" / "corpus.bin"
            entry = pack._load_export_cache(retail / dat_source.EXPORT_CACHE_NAME)["export"]
            self.assertEqual(entry["outputs"], pack._output_stats((adopted,)))
            self.assertEqual(entry["fingerprint"], "retail-key")
            self.assertEqual(adopted.read_bytes(), b"retail")
            self.assertFalse((custom / "AcAssets" / "corpus.bin").exists())

            replacement = adopted.with_suffix(".new")
            replacement.write_bytes(b"updated retail")
            replacement.replace(adopted)
            self.assertEqual(source.read_bytes(), b"retail")

    def test_compact_cache_refuses_a_second_source_with_the_same_folder_name(self):
        first, second = ("2072-982-994-" + digit * 64 for digit in ("1", "2"))
        with (tempfile.TemporaryDirectory() as tmp,
              mock.patch.object(dat_source, "_cache_slot_name", return_value="c" * 32)):
            cache = Path(tmp)
            slot = dat_source.prepare_cache(cache, first, adopt_legacy=False)
            with self.assertRaisesRegex(ValueError, "belongs to a different source"):
                dat_source.prepare_cache(cache, second, adopt_legacy=False)
            self.assertEqual(dat_source.prepare_cache(cache, first, adopt_legacy=False), slot)

    def test_a_slot_key_denied_to_lstat_is_rebuilt(self):
        # #8985: lstat of slot-key.txt raised WinError 5 and the whole update was refused.
        key = "2072-982-994-" + "1" * 64
        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp)
            slot = dat_source.prepare_cache(cache, key, adopt_legacy=False)
            (slot / dat_source.EXPORT_CACHE_NAME).write_bytes(b"stale")
            marker = slot / dat_source.SOURCE_CACHE_KEY_FILE
            real_lstat = os.lstat

            def denied(path, *args, **kwargs):
                if Path(path) == marker:
                    raise PermissionError(13, "Access is denied", str(path))
                return real_lstat(path, *args, **kwargs)

            with (mock.patch.object(dat_source.os, "lstat", side_effect=denied),
                  contextlib.redirect_stdout(io.StringIO()) as output):
                self.assertEqual(dat_source.prepare_cache(cache, key, adopt_legacy=False), slot)
            self.assertIn("cannot be read", output.getvalue())
            self.assertEqual(marker.read_bytes(), f"{key}\n".encode("ascii"))
            self.assertFalse((slot / dat_source.EXPORT_CACHE_NAME).exists())
            self.assertEqual([path.name for path in slot.parent.iterdir()], [slot.name])

    @unittest.skipUnless(os.name == "nt", "Windows ACLs and open-file rename rules")
    def test_a_denied_slot_held_open_falls_back_to_an_alternate_slot(self):
        key = "2072-982-994-" + "1" * 64
        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp)
            slot = dat_source.prepare_cache(cache, key, adopt_legacy=False)
            marker = slot / dat_source.SOURCE_CACHE_KEY_FILE
            # This account is denied reading the key, as after an elevated or other-account run;
            # an open file keeps the slot from being moved.
            _deny_this_account(marker, "R")
            with self.assertRaises(PermissionError):
                marker.read_bytes()
            with (open(slot / "held.bin", "wb"), contextlib.redirect_stdout(io.StringIO())):
                alternate = dat_source.prepare_cache(cache, key, adopt_legacy=False)
                self.assertNotEqual(alternate, slot)
                self.assertEqual(len(alternate.name), dat_source.SOURCE_CACHE_NAME_LENGTH)
                self.assertTrue(slot.is_dir())
                self.assertEqual(dat_source.prepare_cache(cache, key, adopt_legacy=False), alternate)
            # Released, the denied slot is moved aside and rebuilt where it was.
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(dat_source.prepare_cache(cache, key, adopt_legacy=False), slot)
            self.assertEqual(marker.read_bytes(), f"{key}\n".encode("ascii"))

    @unittest.skipUnless(os.name == "nt", "Windows ACLs")
    def test_a_readable_slot_with_a_folder_this_account_cannot_write_is_rebuilt(self):
        # #9055: slot-key.txt read fine, but an elevated run left AcAssets unwritable, so Setup failed
        # later in the export. The slot is now rebuilt up front.
        key = "2072-982-994-" + "1" * 64
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            cache = Path(tmp)
            slot = dat_source.prepare_cache(cache, key, adopt_legacy=False)
            (slot / "AcAssets").mkdir()
            _deny_this_account(slot / "AcAssets", "WD,AD")
            try:
                with contextlib.redirect_stdout(io.StringIO()) as output:
                    rebuilt = dat_source.prepare_cache(cache, key, adopt_legacy=False)
                self.assertIn("cannot be read", output.getvalue())
                dat_source.require_writable_directory(rebuilt)
                self.assertFalse((rebuilt / "AcAssets").exists())
            finally:
                subprocess.run(["icacls", str(cache), "/reset", "/T"], capture_output=True)

    def test_a_slots_folder_this_account_cannot_inspect_is_rebuilt(self):
        # #9055 review: an access error while checking dat-sources itself is a cache miss, not a
        # failed Setup; a redirect there stays a rejection.
        key = "2072-982-994-" + "1" * 64
        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp)
            dat_source.prepare_cache(cache, key, adopt_legacy=False)
            slots = cache / dat_source.SOURCE_CACHE_DIRECTORY
            real = dat_source._reject_redirect

            def denied_once(path):
                if Path(path) == slots and not denied_once.raised:
                    denied_once.raised = True
                    raise PermissionError(13, "Access is denied", str(path))
                return real(path)

            denied_once.raised = False
            with mock.patch.object(dat_source, "_reject_redirect", denied_once), \
                    contextlib.redirect_stdout(io.StringIO()) as output:
                rebuilt = dat_source.prepare_cache(cache, key, adopt_legacy=False)
            self.assertIn("cannot be used", output.getvalue())
            self.assertEqual(rebuilt.parent, slots)

            def redirected(path):
                if Path(path) == slots:
                    raise ValueError("redirected")
                return real(path)

            with mock.patch.object(dat_source, "_reject_redirect", redirected):
                with self.assertRaises(ValueError):
                    dat_source.prepare_cache(cache, key, adopt_legacy=False)

    def test_a_slots_folder_that_cannot_be_moved_aside_gives_way_to_an_alternate(self):
        # #9055 review: an unusable dat-sources a held file keeps in place is still a cache miss.
        key = "2072-982-994-" + "1" * 64
        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp)
            primary = cache / dat_source.SOURCE_CACHE_DIRECTORY
            primary.mkdir()
            real_probe = dat_source.require_writable_directory

            def probe(directory):
                if Path(directory) == primary:
                    raise PermissionError(13, "Access is denied", str(directory))
                real_probe(directory)

            with mock.patch.object(dat_source, "require_writable_directory", probe), \
                    mock.patch.object(dat_source, "set_aside", return_value=False), \
                    contextlib.redirect_stdout(io.StringIO()):
                slot = dat_source.prepare_cache(cache, key, adopt_legacy=False)
            self.assertEqual(slot.parent.name, "dat-src-1")

    @unittest.skipUnless(os.name == "nt", "Windows ACLs")
    def test_a_local_work_file_this_account_cannot_write_gets_a_fresh_work_folder(self):
        # #9055: local-work files are rewritten in place, so one left read-only to this account failed Setup.
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            cache = Path(tmp)
            work = cache / "local-work"
            work.mkdir()
            stale = work / "rendition_catalog.bin"
            stale.write_bytes(b"stale")
            _deny_this_account(stale, "WD,AD,WEA,WA")
            try:
                with contextlib.redirect_stdout(io.StringIO()) as output:
                    usable = cookless_install_v1._usable_work_directory(work, cache)
                self.assertIn("using a fresh work folder", output.getvalue())
                (usable / "rendition_catalog.bin").write_bytes(b"new")
            finally:
                subprocess.run(["icacls", str(cache), "/reset", "/T"], capture_output=True)

    def test_a_different_python_misses_steps_that_run_on_it(self):
        with tempfile.TemporaryDirectory() as tmp:
            producer = Path(tmp) / "producer.py"
            producer.write_bytes(b"print(1)")

            def fingerprint(uses_datpipe: bool, version: str) -> str:
                step = pack.ExportStep(label="s", command=("x",), outputs=(), inputs=(),
                                       producer_inputs=(producer,), uses_datpipe=uses_datpipe)
                with mock.patch.object(sys, "version", version):
                    return pack._step_fingerprint(step, "dat", "datpipe")

            self.assertNotEqual(fingerprint(False, "3.12.10"), fingerprint(False, "3.13.0"))
            self.assertEqual(fingerprint(True, "3.12.10"), fingerprint(True, "3.13.0"))

    def test_cache_moves_the_generated_export_state(self):
        with tempfile.TemporaryDirectory() as tmp, _cache_globals():
            cache = Path(tmp).resolve()
            pack.configure_cache(cache)
            self.assertEqual(pack.CONTENT_ACASSETS, cache / "AcAssets")
            self.assertEqual(pack.EXPORT_SOURCE_DIR, cache / "export-source")
            self.assertEqual(pack.EXPORT_CACHE_PATH, cache / "export-cache-v1.json")

    def test_local_assembly_reads_and_works_in_the_cache(self):
        seen = {}

        class Stop(Exception):
            pass

        def catalog(path, loose_root):
            seen["catalog"] = path
            seen["catalog_loose"] = loose_root
            raise Stop

        def loose(path):
            seen["loose"] = path

        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp)
            with mock.patch.object(cookless_install_v1, "build_combined_catalog", side_effect=catalog), \
                    mock.patch.object(cookless_install_v1.production, "require_runtime_loose_files",
                                      side_effect=loose), self.assertRaises(Stop):
                cookless_install_v1._prepare_local_set(Path(tmp) / "repo", Path(tmp) / "content", "b",
                                                       cache_root=cache)
        self.assertEqual(seen["catalog"], cache / "local-work" / "rendition_catalog.bin")
        self.assertEqual(seen["loose"], cache / "AcAssets")
        # The catalog is built from the same checked loose set.
        self.assertEqual(seen["catalog_loose"], cache / "AcAssets")

    def test_the_export_fingerprint_does_not_depend_on_where_a_version_lives(self):
        def portable_steps(root: Path):
            with _cache_globals(), mock.patch.object(pack, "REPO", root / "versions" / "v"), \
                    mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "versions" / "v" / "datpipe" / "datpipe.exe"), \
                    mock.patch.object(sys, "executable", str(root / "versions" / "v" / "python" / "python.exe")):
                pack.configure_cache(root / "cache")
                steps = pack.cookless_export_steps(root / "dats", pack.CONTENT_ACASSETS,
                                                   pack.EXPORT_SOURCE_DIR)
                return [pack._portable_command(step.command) for step in steps]

        with tempfile.TemporaryDirectory() as first, tempfile.TemporaryDirectory() as second:
            a, b = portable_steps(Path(first)), portable_steps(Path(second))
        self.assertEqual(a, b)
        flat = " ".join(" ".join(command) for command in a)
        self.assertIn("{loose}", flat)
        self.assertIn("{dat}", flat)
        self.assertNotIn(first, flat)


class ScopedBaseTests(unittest.TestCase):
    def test_scoped_runtime_base_is_the_authored_metadata_with_the_classic_policy(self):
        with tempfile.TemporaryDirectory() as tmp:
            authored, scoped = Path(tmp) / "authored", Path(tmp) / "scoped"
            authored.mkdir()
            (authored / base_manifest.CATALOG_NAME).write_bytes(b"catalog")
            (authored / authority.SIDECAR_NAME).write_bytes(b"authority")
            (authored / representation.SIDECAR_NAME).write_bytes(b"authored policy")
            classic_runtime_policy.scope_runtime_base(authored, scoped)
            self.assertEqual((scoped / base_manifest.CATALOG_NAME).read_bytes(), b"catalog")
            self.assertEqual((scoped / authority.SIDECAR_NAME).read_bytes(), b"authority")
            self.assertEqual((scoped / representation.SIDECAR_NAME).read_bytes(),
                             classic_runtime_policy.canonical_bytes())
            (authored / authority.SIDECAR_NAME).unlink()
            with self.assertRaises(FileNotFoundError):
                classic_runtime_policy.scope_runtime_base(authored, Path(tmp) / "other")


if __name__ == "__main__":
    unittest.main()
