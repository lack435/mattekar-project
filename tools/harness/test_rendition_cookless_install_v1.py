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

        for cpus, available_gib, expected in ((32, 40, 8), (32, 31, 4), (32, 0, 4), (20, 40, 8), (16, 40, 8), (16, 31, 4), (12, 40, 3), (6, 40, 2)):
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

                # Local content is the same, and Base moved: reuse the cached catalog/envelope
                # without rebuilding, while rebinding the new InstallRecord to other_base.
                self.assertEqual(install("version4", other_base), repaired)
                self.assertEqual(build.call_count, 2)
                _pointer, v4_record = cookless_install_v1.activation.inspect_active(
                    repo / "version4" / "Mattekar" / "Rendition" / "Local")
                self.assertEqual(v4_record.value["built_against_base_content_id"], other_base)

                (cache / "local-work" / "local-candidate-v1.json").write_bytes(b"{")
                self.assertEqual(install("version5", other_base), repaired)
                self.assertEqual(install("version6", other_base), repaired)
                self.assertEqual(build.call_count, 3)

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
