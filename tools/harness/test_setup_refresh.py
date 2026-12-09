import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from tools import setup_and_refresh
from tools.harness.fixture_regions import fixture_regions


class LiveLogTests(unittest.TestCase):
    def test_breadcrumb_tees_the_run_to_its_log_as_it_goes(self):
        with tempfile.TemporaryDirectory() as temporary, \
                mock.patch.object(setup_and_refresh, "LOGS_DIR", temporary), \
                mock.patch("sys.stdout"), mock.patch("sys.stderr"):
            setup_and_refresh._enable_breadcrumb(setup_and_refresh.LIVE_LOG_NAME)
            setup_and_refresh.log("=== bake biome coverage tier ===")
            print("[coverage tier] chunk 1/225 0x0000: 0 placements, 1 bytes", flush=True)
            # The band reads the file while the run is still going, so each line is flushed.
            text = (Path(temporary) / setup_and_refresh.LIVE_LOG_NAME).read_text(encoding="utf-8")
            self.assertEqual(text.splitlines(), [
                "[setup_and_refresh] === bake biome coverage tier ===",
                "[coverage tier] chunk 1/225 0x0000: 0 placements, 1 bytes",
            ])
            # Release the log file before the temporary directory goes (Windows locks it).
            sys.stdout._streams[1].close()


