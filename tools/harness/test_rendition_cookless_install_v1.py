"""Cookless installer: assemble_local_candidate yields a
zero-container Local candidate that round-trips through the install-record parser.

Self-contained: it fabricates a minimal loose root from the RUNTIME_LOOSE_FILES contract
so it runs without the generated ue/Content/AcAssets corpora.
"""

import contextlib
import hashlib
import io
import os
import struct
import tempfile
import threading
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from tools.biome import provider_catalog_v1 as restored_environment
from tools.rendition import cookless_install_v1
from tools.rendition import authority_v1 as authority
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import install_record_v1 as install_record
from tools.rendition import production_pack_v1 as production
from tools.rendition.combined_install_v1 import build_combined_catalog
from tools.harness.restored_texture_fixtures import write_restored_manifests



def _counts(result):
    return result.copied, result.kept

class CooklessInstallV1Tests(unittest.TestCase):
    def test_validation_names_a_cell_dat_with_no_readable_directory(self):
        from tools.rendition import cookless_content_pack_v1 as pack

        with tempfile.TemporaryDirectory() as tmp:
            dat = Path(tmp)
            for name in pack.REQUIRED_DATS:
                (dat / name).touch()
            paks = dat / "Mattekar" / "Content" / "Paks"
            paks.mkdir(parents=True)
            for name in production.BASE_CONTAINER_FILES:
                (paks / name).touch()

            # A sparse cell DAT with one landblock and a root spanning two disk blocks.
            cell = dat / "client_cell_1.dat"
            data = bytearray(0x1000)
            struct.pack_into("<III", data, 0x140, 0x5442, 0x400, len(data))
            struct.pack_into("<I", data, 0x160, 0x400)
            struct.pack_into("<I", data, 0x400, 0x800)
            struct.pack_into("<IIIII", data, 0x404 + 62 * 4, 1, 0, 0xB8F0FFFF, 0xC00, 252)
            struct.pack_into("<I", data, 0xC04, 0xB8F0FFFF)
            cell.write_bytes(data)
            self.assertTrue(pack.validate(dat, dat))

            for label, offset in (("bad root offset", 0x160), ("bad chain offset", 0x400)):
                with self.subTest(label=label):
                    damaged = bytearray(data)
                    struct.pack_into("<I", damaged, offset, len(data) - 1)
                    cell.write_bytes(damaged)
                    output = io.StringIO()
                    with contextlib.redirect_stdout(output):
                        self.assertFalse(pack.validate(dat, dat))
                    self.assertIn("client_cell_1.dat has a missing or damaged world DAT", output.getvalue())

    def test_export_worker_limit_requires_cpu_and_memory_headroom(self):
        from tools.rendition import cookless_content_pack_v1 as pack

        for cpus, available_gib, expected in ((32, 40, 8), (32, 31, 4), (32, 0, 4), (16, 40, 4), (6, 40, 2)):
            with self.subTest(cpus=cpus, available_gib=available_gib), \
                    mock.patch.object(pack.os, "cpu_count", return_value=cpus), \
                    mock.patch.object(pack.commit_charge, "available_worker_memory", return_value=available_gib << 30):
                self.assertEqual(expected, pack._default_export_workers())

    def test_prepare_local_set_uses_fresh_candidate_generation_for_idempotent_activation(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            content_root = repo / "ue" / "Content"
            catalog_path = repo / "catalog.bin"
            catalog_path.write_bytes(b"catalog")
            active = SimpleNamespace(commit_generation=7, content_id="same")
            candidate = SimpleNamespace(
                install=SimpleNamespace(value={"local_content_id": "same"}),
                sources={},
            )
            with mock.patch.object(
                    cookless_install_v1, "build_combined_catalog", return_value=catalog_path), \
                    mock.patch.object(production, "require_runtime_loose_files"), \
                    mock.patch.object(production, "validated_base_content_id",
                                      return_value="00" * 32), \
                    mock.patch.object(
                        cookless_install_v1.activation, "recover",
                        return_value=SimpleNamespace(
                            outcome=cookless_install_v1.activation.RecoveryOutcome.ACTIVE_VALID,
                            active=active, diagnostic="")), \
                    mock.patch.object(
                        production, "assemble_local_candidate",
                        return_value=candidate) as assemble, \
                    mock.patch.object(
                        cookless_install_v1.activation, "activate",
                        return_value=SimpleNamespace(active=active)):
                self.assertEqual(
                    cookless_install_v1._prepare_local_set(
                        repo, content_root, "00" * 32),
                    "same")
            self.assertEqual(assemble.call_count, 1)
            self.assertEqual(assemble.call_args.kwargs["commit_generation"], 8)

    def test_only_a_player_cache_is_hardlinked_into_the_local_set(self):
        # The developer tree keeps copying: exporters are also run by hand into ue/Content/AcAssets.
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            catalog_path = repo / "catalog.bin"
            catalog_path.write_bytes(b"catalog")
            candidate = SimpleNamespace(install=SimpleNamespace(value={}), sources={})
            for cache_root, linked in ((None, False), (repo / "cache", True)):
                with self.subTest(cache_root=cache_root), \
                        mock.patch.object(cookless_install_v1, "build_combined_catalog",
                                          return_value=catalog_path), \
                        mock.patch.object(production, "require_runtime_loose_files"), \
                        mock.patch.object(production, "validated_base_content_id",
                                          return_value="00" * 32), \
                        mock.patch.object(
                            cookless_install_v1.activation, "recover",
                            return_value=SimpleNamespace(
                                outcome=cookless_install_v1.activation.RecoveryOutcome.NO_LOCAL_CONTENT,
                                active=None, diagnostic="")), \
                        mock.patch.object(production, "assemble_local_candidate",
                                          return_value=candidate), \
                        mock.patch.object(
                            cookless_install_v1.activation, "activate",
                            return_value=SimpleNamespace(
                                active=SimpleNamespace(content_id="id"))) as activate:
                    cookless_install_v1._prepare_local_set(
                        repo, repo / "content", "00" * 32, cache_root=cache_root)
                self.assertIs(activate.call_args.kwargs["hardlink_loose"], linked)

    def test_player_reuses_local_candidate_and_rehashes_staged_files(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            cache = repo / "cache"
            loose_root = self._loose_root(cache)
            base = hashlib.sha256(b"base").hexdigest()
            other_base = hashlib.sha256(b"different Base").hexdigest()

            def install(version, identity=base):
                with mock.patch.object(production, "validated_base_content_id", return_value=identity):
                    return cookless_install_v1._prepare_local_set(repo, repo / version, identity, cache_root=cache)

            with mock.patch.object(cookless_install_v1, "_python_closure_fingerprint",
                                   return_value="fixture recipe"), \
                    mock.patch.object(cookless_install_v1, "build_combined_catalog",
                                      wraps=build_combined_catalog) as build, \
                    mock.patch.object(cookless_install_v1.activation, "activate",
                                      wraps=cookless_install_v1.activation.activate) as activate:
                first = install("version1")
                self.assertEqual(install("version2"), first)
                self.assertEqual(build.call_count, 1)
                self.assertEqual(activate.call_count, 2)

                # An altered file with the same size and mtime may pass the
                # lookup hint, but it cannot pass the staged SHA-256 check.
                path = loose_root / "runtime-item-icons.accontent"
                original_stat = path.stat()
                altered = path.with_suffix(".new")
                altered.write_bytes(b"y" + path.read_bytes()[1:])
                os.utime(altered, ns=(original_stat.st_atime_ns, original_stat.st_mtime_ns))
                os.replace(altered, path)
                self.assertEqual(path.stat().st_mtime_ns, original_stat.st_mtime_ns)
                repaired = install("version3")
                self.assertNotEqual(repaired, first)
                self.assertEqual(build.call_count, 2)
                self.assertEqual(activate.call_count, 4)

                # Local content is the same, but its record must name the new Base.
                self.assertEqual(install("version4", other_base), repaired)
                self.assertEqual(build.call_count, 3)

                (cache / "local-work" / "local-candidate-v1.json").write_bytes(b"{")
                self.assertEqual(install("version5", other_base), repaired)
                self.assertEqual(install("version6", other_base), repaired)
                self.assertEqual(build.call_count, 4)

    def test_ensure_ordinary_subdirectory_must_remain_inside_root(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            with self.assertRaisesRegex(
                    production.ProductionPackError, "escapes its trusted root"):
                cookless_install_v1._ensure_ordinary_subdirectory(
                    repo.parent / "outside-content", repo,
                    "contained content subdirectory")

    def test_ensure_ordinary_subdirectory_rejects_directory_links(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            target = repo / "redirect-target"
            target.mkdir()
            linked = repo / "linked-content"
            try:
                os.symlink(target, linked, target_is_directory=True)
            except OSError as exc:
                self.skipTest(f"directory symlinks unavailable: {exc}")
            with self.assertRaisesRegex(
                    production.ProductionPackError,
                    "not an ordinary contained directory"):
                cookless_install_v1._ensure_ordinary_subdirectory(
                    linked, repo, "contained content subdirectory")

    def test_stage_runtime_manifests_is_a_compatibility_noop(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            content_root = repo / "private" / "Content"
            cookless_install_v1.stage_runtime_manifests(repo, content_root)
            self.assertEqual(cookless_install_v1.STAGED_MANIFESTS, ())
            self.assertFalse((content_root / "AcAssets" / "manifests").exists())

    def test_editor_reconcile_uses_checked_in_base_without_a_cooked_pak(self):
        # The nightly reconcile must derive the Base identity from the CHECKED-IN sidecars
        # (validated_base_content_id reads no cooked container) and never require a Mattekar-Windows
        # pak, so a machine whose cooked Base drifted or was never cooked still reconciles cleanly to
        # the same editor content. This is the regression for the renamed-Base black-screen.
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            content_root = (repo / "ue" / "Content").resolve()
            base_root = content_root / "Mattekar" / "Rendition" / "Base"
            with mock.patch.object(
                    production, "validated_base_content_id",
                    return_value="checked-in-base") as base_id, mock.patch.object(
                    production, "publish_base_identity") as publish, mock.patch.object(
                    cookless_install_v1, "_prepare_local_set",
                    return_value="reconciled-local") as prepare:
                content_id = cookless_install_v1.reconcile_editor_local_set(repo)

            self.assertEqual(content_id, "reconciled-local")
            base_id.assert_called_once_with(base_root)
            publish.assert_not_called()  # no cook / no cooked-pak dependency
            prepare.assert_called_once_with(repo, content_root, "checked-in-base")
            self.assertFalse((content_root / "Paks").exists())

    def test_editor_reconcile_stages_maps_before_completeness_then_assembles(self):
        # Regression: do_export writes the envcell slot map + particle playback manifests to
        # CooklessExportSource, so the reconcile must STAGE + validate them into the loose root (with no
        # stale fallback) before the RUNTIME_LOOSE_FILES completeness check -- else a clean machine fails
        # and a stale one reuses old maps.
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with contextlib.ExitStack() as stack:
                stack.enter_context(mock.patch.object(pack, "REQUIRED_DATS", ()))
                stack.enter_context(mock.patch.object(
                    pack, "_editor_holds_project", return_value=False))
                stack.enter_context(mock.patch.object(pack, "do_export", return_value=True))
                tidy = stack.enter_context(mock.patch.object(pack, "tidy_loose_root"))
                stage_map = stack.enter_context(mock.patch.object(
                    pack, "stage_envcell_slot_map", return_value=root / "envcell.json"))
                stage_particles = stack.enter_context(mock.patch.object(
                    pack.manifests, "stage_particle_playback_manifests", return_value=()))
                stack.enter_context(mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES", ()))
                reconcile = stack.enter_context(mock.patch.object(
                    pack.cookless_install_v1, "reconcile_editor_local_set", return_value="cid"))
                with contextlib.redirect_stdout(io.StringIO()):
                    code = pack._editor_reconcile(str(root / "dat"))
            self.assertEqual(code, 0)
            self.assertEqual(tidy.call_args.args[0], pack.CONTENT_ACASSETS)
            stage_map.assert_called_once_with(pack.CONTENT_ACASSETS)
            stage_particles.assert_called_once_with(
                pack.EXPORT_SOURCE_DIR, pack.CONTENT_ACASSETS, allow_staged_fallback=False)
            reconcile.assert_called_once_with(pack.REPO)

    def test_editor_reconcile_skips_when_an_editor_is_open(self):
        # Regression: the reconcile republishes the Local set on disk; while a live editor holds it,
        # skip cleanly and do not even export -- never delete a set out from under a running editor.
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with contextlib.ExitStack() as stack:
                stack.enter_context(mock.patch.object(pack, "REQUIRED_DATS", ()))
                stack.enter_context(mock.patch.object(
                    pack, "_editor_holds_project", return_value=True))
                do_export = stack.enter_context(mock.patch.object(pack, "do_export"))
                reconcile = stack.enter_context(mock.patch.object(
                    pack.cookless_install_v1, "reconcile_editor_local_set"))
                with contextlib.redirect_stdout(io.StringIO()):
                    code = pack._editor_reconcile(str(root / "dat"))
            self.assertEqual(code, pack.EDITOR_RECONCILE_DEFERRED)
            do_export.assert_not_called()
            reconcile.assert_not_called()

    def test_reconcile_retires_unrecoverable_set_via_lock_held_reset(self):
        # Regression: dropping the blanket reset means a genuinely corrupt (REPAIR_REQUIRED) set would
        # make next_generation raise on every reconcile and never rebuild. Retirement is delegated to the
        # LOCK-HELD activation.reset_repair_required (not a raw unlocked rmtree); a set another process
        # holds raises ActivationError from reset and is swallowed, and the reconcile still assembles.
        from tools.rendition import activation_v1 as activation
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            content_root = (repo / "ue" / "Content").resolve()
            local_root = content_root / "Mattekar" / "Rendition" / "Local"

            def run(reset_side_effect=None):
                local_root.mkdir(parents=True, exist_ok=True)
                with mock.patch.object(
                        production, "validated_base_content_id", return_value="base"), \
                        mock.patch.object(
                            cookless_install_v1, "_prepare_local_set",
                            return_value="cid") as prepare, \
                        mock.patch.object(
                            cookless_install_v1.activation,
                            "reset_repair_required") as reset:
                    if reset_side_effect is not None:
                        reset.side_effect = reset_side_effect
                    cookless_install_v1.reconcile_editor_local_set(repo)
                prepare.assert_called_once_with(repo, content_root, "base")
                return reset

            run().assert_called_once_with(local_root)
            # A set another process holds -> ActivationError from reset -> swallowed, reconcile proceeds.
            run(reset_side_effect=activation.ActivationError("in use"))

    def test_player_install_copies_base_without_generated_local_state(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            game = root / "game"
            install = root / "install"
            (game / "Mattekar" / "Content" / "Paks").mkdir(parents=True)
            (game / "Mattekar.exe").write_bytes(b"launcher")
            for name in production.BASE_CONTAINER_FILES:
                (game / "Mattekar" / "Content" / "Paks" / name).write_bytes(name.encode())
            for name in production.LOCAL_CONTAINER_FILES:
                (game / "Mattekar" / "Content" / "Paks" / name).write_bytes(name.encode())
            stale_local = (game / "Mattekar" / "Content" / "Mattekar" /
                           "Rendition" / "Local" / "active.json")
            stale_local.parent.mkdir(parents=True)
            stale_local.write_bytes(b"stale")
            retained_local = (game / "Mattekar" / "Content" / "Mattekar" /
                              "Rendition" / "Local-pre-smoke" / "active.json")
            retained_local.parent.mkdir(parents=True)
            retained_local.write_bytes(b"retained-stale")
            lock = stale_local.parents[1] / "install.lock"
            lock.write_bytes(b"locked")
            generated = game / "Mattekar" / "Content" / "AcAssets" / "generated.bin"
            generated.parent.mkdir(parents=True)
            generated.write_bytes(b"generated")

            copied, kept = _counts(pack.install_base_game(game, install))
            self.assertGreater(copied, 0)
            self.assertEqual(kept, 0)
            self.assertTrue((install / "Mattekar.exe").is_file())
            for name in production.BASE_CONTAINER_FILES:
                self.assertTrue((install / "Mattekar" / "Content" / "Paks" / name).is_file())
            for name in production.LOCAL_CONTAINER_FILES:
                self.assertFalse((install / "Mattekar" / "Content" / "Paks" / name).exists())
            self.assertFalse((install / stale_local.relative_to(game)).exists())
            self.assertFalse((install / retained_local.relative_to(game)).exists())
            self.assertFalse((install / lock.relative_to(game)).exists())
            self.assertFalse((install / generated.relative_to(game)).exists())

            copied, kept = _counts(pack.install_base_game(game, install))
            self.assertEqual(copied, 0)
            self.assertGreater(kept, 0)

            installed_launcher = install / "Mattekar.exe"
            installed_launcher.write_bytes(b"tampered")  # same size, deliberately newer
            source_mtime = (game / "Mattekar.exe").stat().st_mtime_ns
            os.utime(installed_launcher, ns=(source_mtime + 1_000_000, source_mtime + 1_000_000))
            copied, _kept = _counts(pack.install_base_game(game, install))
            self.assertGreater(copied, 0)
            self.assertEqual(installed_launcher.read_bytes(), b"launcher")

            with self.assertRaises(ValueError):
                pack.install_base_game(game, game / "nested-install")

            # An ancestor is safe: destinations are rooted beside, not beneath,
            # the source walk and therefore cannot be rediscovered recursively.
            ancestor_copied, _ancestor_kept = _counts(pack.install_base_game(game, game.parent))
            self.assertGreater(ancestor_copied, 0)
            self.assertEqual((game.parent / "Mattekar.exe").read_bytes(), b"launcher")

    def test_published_datpipe_is_used_and_fingerprinted_without_dotnet_build(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            published = Path(tmp) / "datpipe.exe"
            published.write_bytes(b"published-datpipe")
            with mock.patch.object(pack, "DATPIPE_PUBLISHED", published):
                command = pack._datpipe(Path(tmp) / "dat", ["export-runtime-cursors"])
                self.assertEqual(command[0], str(published))
                self.assertEqual(command[1:3], ["--dat", str(Path(tmp) / "dat")])
                first = pack._datpipe_binary_fingerprint()
                payload = published.with_suffix(".dll")
                payload.write_bytes(b"payload-v1")
                second = pack._datpipe_binary_fingerprint()
                payload.write_bytes(b"payload-v2")
                third = pack._datpipe_binary_fingerprint()
                self.assertNotEqual(first, second)
                self.assertNotEqual(second, third)

    def test_export_cache_only_misses_when_the_last_server_contributes_patch_data(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            dat = work / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(name.encode())
            root = work / "dat-overlay"
            server = root / "play.example.com_9000"
            server.mkdir(parents=True)
            marker = root / "last-server"
            output = work / "corpus.accontent"
            cache = work / "export-cache.json"
            datpipe = work / "datpipe.exe"
            datpipe.write_bytes(b"published")
            header = struct.pack("<4sI", b"MKDO", 1)

            def write_output(label, command, timings):
                output.write_bytes(b"fixture corpus")
                return True

            def run_export():
                command = pack._datpipe(dat, ["export-runtime-cursors"])
                step = pack.ExportStep("test corpus", tuple(command), (output,))
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, pack._dat_content_fingerprint(dat), "datpipe-v1", []))

            with mock.patch.object(pack, "DAT_OVERLAY", None), \
                    mock.patch.object(pack, "DATPIPE_PUBLISHED", datpipe), \
                    mock.patch.object(pack, "_run", side_effect=write_output) as exporter:
                run_export()
                self.assertEqual(exporter.call_count, 1)

                marker.write_text("../elsewhere\n", encoding="ascii")
                pack.configure_dat_overlay(root)
                run_export()
                self.assertIsNone(pack.DAT_OVERLAY)
                marker.write_text(server.name + "\n", encoding="ascii")
                for name in ("client_cell_1", "client_local_English", "client_portal"):
                    (server / (name + ".ovl")).write_bytes(header)
                pack.configure_dat_overlay(root)
                run_export()
                self.assertEqual(exporter.call_count, 1)

                # Native login can append a real patch after the export bound its overlay.
                patch = server / "client_portal.ovl"
                record = struct.pack("<BIIBI", 1, 0x06000001, 2073, 0, 1)
                patch.write_bytes(header + record + b"a")
                run_export()
                self.assertEqual(exporter.call_count, 2)
                self.assertEqual(exporter.call_args.args[1][1:5], ["--dat", str(dat), "--dat-overlay", str(server)])

                (server / "client_highres.ovl").write_bytes(header)
                run_export()
                self.assertEqual(exporter.call_count, 2)
                patch.write_bytes(header + record + b"b")
                run_export()
                self.assertEqual(exporter.call_count, 3)

    def test_header_keyed_export_cache_migrates_once(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary)
            dat = work / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(name.encode())
            overlay = work / "retail"
            overlay.mkdir()
            header = struct.pack("<4sI", b"MKDO", 1)
            (overlay / "client_portal.ovl").write_bytes(header)
            output = work / "corpus.accontent"
            cache = work / "export-cache.json"
            command = ("fixture", "--dat", str(dat), "--dat-overlay", str(overlay))
            step = pack.ExportStep("test corpus", command, (output,))
            installed = pack._hash_paths((dat / name for name in pack.REQUIRED_DATS), root=dat)
            headers = pack._hash_paths(overlay.glob("*.ovl"), root=overlay)
            legacy = hashlib.sha256(f"{installed}:{headers}".encode()).hexdigest()

            def write_output(label, argv, timings):
                output.write_bytes(b"fixture corpus")
                return True

            with mock.patch.object(pack, "DAT_OVERLAY", overlay), \
                    mock.patch.object(pack, "_run", side_effect=write_output) as exporter:
                with mock.patch.object(pack, "_portable_command",
                                       return_value=["fixture", "--dat", "{dat}", "--dat-overlay", "{dat-overlay}"]):
                    self.assertTrue(pack._run_cached_export_steps([step], cache, legacy, "datpipe-v1", []))
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, pack._dat_content_fingerprint(dat), "datpipe-v1", []))
                self.assertEqual(exporter.call_count, 2)
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, pack._dat_content_fingerprint(dat), "datpipe-v1", []))
                self.assertEqual(exporter.call_count, 2)

    def test_player_install_prefers_bundle_game_then_developer_stage(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            staged = repo / "ue" / "Saved" / "StagedBuilds" / "Windows"
            staged.mkdir(parents=True)
            (staged / "Mattekar.exe").write_bytes(b"staged")
            self.assertEqual(pack.base_game_source(repo), staged)
            game = repo / "game"
            game.mkdir()
            (game / "Mattekar.exe").write_bytes(b"bundle")
            self.assertEqual(pack.base_game_source(repo), game)

    def test_player_main_marks_base_and_maps_copy_failures(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            out = root / "install"
            source = root / "source"
            argv = ["--dat", str(root / "dat"), "--out", str(out), "--skip-export"]

            def run(copy_result=pack.BaseGameInstall(1, 0), copy_error=None):
                output = io.StringIO()
                with contextlib.ExitStack() as stack:
                    stack.enter_context(mock.patch.object(pack, "base_game_source", return_value=source))
                    stack.enter_context(mock.patch.object(pack, "validate", return_value=True))
                    copier = stack.enter_context(mock.patch.object(pack, "install_base_game"))
                    if copy_error is None:
                        def copy_base(_source, destination):
                            return copy_result
                        copier.side_effect = copy_base
                    else:
                        copier.side_effect = copy_error
                    stack.enter_context(mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES", ()))
                    stack.enter_context(mock.patch.object(
                        pack, "stage_envcell_slot_map", return_value=root / "envcell.json"))
                    stack.enter_context(mock.patch.object(
                        pack.manifests, "stage_particle_playback_manifests", return_value=()))
                    stack.enter_context(mock.patch.object(pack.classic_runtime_policy, "write"))
                    stack.enter_context(mock.patch.object(
                        pack.cookless_install_v1, "stage_runtime_manifests"))
                    prepare = stack.enter_context(mock.patch.object(
                        pack.cookless_install_v1, "prepare_content_root", return_value="content-id"))
                    with contextlib.redirect_stdout(output):
                        code = pack.main(argv)
                run.prepare = prepare
                return code, output.getvalue()

            code, output = run()
            self.assertEqual(code, 0)
            self.assertIn("phase=1/3 step=validate status=ok", output)
            self.assertIn("phase=2/3 step=base status=ok", output)
            self.assertIn("phase=3/3 step=place status=ok", output)
            content = out.resolve() / "Mattekar" / "Content"
            self.assertEqual(run.prepare.call_args.kwargs["meshrep_cache_source"],
                             pack.meshrep_cache.staging_directory(content))

            # A tier the base phase found already installed is bound where it stands.
            code, output = run(copy_result=pack.BaseGameInstall(0, 5, (pack.meshrep_cache,)))
            self.assertEqual(code, 0)
            self.assertIn("MeshRepCache already current", output)
            kwargs = run.prepare.call_args.kwargs
            self.assertIsNone(kwargs["meshrep_cache_source"])
            self.assertEqual(kwargs["biome_coverage_source"],
                             pack.biome_coverage.staging_directory(content))

            code, output = run(copy_error=PermissionError("read only"))
            self.assertEqual(code, 1)
            self.assertIn("phase=2/3 step=base status=fail", output)

            code, output = run(copy_error=ValueError("overlap"))
            self.assertEqual(code, 2)
            self.assertIn("phase=2/3 step=base status=fail", output)

    def test_export_steps_declare_every_runtime_output(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            source = root / "source"
            steps = pack.cookless_export_steps(root / "dat", loose, source)
            self.assertEqual(len({step.label for step in steps}), len(steps))
            declared = {
                output.relative_to(loose).as_posix()
                for step in steps
                for output in step.outputs
                if output.is_relative_to(loose)
            }
            # Pre-world semantics are rebuilt after export; the particle pair is validated and
            # staged together from the raw-source directory before Local assembly.
            declared.update(("preworld_art.json", "setup_particles.json", "script_particles.json"))
            self.assertTrue(set(production.RUNTIME_LOOSE_FILES).issubset(declared))
            water = next(step for step in steps
                         if step.label == "build water reconstruction artifacts")
            setup_particles = next(step for step in steps
                                   if step.label == "setup particle source manifest")
            script_particles = next(step for step in steps
                                    if step.label == "script particle source manifest")
            preworld_source = next(step for step in steps
                                   if step.label == "pre-world art source manifest")
            objects_world = next(step for step in steps if step.label == "objects world")
            self.assertEqual([path.name for path in setup_particles.outputs],
                             ["setup_particles.json"])
            self.assertEqual([path.name for path in script_particles.outputs],
                             ["script_particles.json"])
            self.assertTrue(all(path.is_relative_to(source)
                                for path in setup_particles.outputs + script_particles.outputs))
            self.assertIn("export-particles", setup_particles.command)
            self.assertIn("export-scripts-all", script_particles.command)
            particle_programs = next(step for step in steps
                                     if step.label == "particle program catalog")
            self.assertEqual(particle_programs.outputs, (loose / "particle_programs_v1.json",))
            self.assertIn("export-particle-programs", particle_programs.command)
            self.assertTrue(particle_programs.uses_datpipe)
            self.assertIn("runtime envcell shapes + envcell bins", objects_world.after)
            self.assertIn("setup particle source manifest", script_particles.after)
            self.assertIn("script particle source manifest", preworld_source.after)
            biome = next(step for step in steps
                         if step.label == "build biome production artifacts")
            # One whole-world footprint artifact feeds the sparse bake. Compact coverage is
            # no longer baked at install: the whole-world tier ships in the Base (#1295).
            footprints = next(step for step in steps if step.label == "biome scenery footprints")
            self.assertIn("--all", footprints.command)
            self.assertEqual([path.name for path in footprints.outputs],
                             ["biome_scenery_footprints_v1.acbf"])
            self.assertIn(loose / "biome_scenery_footprints_v1.acbf", biome.inputs)
            for retired in ("compact biome regional footprints", "compact biome regional source",
                            "build compact biome coverage"):
                self.assertFalse(any(step.label == retired for step in steps), retired)
            self.assertNotIn("payload/environment/biome/biome_compact_coverage.acbc",
                             production.RUNTIME_LOOSE_FILES)
            self.assertIn(pack.REPO / "tests" / "water" / "p0", water.producer_inputs)
            self.assertIn(pack.REPO / "tests" / "biome" / "p0" / "contracts_v1",
                          biome.producer_inputs)
            # The Python producers' code is their import closure, which reaches the shared modules.
            from tools.rendition.cookless_export_cache_v1 import _python_import_closure
            for producer, module in ((water, "tools/rendition/catalog_v1.py"),
                                     (biome, "tools/water/contracts_v1.py")):
                self.assertIn((pack.REPO / module).resolve(),
                              _python_import_closure(producer.producer_script, root=pack.REPO))

    def test_python_producer_fingerprint_follows_what_changes_its_output(self):
        """#7427: a Python producer's step reruns for a code or data change it runs on, not for a
        comment or docstring edit, or an edit to a module beside it that it never imports."""
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            package = root / "tools" / "fake"
            package.mkdir(parents=True)
            (root / "tools" / "__init__.py").write_text("", encoding="ascii")
            (package / "__init__.py").write_text("", encoding="ascii")
            script = package / "produce.py"
            script.write_text("from tools.fake import shared\n\ndef main():\n"
                              "    from . import lazy\n    return shared.SCALE\n", encoding="ascii")
            shared = package / "shared.py"
            shared.write_text('"""Shared."""\nSCALE = 2  # the factor\n', encoding="ascii")
            (package / "lazy.py").write_text("OFFSET = 1\n", encoding="ascii")
            unrelated = package / "preview.py"
            unrelated.write_text("WIDTH = 640\n", encoding="ascii")
            table = package / "table.json"
            table.write_text("{}", encoding="ascii")
            output = root / "out.bin"
            cache = root / "cache.json"
            step = pack.ExportStep("python producer", ("python", str(script)), (output,),
                                   producer_script=script, producer_inputs=(package,),
                                   uses_datpipe=False)
            calls = []

            def run(label, command, timings):
                calls.append(label)
                output.write_bytes(b"out")
                return True

            def export():
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", []))
                return len(calls)

            with mock.patch.object(pack, "REPO", root), \
                    mock.patch.object(pack, "_run", side_effect=run):
                self.assertEqual(export(), 1)
                shared.write_text('"""Shared, reworded."""\n\n# moved\nSCALE = 2\n', encoding="ascii")
                unrelated.write_text("WIDTH = 1280\n", encoding="ascii")
                self.assertEqual(export(), 1, "comment, docstring or unimported-module edit")
                shared_stat = shared.stat()
                shared.write_bytes(shared.read_bytes().replace(b"SCALE = 2", b"SCALE = 3"))
                os.utime(shared, ns=(shared_stat.st_atime_ns, shared_stat.st_mtime_ns))
                self.assertEqual(export(), 2, "same-size imported code edit, even with preserved mtime")
                (package / "lazy.py").write_text("OFFSET = 2\n", encoding="ascii")
                self.assertEqual(export(), 3, "a module it imports lazily")
                table.write_text('{"a": 1}', encoding="ascii")
                self.assertEqual(export(), 4, "data beside it")

    def test_export_cache_hits_and_invalidates_inputs_or_missing_outputs(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "source.bin"
            producer = root / "producer.py"
            output = root / "corpus.accontent"
            cache = root / "cache.json"
            source.write_bytes(b"source-v1")
            producer.write_bytes(b"producer-v1")
            step = pack.ExportStep(
                label="test corpus",
                command=("fake-export",),
                outputs=(output,),
                inputs=(source,),
                producer_inputs=(producer,),
                uses_datpipe=False,
            )
            calls = []

            def run(label, command, timings):
                calls.append((label, command))
                output.write_bytes(b"corpus:" + source.read_bytes())
                timings.append((label, 0.01, 0))
                return True

            with mock.patch.object(pack, "_run", side_effect=run):
                timings = []
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", timings))
                self.assertEqual(len(calls), 1)

                # Identical inputs and intact output are a cache hit.
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", timings))
                self.assertEqual(len(calls), 1)
                self.assertEqual(timings[-1][0], "test corpus (cached)")

                # An explicit upstream input change invalidates the step.
                source.write_bytes(b"source-v2")
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", timings))
                self.assertEqual(len(calls), 2)

                # A transitive producer change also invalidates the step.
                producer.write_bytes(b"producer-v2")
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", timings))
                self.assertEqual(len(calls), 3)

                # A missing declared output is repaired even when the fingerprint still matches.
                output.unlink()
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", timings))
                self.assertEqual(len(calls), 4)

                # The force path runs and refreshes the cache despite a valid entry.
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", timings, use_cache=False))
                self.assertEqual(len(calls), 5)

    def test_export_cache_rejects_success_that_leaves_a_stale_output(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output = root / "corpus.accontent"
            cache = root / "cache.json"
            step = pack.ExportStep("test corpus", ("fake-export",), (output,))

            def write_output(label, command, timings):
                output.write_bytes(b"fresh corpus")
                return True

            with mock.patch.object(pack, "_run", side_effect=write_output):
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", []))

            # Clean-output execution removes the old artifact. A producer that reports success without
            # recreating it is rejected and cannot bless stale bytes under the current fingerprint.
            with mock.patch.object(pack, "_run", return_value=True):
                self.assertFalse(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", [], use_cache=False))
            self.assertFalse(output.exists())

            with mock.patch.object(pack, "_run", side_effect=write_output) as retry:
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", []))
                retry.assert_called_once()

    def export_linked_into_a_set(self, root: Path):
        """Export one corpus, then hard-link and seal it into a stand-in Local set, as a player
        install's activation does. The producer writes its output name in place ("wb"), as most
        datpipe writers do, so it only succeeds when the step has cleared that name."""
        from tools.rendition import activation_v1 as activation
        from tools.rendition import cookless_content_pack_v1 as pack
        output = root / "corpus.accontent"
        step = pack.ExportStep("test corpus", ("fake-export",), (output,))
        payload = [b"corpus v1"]

        def write_in_place(label, command, timings):
            with open(output, "wb") as stream:
                stream.write(payload[0])
            return True

        def export(producer=write_in_place, datpipe="datpipe-v1"):
            with mock.patch.object(pack, "_run", side_effect=producer) as run:
                succeeded = pack._run_cached_export_steps(
                    [step], root / "cache.json", "dat-v1", datpipe, [])
            return succeeded, run.call_count

        self.assertEqual(export(), (True, 1))
        held = root / "set-corpus.accontent"
        os.link(output, held)
        activation._seal(held)
        return output, held, payload, write_in_place, export

    def assert_sealed(self, path: Path):
        if os.name == "nt" or os.geteuid() != 0:
            for mode in ("r+b", "ab", "wb"):
                with self.assertRaises(PermissionError, msg=mode), open(path, mode):
                    pass

    def test_identical_reexport_keeps_the_file_a_linked_set_shares(self):
        # A datpipe change reruns every datpipe step; output identical to the file a Local set
        # links must leave the cache's name on that file, still sealed, so the sets keep sharing it.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output, held, _, _, export = self.export_linked_into_a_set(root)
            # A running game holds its own set's link open (Python's open does not share delete).
            with open(held, "rb"):
                self.assertEqual(export(datpipe="datpipe-v2"), (True, 1))
            self.assertTrue(os.path.samefile(output, held))
            self.assertEqual(os.stat(held).st_nlink, 2)
            self.assertEqual(held.read_bytes(), b"corpus v1")
            self.assert_sealed(output)
            self.assertEqual(sorted(path.name for path in root.iterdir()),
                             ["cache.json", "corpus.accontent", "set-corpus.accontent"])
            # The committed entry describes the kept file: the next run is a cache hit.
            self.assertEqual(export(datpipe="datpipe-v2"), (True, 0))

    def test_changed_reexport_gives_the_cache_a_new_file_and_the_set_keeps_its_bytes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output, held, payload, _, export = self.export_linked_into_a_set(root)
            payload[0] = b"corpus v2"
            self.assertEqual(export(datpipe="datpipe-v2"), (True, 1))
            self.assertEqual(output.read_bytes(), b"corpus v2")
            self.assertEqual(held.read_bytes(), b"corpus v1")
            self.assertFalse(os.path.samefile(output, held))
            self.assertEqual(os.stat(held).st_nlink, 1)
            self.assert_sealed(held)
            self.assertEqual(sorted(path.name for path in root.iterdir()),
                             ["cache.json", "corpus.accontent", "set-corpus.accontent"])

    def test_a_failed_or_interrupted_reexport_blesses_nothing_and_the_retry_still_shares(self):
        class Interrupted(BaseException):
            """The processor dying mid-step: no handler in the step runs."""

        for ending in ("failed", "interrupted"):
            with self.subTest(ending), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                output, held, _, write_in_place, export = self.export_linked_into_a_set(root)

                def partial(label, command, timings):
                    with open(output, "wb") as stream:
                        stream.write(b"corpus")
                    if ending == "interrupted":
                        raise Interrupted()
                    timings.append((label, 0.01, 7))
                    return False

                if ending == "interrupted":
                    with self.assertRaises(Interrupted):
                        export(partial, datpipe="datpipe-v2")
                else:
                    self.assertEqual(export(partial, datpipe="datpipe-v2"), (False, 1))
                self.assertEqual(output.read_bytes(), b"corpus")
                self.assertEqual(held.read_bytes(), b"corpus v1")
                # Nothing was committed, so the next run reruns the step; reproducing the set's
                # bytes, it puts the set's file back under the cache's name.
                self.assertEqual(export(datpipe="datpipe-v2"), (True, 1))
                self.assertTrue(os.path.samefile(output, held))
                self.assert_sealed(output)
                self.assertEqual(sorted(path.name for path in root.iterdir()),
                                 ["cache.json", "corpus.accontent", "set-corpus.accontent"])

    def test_a_refused_restore_leaves_the_step_uncached_so_the_next_run_restores(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output, held, _, _, export = self.export_linked_into_a_set(root)
            replace = os.replace

            def refuse_restore(source, destination):
                if Path(destination) == output:
                    raise PermissionError("held by a scanner")
                replace(source, destination)

            # The step still succeeds: its output name holds this run's (identical) bytes.
            with mock.patch.object(pack.os, "replace", side_effect=refuse_restore):
                self.assertEqual(export(datpipe="datpipe-v2"), (True, 1))
            self.assertEqual(output.read_bytes(), b"corpus v1")
            self.assertFalse(os.path.samefile(output, held))
            # It was not cached, so the next run reruns it and puts the set's file back.
            self.assertEqual(export(datpipe="datpipe-v2"), (True, 1))
            self.assertTrue(os.path.samefile(output, held))
            self.assertEqual(sorted(path.name for path in root.iterdir()),
                             ["cache.json", "corpus.accontent", "set-corpus.accontent"])
            self.assertEqual(export(datpipe="datpipe-v2"), (True, 0))

    def test_a_step_still_reads_its_previous_output_while_it_waits_aside(self):
        # The water step feeds its previous report back to its producer.
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            report = root / "report.json"
            step = pack.ExportStep("water", ("fake-water",), (report,), previous_output=report,
                                   previous_output_args=("--previous", "{previous_output}"))
            seen = []

            def run(label, command, timings):
                if "--previous" in command:
                    seen.append(Path(command[command.index("--previous") + 1]).read_bytes())
                report.write_bytes(b"report %d" % len(seen))
                return True

            with mock.patch.object(pack, "_run", side_effect=run):
                for datpipe in ("datpipe-v1", "datpipe-v2"):
                    self.assertTrue(pack._run_cached_export_steps(
                        [step], root / "cache.json", "dat-v1", datpipe, []))
            self.assertEqual(seen, [b"report 0"])
            self.assertEqual(report.read_bytes(), b"report 1")

    def test_export_cache_failed_force_run_must_retry(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output = root / "corpus.accontent"
            cache = root / "cache.json"
            step = pack.ExportStep("test corpus", ("fake-export",), (output,))

            def write_output(label, command, timings):
                output.write_bytes(b"fresh corpus")
                return True

            with mock.patch.object(pack, "_run", side_effect=write_output):
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", []))
            with mock.patch.object(pack, "_run", return_value=False):
                self.assertFalse(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", [], use_cache=False))

            # The failed force run evicted the old entry before execution, so normal mode retries.
            with mock.patch.object(pack, "_run", side_effect=write_output) as retry:
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", []))
                retry.assert_called_once()

    def test_export_cache_missing_fingerprint_input_fails_cleanly(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            step = pack.ExportStep(
                "test corpus", ("fake-export",), (root / "out.accontent",),
                producer_inputs=(root / "missing-producer.py",), uses_datpipe=False)
            with mock.patch.object(pack, "_run") as run:
                self.assertFalse(pack._run_cached_export_steps(
                    [step], root / "cache.json", "dat-v1", "datpipe-v1", []))
                run.assert_not_called()

    def test_export_cache_datpipe_identity_invalidates_datpipe_step(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output = root / "corpus.accontent"
            cache = root / "cache.json"
            step = pack.ExportStep(
                label="datpipe corpus",
                command=("fake-datpipe",),
                outputs=(output,),
            )
            calls = []

            def run(label, command, timings):
                calls.append(command)
                output.write_bytes(b"corpus")
                return True

            with mock.patch.object(pack, "_run", side_effect=run):
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", []))
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", []))
                self.assertEqual(len(calls), 1)

                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v2", "datpipe-v1", []))
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache, "dat-v2", "datpipe-v2", []))
                self.assertEqual(len(calls), 3)

    def test_export_runner_parallelizes_independent_steps_with_a_bound(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cache = root / "cache.json"
            steps = [
                pack.ExportStep(f"step-{index}", ("fake-export",),
                                (root / f"out-{index}.bin",))
                for index in range(3)
            ]
            output_by_label = {step.label: step.outputs[0] for step in steps}
            first_pair_started = threading.Event()
            release_first_pair = threading.Event()
            lock = threading.Lock()
            active = 0
            peak = 0
            starts = 0

            def run(label, command, timings):
                nonlocal active, peak, starts
                with lock:
                    active += 1
                    starts += 1
                    peak = max(peak, active)
                    if starts == 2:
                        first_pair_started.set()
                if starts <= 2:
                    self.assertTrue(first_pair_started.wait(2), "independent steps did not overlap")
                    self.assertTrue(release_first_pair.wait(2), "test did not release workers")
                output_by_label[label].write_bytes(label.encode("ascii"))
                with lock:
                    active -= 1
                timings.append((label, 0.01, 0))
                return True

            def release():
                self.assertTrue(first_pair_started.wait(2), "runner never filled its worker bound")
                release_first_pair.set()

            releaser = threading.Thread(target=release)
            releaser.start()
            with mock.patch.object(pack, "_run", side_effect=run):
                self.assertTrue(pack._run_cached_export_steps(
                    steps, cache, "dat-v1", "datpipe-v1", [], max_workers=2))
            releaser.join(2)
            self.assertFalse(releaser.is_alive())
            self.assertEqual(peak, 2)
            self.assertTrue(all(step.outputs[0].is_file() for step in steps))

    def test_export_runner_waits_for_declared_generated_inputs(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            generated = root / "generated.bin"
            consumed = root / "consumed.bin"
            independent = root / "independent.bin"
            steps = [
                pack.ExportStep("consumer", ("consume",), (consumed,), inputs=(generated,)),
                pack.ExportStep("independent", ("independent",), (independent,)),
                pack.ExportStep("producer", ("produce",), (generated,)),
            ]
            order = []
            lock = threading.Lock()

            def run(label, command, timings):
                with lock:
                    order.append(label)
                if label == "producer":
                    generated.write_bytes(b"source")
                elif label == "consumer":
                    self.assertEqual(generated.read_bytes(), b"source")
                    consumed.write_bytes(b"derived")
                else:
                    independent.write_bytes(b"independent")
                return True

            with mock.patch.object(pack, "_run", side_effect=run):
                self.assertTrue(pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat-v1", "datpipe-v1", [], max_workers=3))
            self.assertLess(order.index("producer"), order.index("consumer"))
            self.assertEqual(consumed.read_bytes(), b"derived")

    def test_missing_loose_files_export_only_their_steps(self):
        # Issue #5696: a pull that adds a corpus to the contract must not need a full re-export.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            (loose / "present.bin").write_bytes(b"old")
            generated = root / "generated.bin"
            steps = [
                pack.ExportStep("present", ("present",), (loose / "present.bin",)),
                pack.ExportStep("added", ("added",), (loose / "added.bin",), inputs=(generated,)),
                pack.ExportStep("producer", ("produce",), (generated,)),
                pack.ExportStep("unrelated", ("unrelated",), (root / "unrelated.bin",)),
            ]
            ran = []

            def run(label, command, timings):
                ran.append(label)
                outputs = {"added": loose / "added.bin", "producer": generated}
                if label in outputs:
                    outputs[label].write_bytes(label.encode())
                return True

            with mock.patch.object(pack, "CONTENT_ACASSETS", loose), \
                    mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"), \
                    mock.patch.object(pack, "EXPORT_CACHE_PATH", root / "cache.json"), \
                    mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"), \
                    mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"), \
                    mock.patch.object(pack, "cookless_export_steps", return_value=steps), \
                    mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES",
                                      ("present.bin", "added.bin", "unexported.bin")), \
                    mock.patch.object(pack, "_run", side_effect=run):
                still_missing = missing_exports.export_missing_loose_files(dat, [])
                self.assertEqual(still_missing, ["unexported.bin"])
                self.assertEqual(sorted(label for label in ran if label != "build datpipe"),
                                 ["added", "producer"])
                self.assertEqual((loose / "present.bin").read_bytes(), b"old")
                ran.clear()
                (loose / "unexported.bin").write_bytes(b"x")
                self.assertEqual(missing_exports.export_missing_loose_files(dat, []), [])
                self.assertEqual(ran, [])  # a complete root exports nothing

    def test_changed_export_steps_reexport_with_their_consumers(self):
        # Issue #5568: a step that now writes different bytes (a bumped version) must reach a developer's
        # loose root at the next launch, with the steps that read its output, and nothing else.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            for name in ("changed.bin", "reader.bin", "unrelated.bin"):
                (loose / name).write_bytes(b"old")
            changed = pack.ExportStep("changed", ("changed",), (loose / "changed.bin",), version=2)
            reader = pack.ExportStep("reader", ("reader",), (loose / "reader.bin",), inputs=(loose / "changed.bin",))
            unrelated = pack.ExportStep("unrelated", ("unrelated",), (loose / "unrelated.bin",))
            steps = [changed, reader, unrelated]
            # A cache written before versions existed records none: that reads as version 1.
            self.assertEqual([step.label for step in missing_exports.stale_steps(
                steps, {label: {"fingerprint": "x"} for label in ("changed", "reader", "unrelated")})],
                ["changed", "reader"])
            self.assertEqual(missing_exports.stale_steps(steps, {"changed": {"version": 2}}), [])
            ran = []

            def run(label, command, timings):
                ran.append(label)
                if label in ("changed", "reader", "unrelated"):
                    (loose / f"{label}.bin").write_bytes(b"new")
                return True

            with mock.patch.object(pack, "CONTENT_ACASSETS", loose),                     mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"),                     mock.patch.object(pack, "EXPORT_CACHE_PATH", root / "cache.json"),                     mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"),                     mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"),                     mock.patch.object(pack, "cookless_export_steps", return_value=steps),                     mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES",
                                      ("changed.bin", "reader.bin", "unrelated.bin")),                     mock.patch.object(pack, "_run", side_effect=run):
                self.assertEqual(missing_exports.stale_export_labels(dat), ["changed", "reader"])
                self.assertEqual(missing_exports.export_missing_loose_files(dat, []), [])
                self.assertEqual(sorted(label for label in ran if label != "build datpipe"), ["changed", "reader"])
                self.assertEqual((loose / "unrelated.bin").read_bytes(), b"old")
                self.assertEqual(missing_exports.stale_export_labels(dat), [])
                ran.clear()
                self.assertEqual(missing_exports.export_missing_loose_files(dat, []), [])
                self.assertEqual(ran, [])  # an up-to-date root exports nothing
            # Without the complete DATs nothing is reported stale: a launch could not re-export it.
            empty = root / "empty-dat"
            empty.mkdir()
            with mock.patch.object(pack, "cookless_export_steps", return_value=steps):
                self.assertEqual(missing_exports.stale_export_labels(empty), [])

    def test_a_failed_consumer_keeps_its_stale_producer_stale(self):
        # A changed producer that succeeds must not hide the consumer that then fails from the next launch.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            for name in ("changed.bin", "reader.bin"):
                (loose / name).write_bytes(b"old")
            steps = [pack.ExportStep("changed", ("changed",), (loose / "changed.bin",), version=2),
                     pack.ExportStep("reader", ("reader",), (loose / "reader.bin",), inputs=(loose / "changed.bin",))]

            def run(label, command, timings):
                (loose / f"{label}.bin").write_bytes(b"new")
                return label != "reader"

            with mock.patch.object(pack, "CONTENT_ACASSETS", loose),                     mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"),                     mock.patch.object(pack, "EXPORT_CACHE_PATH", root / "cache.json"),                     mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"),                     mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"),                     mock.patch.object(pack, "cookless_export_steps", return_value=steps),                     mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES", ("changed.bin", "reader.bin")),                     mock.patch.object(pack, "_run", side_effect=run):
                self.assertIsNone(missing_exports.export_missing_loose_files(dat, []))
                self.assertEqual(missing_exports.stale_export_labels(dat), ["changed", "reader"])
                # A cache that cannot be rewritten keeps the retry by removing the closure's outputs.
                with mock.patch.object(pack, "_evict_cache_entry", return_value=False):
                    self.assertIsNone(missing_exports.export_missing_loose_files(dat, []))
                self.assertFalse((loose / "changed.bin").exists())
                self.assertFalse((loose / "reader.bin").exists())

    def test_a_failed_missing_export_removes_its_partial_file(self):
        # A step that writes its output and then fails must not leave a file the Local-set preflight
        # would accept, and the next launch must retry it.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            steps = [pack.ExportStep("added", ("added",), (loose / "added.bin",))]

            def run(label, command, timings):
                if label == "added":
                    (loose / "added.bin").write_bytes(b"partial")
                    return False
                return True

            with mock.patch.object(pack, "CONTENT_ACASSETS", loose), \
                    mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"), \
                    mock.patch.object(pack, "EXPORT_CACHE_PATH", root / "cache.json"), \
                    mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"), \
                    mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"), \
                    mock.patch.object(pack, "cookless_export_steps", return_value=steps), \
                    mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES", ("added.bin",)), \
                    mock.patch.object(pack, "_run", side_effect=run):
                self.assertIsNone(missing_exports.export_missing_loose_files(dat, []))
            self.assertFalse((loose / "added.bin").exists())

    def test_export_runner_honors_ordering_only_after_edges(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            first = root / "first.bin"
            second = root / "second.bin"
            first_running = threading.Event()
            release_first = threading.Event()
            second_started = threading.Event()
            overlapped = []
            steps = [
                pack.ExportStep("first", ("first",), (first,)),
                pack.ExportStep("second", ("second",), (second,), after=("first",)),
            ]

            def run(label, command, timings):
                if label == "first":
                    first_running.set()
                    self.assertTrue(release_first.wait(2))
                    first.write_bytes(b"first")
                    first_running.clear()
                else:
                    second_started.set()
                    overlapped.append(first_running.is_set())
                    second.write_bytes(b"second")
                return True

            def release():
                self.assertTrue(first_running.wait(2))
                second_started.wait(0.1)
                release_first.set()

            releaser = threading.Thread(target=release)
            releaser.start()
            with mock.patch.object(pack, "_run", side_effect=run):
                self.assertTrue(pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat-v1", "datpipe-v1", [], max_workers=2))
            releaser.join(2)
            self.assertEqual(overlapped, [False])

    def test_export_runner_rejects_dependency_cycles_before_execution(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            first = root / "first.bin"
            second = root / "second.bin"
            steps = [
                pack.ExportStep("first", ("first",), (first,), inputs=(second,)),
                pack.ExportStep("second", ("second",), (second,), inputs=(first,)),
            ]
            with mock.patch.object(pack, "_run") as run:
                self.assertFalse(pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat-v1", "datpipe-v1", [], max_workers=2))
                run.assert_not_called()

    def test_export_runner_does_not_start_dependents_after_a_failure(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            generated = root / "generated.bin"
            dependent = root / "dependent.bin"
            steps = [
                pack.ExportStep("producer", ("produce",), (generated,)),
                pack.ExportStep("dependent", ("consume",), (dependent,), inputs=(generated,)),
            ]

            def run(label, command, timings):
                self.assertEqual(label, "producer")
                raise FileNotFoundError("exporter missing")

            output = io.StringIO()
            with mock.patch.object(pack, "_run", side_effect=run) as invoked, contextlib.redirect_stdout(output):
                self.assertFalse(pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat-v1", "datpipe-v1", [], max_workers=2))
                invoked.assert_called_once()
            self.assertIn("producer: preparing or running the step: FileNotFoundError: exporter missing",
                          output.getvalue().splitlines()[-1])
            self.assertFalse(dependent.exists())

    def test_export_runner_drains_and_caches_inflight_survivors_after_failure(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cache = root / "cache.json"
            steps = [
                pack.ExportStep(label, (label,), (root / f"{label}.bin",))
                for label in ("survivor-a", "failure", "survivor-b")
            ]
            rendezvous = threading.Barrier(3)

            def run(label, command, timings):
                rendezvous.wait(2)
                if label == "failure":
                    timings.append((label, 0.01, 7))
                    return False
                (root / f"{label}.bin").write_bytes(label.encode("ascii"))
                print(f"{label} finished")
                return True

            output = io.StringIO()
            with mock.patch.object(pack, "_run", side_effect=run), contextlib.redirect_stdout(output):
                self.assertFalse(pack._run_cached_export_steps(
                    steps, cache, "dat-v1", "datpipe-v1", [], max_workers=3))
            self.assertEqual(output.getvalue().splitlines()[-1], "[cookless] export step failed: failure: exit code 7")
            entries = pack._load_export_cache(cache)
            self.assertEqual(set(entries), {"survivor-a", "survivor-b"})
            self.assertNotIn("failure", entries)

    def test_export_runner_rejects_an_unknown_after_step(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            step = pack.ExportStep(
                "consumer", ("consumer",), (root / "consumer.bin",), after=("missing",))
            with mock.patch.object(pack, "_run") as run:
                self.assertFalse(pack._run_cached_export_steps(
                    [step], root / "cache.json", "dat-v1", "datpipe-v1", []))
                run.assert_not_called()

    def test_dat_runtime_manifests_are_local_artifacts(self):
        self.assertEqual(cookless_install_v1.STAGED_MANIFESTS, ())
        for name in ("envcell_shapes.json", "ambient_profiles.json",
                     "setup_particles.json", "script_particles.json", "particle_programs_v1.json"):
            self.assertIn(name, production.RUNTIME_LOOSE_FILES)
        self.assertNotIn("particle_assets.json", production.RUNTIME_LOOSE_FILES)

    def test_player_bundle_prefers_its_installed_base_metadata(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            stage = root / "player"
            installed = stage / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
            installed.mkdir(parents=True)
            (installed / base_manifest.CATALOG_NAME).write_bytes(b"catalog")
            (installed / authority.SIDECAR_NAME).write_bytes(b"authority")
            # A distributed player bundle has no repository/ue tree.
            with mock.patch.object(pack, "REPO", root / "bundle-without-ue"):
                self.assertEqual(pack.authored_base_root(stage), installed)

    def test_authored_runtime_sidecar_allowlist_covers_runtime_manifests(self):
        from tools.rendition import build_p2_base
        self.assertEqual(
            set(build_p2_base.AUTHORED_RUNTIME_SIDECARS),
            {"terrain_splat.json", "override_assets.json", "surface_assets.json",
             "surface_shader_variants.json", "portalspace_assets.json"})

    def test_stage_envcell_slot_map_validates_local_artifact(self):
        # The datpipe writes envcell_shapes.json to the loose-root ROOT; the cookless run must validate that
        # exact accepted-Local artifact and fail closed on a
        # missing/malformed/empty map -- a whole-world export always has interior shapes, so an empty map
        # means a broken export that would otherwise ship a silently unretextured world.
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            content_acassets = Path(tmp) / "AcAssets"
            content_acassets.mkdir(parents=True)
            slot_map = content_acassets / "envcell_shapes.json"
            # Missing map.
            with self.assertRaises(FileNotFoundError):
                pack.stage_envcell_slot_map(content_acassets)
            # Malformed JSON.
            slot_map.write_bytes(b"{ not json")
            with self.assertRaises(ValueError):
                pack.stage_envcell_slot_map(content_acassets)
            # Valid JSON but a non-object root fails cleanly (not an uncaught AttributeError).
            for root in (b"[]", b"null", b"42"):
                slot_map.write_bytes(root)
                with self.assertRaises(ValueError):
                    pack.stage_envcell_slot_map(content_acassets)
            # Parseable but no shapes (broken export).
            slot_map.write_bytes(b'{"shapes": {}}')
            with self.assertRaises(ValueError):
                pack.stage_envcell_slot_map(content_acassets)
            # Shapes present but none carry any slots -> retextures nothing, reject.
            slot_map.write_bytes(b'{"shapes": {"0x00700000": {}}}')
            with self.assertRaises(ValueError):
                pack.stage_envcell_slot_map(content_acassets)
            # A shape with slots but a zero key (the loader skips it) is not usable, reject.
            slot_map.write_bytes(b'{"shapes": {"0x00000000": {"surface_0x08000144": 0}}}')
            with self.assertRaises(ValueError):
                pack.stage_envcell_slot_map(content_acassets)
            # A usable map with at least one shape carrying a slot remains the Local source.
            slot_map.write_bytes(b'{"shapes": {"0x00700000": {"surface_0x08000144": 0}}}')
            dest = pack.stage_envcell_slot_map(content_acassets)
            self.assertEqual(dest, slot_map)
            self.assertTrue(dest.is_file())
            self.assertEqual(dest.read_bytes(), slot_map.read_bytes())
    def _loose_root(self, root: Path) -> Path:
        loose_root = root / "AcAssets"
        for name in production.RUNTIME_LOOSE_FILES:
            path = loose_root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            # Distinct, non-empty bytes per file (content is irrelevant to the shape test).
            path.write_bytes(b"x" + name.encode("ascii"))
        # The Local catalog reads the biome species bindings (the Restored Environment bundle).
        (loose_root / restored_environment.BINDINGS_RELATIVE_PATH).write_bytes(
            (Path(__file__).resolve().parents[2] / "tools" / "biome" / "data"
             / "species_bindings_v1.json").read_bytes())
        write_restored_manifests(loose_root)
        return loose_root

    def test_cookless_candidate_has_zero_containers_and_parses(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            loose_root = self._loose_root(tmp)
            catalog_path = build_combined_catalog(tmp / "rendition_catalog.bin", loose_root)
            candidate = production.assemble_local_candidate(
                catalog_path=catalog_path,
                loose_root=loose_root,
                work_root=tmp / "work",
                built_against_base_content_id=hashlib.sha256(b"base").digest(),
                corpus=hashlib.sha256(catalog_path.read_bytes()).digest(),
                commit_generation=1,
            )
            # A cookless candidate carries zero containers and no Paks/ sources.
            self.assertEqual(candidate.install.containers, ())
            self.assertFalse(any(name.startswith("Paks/") for name in candidate.sources))
            # The record is a valid rev-8 Local record with the full loose payload.
            parsed = install_record.parse(candidate.install.canonical_json())
            self.assertEqual(parsed.containers, ())
            self.assertEqual(len(parsed.loose), len(production.RUNTIME_LOOSE_FILES))
            self.assertEqual(parsed.value["accepted_contract_revision"],
                             production.CONTENT_CONTRACT_REVISION)


# The child reads its own ProcessPowerThrottling state for up to 5 s: exit 0 once execution-speed
# throttling is explicitly off, 3 if it never is, 4 when this Windows cannot report it.
_THROTTLING_PROBE = """
import ctypes, sys, time
from ctypes import wintypes
class State(ctypes.Structure):
    _fields_ = [("Version", wintypes.ULONG), ("ControlMask", wintypes.ULONG), ("StateMask", wintypes.ULONG)]
k = ctypes.WinDLL("kernel32")
k.GetCurrentProcess.restype = wintypes.HANDLE
k.GetProcessInformation.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
deadline = time.monotonic() + 5
while True:
    s = State(1, 0, 0)
    if not k.GetProcessInformation(k.GetCurrentProcess(), 4, ctypes.byref(s), ctypes.sizeof(s)):
        sys.exit(4)
    if s.ControlMask & 1 and not s.StateMask & 1:
        sys.exit(0)
    if time.monotonic() > deadline:
        sys.exit(3)
    time.sleep(0.05)
"""


@unittest.skipUnless(os.name == "nt", "Windows power throttling")
class CooklessExportSpeedTests(unittest.TestCase):
    def test_every_step_process_runs_with_power_throttling_off(self):
        # #7304: Windows throttled the windowless export processes onto a hybrid CPU's efficiency
        # cores, 5x slower; the opt-out is not inherited, so _run must apply it to each child.
        import sys
        from tools.rendition import cookless_content_pack_v1 as pack
        timings = []
        with contextlib.redirect_stdout(io.StringIO()):
            pack._run("throttling probe", [sys.executable, "-c", _THROTTLING_PROBE], timings)
        returncode = timings[-1][2]
        if returncode == 4:
            self.skipTest("this Windows cannot report ProcessPowerThrottling")
        self.assertEqual(returncode, 0)


if __name__ == "__main__":
    unittest.main()