class BuildConfigurationTests(unittest.TestCase):
    def check_xml(self, body):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "BuildConfiguration.xml"
            path.write_text(
                '<Configuration xmlns="https://www.unrealengine.com/BuildConfiguration">'
                + body + '</Configuration>', encoding="utf-8")
            return setup_and_refresh.check_build_configuration(path)

    def test_checked_in_project_configuration_passes(self):
        path = Path(setup_and_refresh.REPO) / "ue/Saved/UnrealBuildTool/BuildConfiguration.xml"
        self.assertEqual([], setup_and_refresh.check_build_configuration(path))

    def test_comments_and_adaptive_unity_setting_do_not_satisfy_checks(self):
        warnings = self.check_xml("""
            <!-- <SourceFileWorkingSet><Provider>None</Provider></SourceFileWorkingSet>
                 <WindowsPlatform><CompilerVersion>Latest</CompilerVersion></WindowsPlatform> -->
            <BuildConfiguration><bUseAdaptiveUnityBuild>false</bUseAdaptiveUnityBuild></BuildConfiguration>
        """)
        self.assertEqual(2, len(warnings))
        self.assertIn("<Provider>None</Provider>", warnings[0])
        self.assertIn("CompilerVersion", warnings[1])

    def test_provider_must_disable_working_set_and_compiler_must_have_a_value(self):
        for provider, compiler, warning_count in (
                ("Git", "Latest", 1), ("None", "", 1), ("None", "  ", 1),
                (" None ", " 14.44.35207 ", 0)):
            with self.subTest(provider=provider, compiler=compiler):
                warnings = self.check_xml(f"""
                    <SourceFileWorkingSet><Provider>{provider}</Provider></SourceFileWorkingSet>
                    <WindowsPlatform><CompilerVersion>{compiler}</CompilerVersion></WindowsPlatform>
                """)
                self.assertEqual(warning_count, len(warnings))

    def test_settings_in_the_wrong_section_do_not_satisfy_checks(self):
        warnings = self.check_xml("""
            <BuildConfiguration><Provider>None</Provider><CompilerVersion>Latest</CompilerVersion>
            </BuildConfiguration>
        """)
        self.assertEqual(2, len(warnings))

    def test_missing_or_malformed_xml_warns_instead_of_raising(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "BuildConfiguration.xml"
            for content in (None, "<Configuration>"):
                with self.subTest(content=content):
                    if content is not None:
                        path.write_text(content, encoding="utf-8")
                    warnings = setup_and_refresh.check_build_configuration(path)
                    self.assertEqual(1, len(warnings))
                    self.assertIn(str(path), warnings[0])
                    self.assertIn("cannot read UBT configuration", warnings[0])

    def test_unreadable_xml_warns_instead_of_raising(self):
        with mock.patch.object(setup_and_refresh.ET, "parse", side_effect=PermissionError("denied")):
            warnings = setup_and_refresh.check_build_configuration("BuildConfiguration.xml")
        self.assertEqual(1, len(warnings))
        self.assertIn("denied", warnings[0])

    def test_prereqs_use_project_configuration_without_engine_copy(self):
        with tempfile.TemporaryDirectory() as temporary, \
                mock.patch.object(setup_and_refresh, "ENGINE", temporary), \
                mock.patch.object(setup_and_refresh.os.path, "exists", return_value=True), \
                mock.patch.object(setup_and_refresh.os.path, "isfile", return_value=True), \
                mock.patch.object(setup_and_refresh.os.path, "isdir", return_value=True), \
                mock.patch.object(setup_and_refresh.shutil, "which", return_value="dotnet"), \
                mock.patch.object(setup_and_refresh, "find_msbuild", return_value="MSBuild.exe"), \
                mock.patch.object(setup_and_refresh, "missing_required_dats", return_value=[]), \
                mock.patch.object(setup_and_refresh, "stale_git_hooks", return_value=[]):
            self.assertEqual(([], []), setup_and_refresh.check_prereqs(auto_fix=False))

    def test_stale_git_hook_is_named_or_reinstalled(self):
        # GH #5017: Git LFS's stock pre-push in place of the repo's skipped the content gate.
        with mock.patch.object(setup_and_refresh, "editor_exe", return_value=sys.executable), \
                mock.patch.object(setup_and_refresh.shutil, "which", return_value="dotnet"), \
                mock.patch.object(setup_and_refresh, "find_msbuild", return_value="MSBuild.exe"), \
                mock.patch.object(setup_and_refresh, "missing_required_dats", return_value=[]), \
                mock.patch.object(setup_and_refresh, "check_build_configuration", return_value=[]), \
                mock.patch.object(setup_and_refresh, "stale_git_hooks", return_value=["pre-push"]), \
                mock.patch.object(setup_and_refresh, "log"), \
                mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run:
            _blocking, warnings = setup_and_refresh.check_prereqs(auto_fix=False)
            self.assertEqual(warnings, ["git hook(s) pre-push missing or stale; "
                                        "run: python tools/install_hooks.py"])
            run.assert_not_called()
            _blocking, warnings = setup_and_refresh.check_prereqs(auto_fix=True)
            self.assertEqual(warnings, [])
            run.assert_called_once_with("install git hooks",
                                        [setup_and_refresh.PY, setup_and_refresh.INSTALL_HOOKS])


class SetupRefreshTests(unittest.TestCase):
    def test_reconcile_builds_validated_pair_at_editor_runtime_default(self):
        self.enterContext(fixture_regions())
        dat = os.path.join(setup_and_refresh.REPO, "dat")
        with tempfile.TemporaryDirectory() as temporary, \
                mock.patch.object(setup_and_refresh, "_process_running_with", return_value=False), \
                mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run, \
                mock.patch.object(setup_and_refresh.meshrep_cache, "project_cache_directory",
                                  return_value=Path(temporary) / "absent"),                 mock.patch.object(setup_and_refresh.biome_coverage, "project_cache_directory",
                                  return_value=Path(temporary) / "absent-tier"), \
                mock.patch.object(setup_and_refresh.biome_family_dressing, "project_cache_directory",
                                  return_value=Path(temporary) / "absent-family-tier"),                 mock.patch.object(setup_and_refresh.biome_ground_fields, "project_cache_directory",
                                  return_value=Path(temporary) / "absent-fields-tier"), \
                mock.patch.object(setup_and_refresh.biome_town_wear, "project_cache_directory",
                                  return_value=Path(temporary) / "absent-wear-tier"), \
                mock.patch.object(setup_and_refresh, "world_source_outdated", return_value=False), \
                mock.patch.object(setup_and_refresh.os.path, "isfile", return_value=True):
            self.assertIsNone(setup_and_refresh.reconcile_editor_content_and_map(dat))
            # Resolve the expected exporter under the same mocked filesystem.
            source_dir = os.path.join(setup_and_refresh.REPO, "ue", "Saved", "BiomeCoverageSource")
            export_command = setup_and_refresh.cookless_pack._datpipe(
                dat, ["export-biome-production-source", "--all", "--out", source_dir])
            footprint_export = setup_and_refresh.cookless_pack._datpipe(
                dat, ["export-building-footprints", "--out", setup_and_refresh.MAP_SOURCE])
            words = os.path.join(setup_and_refresh.REPO, "ue", "Saved", "TownWear", "town_words.txt")
            wear_export = setup_and_refresh.cookless_pack._datpipe(
                dat, ["export-building-portals", "--words", words, "--out",
                      os.path.join(setup_and_refresh.REPO, "ue", "Saved", "TownWear")])
        loose = os.path.join(setup_and_refresh.REPO, "ue", "Content", "AcAssets")
        source_dir = os.path.join(setup_and_refresh.REPO, "ue", "Saved", "BiomeCoverageSource")

        self.assertEqual([
            mock.call("cookless content reconcile", [
                setup_and_refresh.PY, "-B", setup_and_refresh.COOKLESS_PACK,
                "--editor-reconcile", "--dat", dat,
            ], cwd=setup_and_refresh.REPO,
                success_codes=(0, setup_and_refresh.EDITOR_RECONCILE_DEFERRED)),
            # The map's building outlines (ACMP v2) are exported for the editor's map just before it is built.
            mock.call("export world map building footprints", footprint_export, cwd=setup_and_refresh.REPO),
            mock.call("build editor world map", [
                setup_and_refresh.PY, "-B", setup_and_refresh.MAP_PACKER, "build",
                "--source", setup_and_refresh.MAP_SOURCE,
                "--output", setup_and_refresh.EDITOR_MAP_PACK,
                "--identity", setup_and_refresh.EDITOR_MAP_IDENTITY,
            ], cwd=setup_and_refresh.REPO),
            # Issue #1182: the nightly authors the shipped meshrep tier after the corpora it
            # walks were reconciled, headless, with the Development editor binary by default.
            mock.call("precompute meshrep cache", [
                setup_and_refresh.editor_cmd_exe("Development"), setup_and_refresh.UPROJECT,
                "-run=AcBridgeEditor.AcMeshRepPrecompute",
                "-unattended", "-nullrhi", "-stdout", "-notraceserver",
            ], cwd=setup_and_refresh.REPO),
            # ADR 0049: the ground-cover field tier needs no DATs, so it bakes first.
            mock.call("bake biome ground fields tier", [
                setup_and_refresh.PY, "-B", setup_and_refresh.GROUND_FIELDS,
                "--tier", str(Path(temporary) / "absent-fields-tier"),
            ], cwd=setup_and_refresh.REPO),
            # Issue #1295: then the shipped biome coverage tier, from the world production
            # source exported here plus the reconciled footprints and terrain control.
            mock.call("export world biome production source",
                      export_command,
                      cwd=setup_and_refresh.REPO),
            mock.call("bake biome coverage tier", [
                setup_and_refresh.PY, "-B", setup_and_refresh.COMPACT_COVERAGE,
                os.path.join(source_dir, "biome_production_source_v1.acbs"),
                os.path.join(loose, "biome_scenery_footprints_v1.acbf"),
                os.path.join(loose, "terrain_control.bin"),
                str(Path(temporary) / "absent-tier"), "--tier",
            ], cwd=setup_and_refresh.REPO),
            # Then the family dressing tier (issue #1295, PR 3) from the same inputs; the source
            # export repeats so the step stands alone when the coverage tier was current.
            mock.call("export world biome production source",
                      export_command,
                      cwd=setup_and_refresh.REPO),
            mock.call("bake biome family dressing tier", [
                setup_and_refresh.PY, "-B", setup_and_refresh.FAMILY_DRESSING,
                os.path.join(source_dir, "biome_production_source_v1.acbs"),
                os.path.join(loose, "biome_scenery_footprints_v1.acbf"),
                os.path.join(loose, "terrain_control.bin"),
                str(Path(temporary) / "absent-family-tier"), "--tier",
            ], cwd=setup_and_refresh.REPO),
            # Issue #2620: then the town wear tier, for exactly the town landblocks the scope
            # step lists and datpipe exports apertures for.
            mock.call("town wear scope", [
                setup_and_refresh.PY, "-B", "-m", "tools.biome.town_wear", "scope", "--out", words,
            ], cwd=setup_and_refresh.REPO),
            mock.call("export town building apertures", wear_export, cwd=setup_and_refresh.REPO),
            mock.call("bake biome town wear tier", [
                setup_and_refresh.PY, "-B", "-m", "tools.biome.town_wear", "tier",
                str(Path(temporary) / "absent-wear-tier"),
            ], cwd=setup_and_refresh.REPO),
            mock.call("bake Northern Direlands canyon tier", [
                setup_and_refresh.PY, "-B", "-m", "tools.biome.canyon_tier",
            ], cwd=setup_and_refresh.REPO),
            mock.call("bake tundra outcrop tier", [
                setup_and_refresh.PY, "-B", "-m", "tools.biome.tundra_tier",
            ], cwd=setup_and_refresh.REPO),
            mock.call("bake Obsidian Plains tier", [
                setup_and_refresh.PY, "-B", "-m", "tools.biome.obsidian_tier",
            ], cwd=setup_and_refresh.REPO),
            mock.call("bake wetland banks tier", [
                setup_and_refresh.PY, "-B", "-m", "tools.biome.wetland_tier",
            ], cwd=setup_and_refresh.REPO),
            mock.call("bake desert coast tier", [
                setup_and_refresh.PY, "-B", "-m", "tools.biome.desert_coast_tier",
            ], cwd=setup_and_refresh.REPO),
            mock.call("bake barren mountain tier", [
                setup_and_refresh.PY, "-B", "-m", "tools.biome.barren_mountains_tier",
            ], cwd=setup_and_refresh.REPO),
        ], run.call_args_list)

    def test_biome_family_dressing_tier_bake_skips_a_current_tier_and_rebakes_a_stale_one(self):
        self.enterContext(fixture_regions())
        from tools.rendition import biome_family_dressing_tier_v1 as tier
        with tempfile.TemporaryDirectory() as temporary:
            tier_dir = Path(temporary) / "BiomeFamilyDressing"
            tier_dir.mkdir()
            expected = tier.source_versions()
            for origin in tier.world_chunk_origins(expected.chunk_side):
                (tier_dir / tier.chunk_file_name(origin, expected.chunk_side)).write_bytes(b"ACBK")
            tier.write_version_marker(tier_dir, expected)
            with mock.patch.object(setup_and_refresh.biome_family_dressing, "project_cache_directory",
                                   return_value=tier_dir), \
                    mock.patch.object(setup_and_refresh, "run_step") as run, \
                    mock.patch.object(setup_and_refresh, "log") as log:
                self.assertEqual(setup_and_refresh.bake_biome_family_dressing_tier("dat"), 0)
            run.assert_not_called()
            self.assertIn("current", log.call_args.args[0])
            tier.write_version_marker(tier_dir, tier.VersionMarker(
                expected.format_version, expected.recipe_revision + 1, expected.chunk_side))
            with mock.patch.object(setup_and_refresh.biome_family_dressing, "project_cache_directory",
                                   return_value=tier_dir), \
                    mock.patch.object(setup_and_refresh.os.path, "isfile", return_value=True), \
                    mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run, \
                    mock.patch.object(setup_and_refresh, "log"):
                self.assertEqual(setup_and_refresh.bake_biome_family_dressing_tier("dat"), 0)
            self.assertEqual([call.args[0] for call in run.call_args_list],
                             ["export world biome production source", "bake biome family dressing tier"])

    def test_town_wear_tier_bake_skips_a_current_tier_and_rebakes_changed_inputs(self):
        import hashlib
        from tools.biome import town_wear
        from tools.biome import town_wear_v2 as codec
        from tools.rendition import biome_town_wear_tier_v1 as tier
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            inputs = {}
            for key in codec.WORLD_INPUTS:
                inputs[key] = root / f"{key}.bin"
                inputs[key].write_bytes(key.encode())
            tier_dir = root / "BiomeTownWear"
            tier_dir.mkdir()
            expected = tier.source_versions()
            (tier_dir / tier.chunk_file_name(0x0000, 255)).write_bytes(codec.encode(
                {0xA9B4: codec.Block(0)},
                tuple(hashlib.sha256(inputs[key].read_bytes()).digest() for key in codec.WORLD_INPUTS),
                road_threshold_q8=128))
            tier.write_version_marker(tier_dir, expected)

            def bake():
                with mock.patch.object(setup_and_refresh.biome_town_wear, "project_cache_directory",
                                       return_value=tier_dir), \
                        mock.patch.object(town_wear, "WORLD_PATHS", {k: str(v) for k, v in inputs.items()}), \
                        mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run, \
                        mock.patch.object(setup_and_refresh, "log"):
                    self.assertEqual(setup_and_refresh.bake_biome_town_wear_tier("dat"), 0)
                return [call.args[0] for call in run.call_args_list]

            self.assertEqual(bake(), [])
            # The marker still matches, but the chunk was routed from another world source.
            inputs["source"].write_bytes(b"re-exported")
            self.assertEqual(bake(), ["town wear scope", "export town building apertures",
                                      "bake biome town wear tier"])

    def test_biome_ground_fields_tier_bake_skips_a_current_tier_and_rebakes_a_stale_one(self):
        self.enterContext(fixture_regions())
        from tools.biome import ground_cover_fields_v1 as ground_fields
        from tools.rendition import biome_ground_fields_tier_v1 as tier
        with tempfile.TemporaryDirectory() as temporary:
            tier_dir = Path(temporary) / "BiomeGroundFields"
            ground_fields.build_tier(tier_dir)
            with mock.patch.object(setup_and_refresh.biome_ground_fields, "project_cache_directory",
                                   return_value=tier_dir),                     mock.patch.object(setup_and_refresh, "run_step") as run,                     mock.patch.object(setup_and_refresh, "log") as log:
                self.assertEqual(setup_and_refresh.bake_biome_ground_fields_tier(), 0)
            run.assert_not_called()
            self.assertIn("current", log.call_args.args[0])
            expected = tier.source_versions()
            tier.write_version_marker(tier_dir, tier.VersionMarker(
                expected.format_version, expected.recipe_revision + 1, expected.chunk_side))
            with mock.patch.object(setup_and_refresh.biome_ground_fields, "project_cache_directory",
                                   return_value=tier_dir),                     mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run,                     mock.patch.object(setup_and_refresh, "log"):
                self.assertEqual(setup_and_refresh.bake_biome_ground_fields_tier(), 0)
            self.assertEqual([call.args[0] for call in run.call_args_list],
                             ["bake biome ground fields tier"])

    def test_biome_coverage_tier_bake_skips_a_current_tier_and_rebakes_a_stale_one(self):
        self.enterContext(fixture_regions())
        from tools.rendition import biome_coverage_tier_v1 as tier
        with tempfile.TemporaryDirectory() as temporary:
            tier_dir = Path(temporary) / "BiomeCoverage"
            tier_dir.mkdir()
            expected = tier.source_versions()
            for origin in tier.world_chunk_origins(expected.chunk_side):
                (tier_dir / tier.chunk_file_name(origin, expected.chunk_side)).write_bytes(b"ACBC")
            tier.write_version_marker(tier_dir, expected)
            with mock.patch.object(setup_and_refresh.biome_coverage, "project_cache_directory",
                                   return_value=tier_dir),                     mock.patch.object(setup_and_refresh, "run_step") as run,                     mock.patch.object(setup_and_refresh, "log") as log:
                self.assertEqual(setup_and_refresh.bake_biome_coverage_tier("dat"), 0)
            run.assert_not_called()
            self.assertIn("current", log.call_args.args[0])
            # A padded tier (an extra chunk) is not current: it rebakes rather than shipping.
            (tier_dir / tier.chunk_file_name(0x0100, expected.chunk_side)).write_bytes(b"ACBC")
            with mock.patch.object(setup_and_refresh.biome_coverage, "project_cache_directory",
                                   return_value=tier_dir), \
                    mock.patch.object(setup_and_refresh.os.path, "isfile", return_value=True), \
                    mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run, \
                    mock.patch.object(setup_and_refresh, "log"):
                self.assertEqual(setup_and_refresh.bake_biome_coverage_tier("dat"), 0)
            self.assertEqual(len(run.call_args_list), 2)
            (tier_dir / tier.chunk_file_name(0x0100, expected.chunk_side)).unlink()
            # A marker from another recipe rebakes (steps run, inputs assumed present).
            tier.write_version_marker(tier_dir, tier.VersionMarker(
                expected.format_version, expected.recipe_revision + 1, expected.chunk_side))
            with mock.patch.object(setup_and_refresh.biome_coverage, "project_cache_directory",
                                   return_value=tier_dir),                     mock.patch.object(setup_and_refresh.os.path, "isfile", return_value=True),                     mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run,                     mock.patch.object(setup_and_refresh, "log"):
                self.assertEqual(setup_and_refresh.bake_biome_coverage_tier("dat"), 0)
            self.assertEqual([call.args[0] for call in run.call_args_list],
                             ["export world biome production source", "bake biome coverage tier"])
        self.assertTrue(setup_and_refresh.editor_cmd_exe("DebugGame").endswith(
            "UnrealEditor-Win64-DebugGame-Cmd.exe"))
        self.assertTrue(setup_and_refresh.editor_cmd_exe("Development").endswith(
            os.sep + "UnrealEditor-Cmd.exe"))

    def test_precompute_defers_while_another_run_is_in_progress_and_reports_a_failed_clear(self):
        with tempfile.TemporaryDirectory() as temporary:
            cache = Path(temporary) / "MeshRepCache"
            cache.mkdir()
            with mock.patch.object(setup_and_refresh, "_process_running_with", return_value=True), \
                    mock.patch.object(setup_and_refresh, "run_step") as run, \
                    mock.patch.object(setup_and_refresh, "log") as log:
                self.assertEqual(setup_and_refresh.precompute_meshrep_cache("DebugGame"), 0)
            run.assert_not_called()
            self.assertIn("in progress", log.call_args.args[0])
            # A clear that fails is a reported step failure, not a silent exception.
            with mock.patch.object(setup_and_refresh, "_process_running_with", return_value=False), \
                    mock.patch.object(setup_and_refresh.meshrep_cache, "project_cache_directory",
                                      return_value=cache), \
                    mock.patch.object(setup_and_refresh.shutil, "rmtree",
                                      side_effect=PermissionError("held open")), \
                    mock.patch.object(setup_and_refresh, "run_step") as run, \
                    mock.patch.object(setup_and_refresh, "log") as log:
                self.assertEqual(setup_and_refresh.precompute_meshrep_cache("DebugGame"), 1)
            run.assert_not_called()
            self.assertIn("could not clear", log.call_args.args[0])

    def test_process_detector_warns_and_proceeds_on_a_failed_query(self):
        failed = mock.Mock(returncode=1, stdout="", stderr="CIM unavailable")
        with mock.patch.object(setup_and_refresh.os, "name", "nt"), \
                mock.patch.object(setup_and_refresh.subprocess, "run", return_value=failed), \
                mock.patch.object(setup_and_refresh, "log") as log:
            self.assertFalse(setup_and_refresh._process_running_with("-run=X"))
        self.assertIn("powershell exit 1", log.call_args.args[0])
        found = mock.Mock(returncode=0, stderr="",
                          stdout=f"{os.getpid()}|self -run=X\n4242|other -run=X\n")
        with mock.patch.object(setup_and_refresh.os, "name", "nt"), \
                mock.patch.object(setup_and_refresh.subprocess, "run", return_value=found):
            self.assertTrue(setup_and_refresh._process_running_with("-run=X"))
        only_self = mock.Mock(returncode=0, stderr="", stdout=f"{os.getpid()}|self -run=X\n")
        with mock.patch.object(setup_and_refresh.os, "name", "nt"), \
                mock.patch.object(setup_and_refresh.subprocess, "run", return_value=only_self):
            self.assertFalse(setup_and_refresh._process_running_with("-run=X"))

    def test_precompute_clears_a_tier_from_another_builder_and_keeps_a_current_one(self):
        versions = setup_and_refresh.meshrep_cache.source_versions(setup_and_refresh.REPO)
        with tempfile.TemporaryDirectory() as temporary:
            cache = Path(temporary) / "MeshRepCache"
            cache.mkdir()
            (cache / "0000000000c0ffee.mkrep").write_bytes(b"MKRP")
            marker = cache / setup_and_refresh.meshrep_cache.VERSION_MARKER_NAME
            with mock.patch.object(setup_and_refresh, "_process_running_with", return_value=False), \
                    mock.patch.object(setup_and_refresh.meshrep_cache, "project_cache_directory",
                                   return_value=cache), \
                    mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run, \
                    mock.patch.object(setup_and_refresh, "log") as log:
                # No marker (an interrupted or pre-marker run): cleared, then rebuilt.
                self.assertEqual(setup_and_refresh.precompute_meshrep_cache("DebugGame"), 0)
                self.assertFalse(cache.exists())
                self.assertIn("clearing", log.call_args.args[0])
                # Another builder version: cleared.
                cache.mkdir()
                (cache / "0000000000c0ffee.mkrep").write_bytes(b"MKRP")
                stale = setup_and_refresh.meshrep_cache.VersionMarker(
                    versions.builder_version + 1, versions.file_version)
                marker.write_text(stale.to_text(), encoding="ascii", newline="\n")
                self.assertEqual(setup_and_refresh.precompute_meshrep_cache("DebugGame"), 0)
                self.assertFalse(cache.exists())
                # The current builder: kept, so the run is incremental.
                cache.mkdir()
                (cache / "0000000000c0ffee.mkrep").write_bytes(b"MKRP")
                marker.write_text(versions.to_text(), encoding="ascii", newline="\n")
                log.reset_mock()
                self.assertEqual(setup_and_refresh.precompute_meshrep_cache("DebugGame"), 0)
                self.assertTrue((cache / "0000000000c0ffee.mkrep").exists())
                log.assert_not_called()
            self.assertEqual(run.call_count, 3)
            for call in run.call_args_list:
                self.assertEqual(call.args[0], "precompute meshrep cache")

    def test_failed_precompute_is_reported_after_content_and_map_succeed(self):
        codes = iter((0, 0, 0, 1))
        with tempfile.TemporaryDirectory() as temporary, \
                mock.patch.object(setup_and_refresh, "_process_running_with", return_value=False), \
                mock.patch.object(setup_and_refresh, "run_step",
                                  side_effect=lambda *a, **k: next(codes)) as run, \
                mock.patch.object(setup_and_refresh.meshrep_cache, "project_cache_directory",
                                  return_value=Path(temporary) / "absent"):
            self.assertEqual("precompute meshrep cache",
                             setup_and_refresh.reconcile_editor_content_and_map("dat"))
        self.assertEqual(run.call_count, 4)

    def test_editor_open_defers_content_and_map_without_failing_nightly(self):
        with mock.patch.object(
                setup_and_refresh, "run_step",
                return_value=setup_and_refresh.EDITOR_RECONCILE_DEFERRED) as run, \
                mock.patch.object(setup_and_refresh, "log") as log:
            self.assertIsNone(
                setup_and_refresh.reconcile_editor_content_and_map("deferred-dat"))

        run.assert_called_once()
        self.assertIn("deferred", log.call_args.args[0])

    def test_failed_content_reconcile_does_not_package_stale_map_sources(self):
        with mock.patch.object(setup_and_refresh, "run_step", return_value=1) as run:
            self.assertEqual(
                "cookless content reconcile",
                setup_and_refresh.reconcile_editor_content_and_map("missing-dat"))

        run.assert_called_once()

    def test_editor_map_destination_matches_the_runtime_lookup_contract(self):
        self.assertEqual(
            os.path.join(setup_and_refresh.ENGINE, "map", "active"),
            setup_and_refresh.EDITOR_MAP_ROOT)

    def test_run_step_accepts_the_editor_deferred_exit_code(self):
        process = mock.Mock(stdout=iter(()))
        process.wait.return_value = setup_and_refresh.EDITOR_RECONCILE_DEFERRED
        with mock.patch.object(setup_and_refresh.subprocess, "Popen", return_value=process), \
                mock.patch.object(setup_and_refresh, "log") as log:
            code = setup_and_refresh.run_step(
                "deferred", ["tool"],
                success_codes=(0, setup_and_refresh.EDITOR_RECONCILE_DEFERRED))

        self.assertEqual(setup_and_refresh.EDITOR_RECONCILE_DEFERRED, code)
        self.assertIn("OK", log.call_args.args[0])

    def test_dat_source_uses_only_a_complete_cache(self):
        with tempfile.TemporaryDirectory() as root:
            cache = os.path.join(root, "cache")
            retail = os.path.join(root, "retail")
            os.makedirs(cache)
            os.makedirs(retail)
            for name in setup_and_refresh.REQUIRED_DATS:
                with open(os.path.join(retail, name), "wb") as f:
                    f.write(b"retail")
            with mock.patch.object(setup_and_refresh, "DAT_COPY", cache), \
                    mock.patch.object(setup_and_refresh, "DAT_RETAIL", retail):
                self.assertEqual(retail, setup_and_refresh.dat_dir())
                for name in setup_and_refresh.REQUIRED_DATS[:-1]:
                    with open(os.path.join(cache, name), "wb") as f:
                        f.write(b"cache")
                self.assertEqual(retail, setup_and_refresh.dat_dir())
                language_dat = setup_and_refresh.REQUIRED_DATS[-1]
                with open(os.path.join(cache, language_dat), "wb") as f:
                    f.write(b"cache")
                self.assertEqual(cache, setup_and_refresh.dat_dir())

    @mock.patch.object(setup_and_refresh, "run_step", return_value=0)
    @mock.patch.object(setup_and_refresh.subprocess, "run")
    def test_engine_release_fast_forwards_without_counting_untracked_files(
            self, run, run_step):
        with tempfile.TemporaryDirectory() as root, \
                mock.patch.object(setup_and_refresh, "ENGINE", os.path.join(root, "engine")), \
                mock.patch.object(setup_and_refresh, "ENGINE_REFRESH_PENDING",
                                  os.path.join(root, "pending")):
            engine = setup_and_refresh.ENGINE
            os.makedirs(os.path.join(engine, ".git"))
            run.side_effect = [
                mock.Mock(returncode=0, stdout="release\n"),
                mock.Mock(returncode=0, stdout=""),
                mock.Mock(returncode=0, stdout="old\n"),
                mock.Mock(returncode=0, stdout="new\n"),
            ]

            self.assertTrue(setup_and_refresh.sync_engine_checkout())

        self.assertEqual(
            ["git", "status", "--porcelain", "--untracked-files=no"],
            run.call_args_list[1].args[0])
        pull_call = run_step.call_args
        self.assertEqual("git pull engine/release", pull_call.args[0])
        self.assertEqual(["git", "pull", "--ff-only", "origin", "release"],
                         pull_call.args[1])
        self.assertEqual("0", pull_call.kwargs["env"]["GIT_TERMINAL_PROMPT"])
        self.assertEqual("never", pull_call.kwargs["env"]["GCM_INTERACTIVE"])

    @mock.patch.object(setup_and_refresh, "run_step", return_value=0)
    @mock.patch.object(setup_and_refresh.subprocess, "run")
    def test_engine_unchanged_does_not_require_full_refresh(self, run, run_step):
        with tempfile.TemporaryDirectory() as root, \
                mock.patch.object(setup_and_refresh, "ENGINE", os.path.join(root, "engine")), \
                mock.patch.object(setup_and_refresh, "ENGINE_REFRESH_PENDING",
                                  os.path.join(root, "pending")):
            os.makedirs(os.path.join(setup_and_refresh.ENGINE, ".git"))
            run.side_effect = [
                mock.Mock(returncode=0, stdout="release\n"),
                mock.Mock(returncode=0, stdout=""),
                mock.Mock(returncode=0, stdout="same\n"),
                mock.Mock(returncode=0, stdout="same\n"),
            ]

            self.assertFalse(setup_and_refresh.sync_engine_checkout())

        run_step.assert_called_once()

    @mock.patch.object(setup_and_refresh, "run_step", return_value=0)
    @mock.patch.object(setup_and_refresh.subprocess, "run")
    def test_pending_engine_refresh_is_retried_after_an_unchanged_pull(self, run, _run_step):
        with tempfile.TemporaryDirectory() as root, \
                mock.patch.object(setup_and_refresh, "ENGINE", os.path.join(root, "engine")), \
                mock.patch.object(setup_and_refresh, "ENGINE_REFRESH_PENDING",
                                  os.path.join(root, "pending")):
            os.makedirs(os.path.join(setup_and_refresh.ENGINE, ".git"))
            with open(setup_and_refresh.ENGINE_REFRESH_PENDING, "w", encoding="ascii") as fh:
                fh.write("same\n")
            run.side_effect = [
                mock.Mock(returncode=0, stdout="release\n"),
                mock.Mock(returncode=0, stdout=""),
                mock.Mock(returncode=0, stdout="same\n"),
                mock.Mock(returncode=0, stdout="same\n"),
            ]

            self.assertTrue(setup_and_refresh.sync_engine_checkout())

    @mock.patch.object(setup_and_refresh, "run_step")
    @mock.patch.object(setup_and_refresh.subprocess, "run")
    def test_engine_feature_branch_is_not_switched_or_pulled(self, run, run_step):
        run.return_value = mock.Mock(returncode=0, stdout="feature/work\n")

        with tempfile.TemporaryDirectory() as engine, \
                mock.patch.object(setup_and_refresh, "ENGINE", engine):
            os.makedirs(os.path.join(engine, ".git"))
            self.assertFalse(setup_and_refresh.sync_engine_checkout())

        self.assertEqual(1, run.call_count)
        run_step.assert_not_called()

    @mock.patch.object(setup_and_refresh, "run_step")
    @mock.patch.object(setup_and_refresh.subprocess, "run")
    def test_engine_tracked_changes_are_not_pulled(self, run, run_step):
        run.side_effect = [
            mock.Mock(returncode=0, stdout="release\n"),
            mock.Mock(returncode=0, stdout=" M Engine/Source/Runtime/Engine/Foo.cpp\n"),
        ]

        with tempfile.TemporaryDirectory() as engine, \
                mock.patch.object(setup_and_refresh, "ENGINE", engine):
            os.makedirs(os.path.join(engine, ".git"))
            self.assertFalse(setup_and_refresh.sync_engine_checkout())

        run_step.assert_not_called()

    @mock.patch.object(setup_and_refresh, "run_step", return_value=1)
    @mock.patch.object(setup_and_refresh.subprocess, "run")
    def test_engine_pull_failure_keeps_current_tree(self, run, _run_step):
        run.side_effect = [
            mock.Mock(returncode=0, stdout="release\n"),
            mock.Mock(returncode=0, stdout=""),
            mock.Mock(returncode=0, stdout="old\n"),
        ]

        with tempfile.TemporaryDirectory() as engine, \
                mock.patch.object(setup_and_refresh, "ENGINE", engine):
            os.makedirs(os.path.join(engine, ".git"))
            self.assertFalse(setup_and_refresh.sync_engine_checkout())

    @mock.patch.object(setup_and_refresh, "run_step")
    @mock.patch.object(setup_and_refresh.subprocess, "run")
    def test_engine_detached_head_is_not_pulled(self, run, run_step):
        run.return_value = mock.Mock(returncode=0, stdout="")

        with tempfile.TemporaryDirectory() as engine, \
                mock.patch.object(setup_and_refresh, "ENGINE", engine):
            os.makedirs(os.path.join(engine, ".git"))
            self.assertFalse(setup_and_refresh.sync_engine_checkout())

        run_step.assert_not_called()

    @mock.patch.object(setup_and_refresh.subprocess, "run", side_effect=FileNotFoundError("git"))
    def test_missing_git_does_not_abort_refresh(self, _run):
        with tempfile.TemporaryDirectory() as engine, \
                mock.patch.object(setup_and_refresh, "ENGINE", engine):
            os.makedirs(os.path.join(engine, ".git"))
            self.assertFalse(setup_and_refresh.sync_engine_checkout())

    @mock.patch.object(setup_and_refresh.subprocess, "run")
    def test_missing_engine_git_metadata_does_not_run_git(self, run):
        with tempfile.TemporaryDirectory() as engine, \
                mock.patch.object(setup_and_refresh, "ENGINE", engine):
            self.assertFalse(setup_and_refresh.sync_engine_checkout())

        run.assert_not_called()


class SyncCheckoutsTests(unittest.TestCase):
    """Phase 1 never rewrites a working tree an open editor holds (issue #2721)."""

    def sync(self, *, editor_open, branch, status=""):
        def git(cmd, **_kwargs):
            out = {"branch": branch + "\n", "status": status}[cmd[1]]
            return mock.Mock(returncode=0, stdout=out)

        with mock.patch.object(setup_and_refresh.subprocess, "run", side_effect=git), \
                mock.patch.object(setup_and_refresh.cookless_pack, "_editor_holds_project",
                                  return_value=editor_open), \
                mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run_step, \
                mock.patch.object(setup_and_refresh, "sync_engine_checkout",
                                  return_value=True) as sync_engine, \
                mock.patch.object(setup_and_refresh, "log") as log:
            needed = setup_and_refresh.sync_checkouts()
        steps = [call.args[1] for call in run_step.call_args_list]
        messages = [call.args[0] for call in log.call_args_list]
        return needed, steps, sync_engine.called, messages

    def test_open_editor_skips_project_and_engine_sync(self):
        needed, steps, engine_synced, messages = self.sync(
            editor_open=True, branch="feat/restored-character-skin")
        self.assertFalse(needed)
        self.assertEqual([], steps)
        self.assertFalse(engine_synced)
        self.assertTrue(any("editor holds Mattekar.uproject" in m
                            and "feat/restored-character-skin" in m for m in messages))

    def test_closed_editor_switches_a_clean_branch_to_main_and_pulls(self):
        needed, steps, engine_synced, _messages = self.sync(
            editor_open=False, branch="feat/restored-character-skin")
        self.assertTrue(needed)
        self.assertEqual([["git", "checkout", "main"], ["git", "pull", "--ff-only"]], steps)
        self.assertTrue(engine_synced)

    def test_closed_editor_on_a_dirty_branch_pulls_without_switching(self):
        _needed, steps, engine_synced, _messages = self.sync(
            editor_open=False, branch="feat/wip", status=" M tools/x.py\n")
        self.assertEqual([["git", "pull", "--ff-only"]], steps)
        self.assertTrue(engine_synced)


class NightlyGuardTests(unittest.TestCase):
    def run_nightly(self, *, branch="main", status="", editor_probe=(False,), git_error=None):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary)
            engine = repo / "engine"
            (engine / ".git").mkdir(parents=True)

            def git(args, *, cwd, **_kwargs):
                if git_error is not None:
                    raise git_error
                if Path(cwd) == engine:
                    stdout = {"branch": "release", "status": "", "rev-parse": "abc"}[args[1]]
                    return mock.Mock(returncode=0, stdout=stdout)
                return mock.Mock(stdout={"branch": branch, "status": status}[args[1]])

            with mock.patch.object(setup_and_refresh, "REPO", str(repo)), \
                    mock.patch.object(setup_and_refresh, "ENGINE", str(engine)), \
                    mock.patch.object(sys, "argv", ["setup_and_refresh.py", "--nightly-log"]), \
                    mock.patch.object(setup_and_refresh, "_enable_breadcrumb") as breadcrumb, \
                    mock.patch.object(setup_and_refresh, "log") as log, \
                    mock.patch.object(setup_and_refresh, "dat_dir", return_value=str(repo / "dat")), \
                    mock.patch.object(setup_and_refresh, "check_prereqs", return_value=([], [])) as prereqs, \
                    mock.patch.object(setup_and_refresh, "bridge_dll_locked", return_value=False), \
                    mock.patch.object(setup_and_refresh, "find_msbuild", return_value=None), \
                    mock.patch.object(setup_and_refresh.subprocess, "run", side_effect=git), \
                    mock.patch.object(setup_and_refresh.cookless_pack, "_editor_holds_project",
                                      side_effect=editor_probe) as probe, \
                    mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run_step, \
                    mock.patch.object(setup_and_refresh, "fetch_music_bank") as fetch:
                self.assertEqual(setup_and_refresh.main(), 0)
                breadcrumb.assert_called_once_with(setup_and_refresh.NIGHTLY_LOG_NAME)
                self.assertTrue(all(call.kwargs == {"strict": True} for call in probe.call_args_list))
                fetch.assert_not_called()
                return (prereqs.called, [call.args[1] for call in run_step.call_args_list],
                        log.call_args.args[0])

    def test_nightly_skips_before_prerequisites_when_checkout_is_busy_or_unknown(self):
        probe_error = subprocess.TimeoutExpired("powershell", 25)
        git_error = subprocess.CalledProcessError(128, "git")
        for options, reason in (
            ({"editor_probe": (True,)}, "an editor holds"),
            ({"status": "?? local.txt\n"}, "local changes"),
            ({"branch": ""}, "a release may be in progress"),
            ({"branch": "release/beta-hotfix"}, "a release may be in progress"),
            ({"branch": "feature/work"}, "nightly requires main"),
            ({"editor_probe": (probe_error,)}, "could not confirm"),
            ({"git_error": git_error}, "could not confirm"),
        ):
            with self.subTest(options=options):
                prereqs, steps, message = self.run_nightly(**options)
                self.assertFalse(prereqs)
                self.assertEqual(steps, [])
                self.assertTrue(message.startswith("Nightly skipped:"))
                self.assertIn(reason, message)

    def test_nightly_rechecks_editor_before_each_pull(self):
        for editor_probe, expected_steps in (
            ((False, True), []),
            ((False, False, True), [["git", "pull", "--ff-only"]]),
        ):
            with self.subTest(editor_probe=editor_probe):
                prereqs, steps, message = self.run_nightly(editor_probe=editor_probe)
                self.assertTrue(prereqs)
                self.assertEqual(steps, expected_steps)
                self.assertIn("Nightly skipped: an editor holds", message)


class ShippingPrewarmTests(unittest.TestCase):
    def prewarm(self, *, editor_open=False, dirty=False, engine_behind=False):
        def git(args, *, cwd, **_kwargs):
            if args[1] == "status":
                stdout = " M file\n" if dirty and cwd == setup_and_refresh.REPO else ""
            elif args[1] == "branch":
                stdout = "main\n" if cwd == setup_and_refresh.REPO else "release\n"
            else:
                stdout = "abc\ndef\n" if engine_behind and cwd == setup_and_refresh.ENGINE else "abc\nabc\n"
            return mock.Mock(stdout=stdout)

        with mock.patch.object(setup_and_refresh.cookless_pack, "_editor_holds_project", return_value=editor_open), \
                mock.patch.object(setup_and_refresh.subprocess, "run", side_effect=git), \
                mock.patch.object(setup_and_refresh.run_ubt, "invocation", return_value=(["ubt"], {"UBA": "path"})) as ubt, \
                mock.patch.object(setup_and_refresh, "run_step", return_value=0) as run_step:
            setup_and_refresh.prewarm_shipping()
        return ubt, run_step

    def test_clean_synced_trees_run_only_the_release_build_targets(self):
        ubt, run_step = self.prewarm()
        arguments = [call.args[1] for call in ubt.call_args_list]
        remote_ini = f"-remoteini={os.path.dirname(setup_and_refresh.UPROJECT)}"
        self.assertEqual(arguments, [
            ["Mattekar", "Win64", "Shipping", f"-Project={setup_and_refresh.UPROJECT}", remote_ini, "-WaitMutex"],
            ["BootstrapPackagedGame", "Win64", "Shipping", "-WaitMutex"],
            ["CrashReportClient", "Win64", "Shipping", remote_ini, "-WaitMutex"],
        ])
        self.assertEqual([call.args[1] for call in run_step.call_args_list], [["ubt"]] * 3)
        self.assertTrue(all(call.kwargs["env"] == {"UBA": "path"} for call in run_step.call_args_list))

    def test_editor_or_unsynced_work_skips_compile(self):
        for mismatch in ({"editor_open": True}, {"dirty": True}, {"engine_behind": True}):
            with self.subTest(mismatch=mismatch):
                ubt, run_step = self.prewarm(**mismatch)
                ubt.assert_not_called()
                run_step.assert_not_called()

    def test_the_editor_probe_failing_or_timing_out_skips_prewarm(self):
        for failure in (subprocess.CalledProcessError(1, "powershell"), subprocess.TimeoutExpired("powershell", 25)):
            with self.subTest(failure=failure), \
                    mock.patch.object(setup_and_refresh.cookless_pack.subprocess, "run", side_effect=failure) as probe, \
                    mock.patch.object(setup_and_refresh.run_ubt, "invocation") as ubt:
                setup_and_refresh.prewarm_shipping()
            self.assertTrue(probe.call_args.kwargs["check"])
            ubt.assert_not_called()

    def test_best_effort_editor_probe_warns_and_proceeds_on_failure(self):
        failure = subprocess.CalledProcessError(1, "powershell")
        with mock.patch.object(setup_and_refresh.cookless_pack.subprocess, "run", side_effect=failure) as probe, \
                mock.patch("builtins.print") as warning:
            self.assertFalse(setup_and_refresh.cookless_pack._editor_holds_project())
        self.assertTrue(probe.call_args.kwargs["check"])
        self.assertIn("could not check for a running editor", warning.call_args.args[0])


if __name__ == "__main__":
    unittest.main()
