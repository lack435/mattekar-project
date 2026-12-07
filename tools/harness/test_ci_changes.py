"""Behavioral coverage for expensive-job selection and complete compare ranges."""
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import urllib.error

from tools import ci_changes
from tools.harness import slow_tests


class SelectionTests(unittest.TestCase):
    def test_docs_do_not_use_windows_runners(self):
        self.assertFalse(any(ci_changes.select_jobs([
            "docs/adr/0030-biome-dressing-foliage-and-scenery-response.md",
            "tools/biome/README.md", "AGENTS.md",
        ]).values()))

    def test_unrelated_work_does_not_bake_biomes(self):
        for path in ("bridge/src/input.cpp", "wizard/MainWindow.xaml.cs",
                     "stack/stack_tools.py", "ue/Plugins/AcBridge/Private/AcChat.cpp",
                     "tools/player_release.py", "tools/check_ascii.py",
                     "tools/make_brand_assets.py"):
            with self.subTest(path=path):
                jobs = ci_changes.select_jobs([path])
                self.assertTrue(jobs["windows"])
                self.assertFalse(jobs["biome"])

    def test_bake_inputs_and_shared_dependencies_select_bakes(self):
        for path in ("tools/biome/production_dressing_v1.py",
                     "tools/biome/data/profiles_v1.json",
                     "tools/water/_contracts_codec.py", "tools/rendition/catalog_v1.py",
                     "tools/terrain_conformance/terrain_model.py", "ue/Tools/manifest_io.py",
                     "tools/harness/slow_tests.py", "tools/harness/test_desert_corner_v1.py",
                     "tools/harness/biome_production_fixtures.py",
                     "tests/biome/p0/contracts_v1/contract_manifest_v1.json",
                     "tests/water/p0/contracts_v1/contract_manifest_v1.json",
                     "tests/water/p0/contracts_v1/water_masks.acwm",
                     "ue/SourceArt/Mattekar/Rendition/Biome/R3/plant.mesh.json",
                     "datpipe/BiomeProductionSource.cs"):
            with self.subTest(path=path):
                self.assertTrue(ci_changes.select_jobs([path])["biome"])

    def test_workflow_and_selector_changes_exercise_the_gates(self):
        for path in (".github/workflows/ci.yml", "tools/ci_changes.py"):
            self.assertTrue(all(ci_changes.select_jobs([path]).values()))

    def test_existing_asset_gates_follow_their_code(self):
        self.assertTrue(ci_changes.select_jobs(["datpipe/TerrainExporter.cs"])["terrain"])
        self.assertTrue(ci_changes.select_jobs(["datpipe/Exporter.Skeletal.cs"])["activation"])
        self.assertFalse(ci_changes.select_jobs(["tests/terrain/README.md"])["terrain"])

    def gates(self, *, comparison=None, error=None, base="a" * 40, pull_request=True,
              runs=None, merge_commit="", commits=None, artifacts=(), pr_runs=None):
        """Run the CLI against canned GitHub responses and return the gates it wrote.

        With `runs` (the workflow-runs listing), it runs as a push that tests main's tip
        (`TIP`) and diffs from main's last successful run instead of `base`. `commits` maps
        a sha to its git/commits answer, `artifacts` lists the tested-tree records found and
        `pr_runs` maps a run id to its run. The commit it tells downstream jobs to check out
        lands in `self.checkout`; the other non-gate outputs land in `self.outputs`.
        """
        def github(path, _token):
            if path.endswith("/git/ref/heads/main"):
                return {"object": {"sha": self.TIP}}
            if "/git/commits/" in path:
                return (commits or {})[path.rsplit("/", 1)[1]]
            if "/actions/artifacts?name=" in path:
                self.artifact_query = path
                return {"artifacts": list(artifacts)}
            if "/actions/runs/" in path:
                return pr_runs[int(path.rsplit("/", 1)[1])]
            self.assertIn("ci.yml/runs?branch=main&event=push&status=success", path)
            return {"workflow_runs": runs}

        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "outputs"
            argv = ["ci_changes", "--repository", "owner/repo",
                    "--head", "b" * 40, "--output", str(output)]
            argv += ["--since-last-success", "ci.yml"] if runs is not None else ["--base", base]
            if pull_request:
                argv.append("--pull-request")
            if merge_commit:
                argv += ["--merge-commit", merge_commit]
            with patch("sys.argv", argv), patch.dict(os.environ, {"GITHUB_TOKEN": "t"}), \
                    patch.object(ci_changes, "github_get", side_effect=github), \
                    patch.object(ci_changes, "compare", return_value=comparison,
                                 side_effect=error) as compare:
                self.assertEqual(ci_changes.main(), 0)
            values = dict(line.split("=") for line in output.read_text().splitlines())
            self.checkout = values.pop("sha")
            self.outputs = {name: values.pop(name) for name in ("telemetry", "tested", "record")}
            return {name: value == "true" for name, value in values.items()}, compare

    TIP = "d" * 40
    GREEN = "c" * 40
    TREE = "e" * 40

    def tested_push(self, *, parents=None, run=None, files=("bridge/src/input.cpp",)):
        """A push of TIP whose last green run is at GREEN, with one tested-tree record."""
        pr_run = {"event": "pull_request", "conclusion": "success",
                  "path": ".github/workflows/ci.yml",
                  "head_repository": {"full_name": "owner/repo"}}
        pr_run.update(run or {})
        tip = {"tree": {"sha": self.TREE},
               "parents": [{"sha": sha} for sha in (parents or [self.GREEN])]}
        return self.gates(pull_request=False, runs=[{"head_sha": self.GREEN}],
                          comparison={"status": "ahead",
                                      "files": [{"filename": name} for name in files]},
                          commits={self.TIP: tip},
                          artifacts=[{"workflow_run": {"id": 7}}], pr_runs={7: pr_run})

    def test_a_pull_request_records_the_tree_it_tests_on_its_base(self):
        merge = {"tree": {"sha": self.TREE},
                 "parents": [{"sha": self.GREEN}, {"sha": "f" * 40}]}
        self.gates(comparison={"status": "ahead", "files": [{"filename": "README.md"}]},
                   merge_commit="9" * 40, commits={"9" * 40: merge})
        self.assertEqual(self.outputs["record"],
                         ci_changes.tested_record_name(self.TREE, self.GREEN))

    def test_a_push_a_pull_request_already_tested_skips_the_gates(self):
        gates, _compare = self.tested_push(files=(".github/workflows/ci.yml",))
        self.assertFalse(any(gates.values()))
        self.assertEqual(self.outputs["tested"], "true")
        # The push-only telemetry never ran on the PR, so it still runs.
        self.assertEqual(self.outputs["telemetry"], "true")
        self.assertTrue(self.artifact_query.endswith(
            "name=" + ci_changes.tested_record_name(self.TREE, self.GREEN) + "&per_page=100"))

    def test_a_push_on_top_of_an_untested_merge_runs_the_gates(self):
        # A cancelled push run sits between the last green run and this tip: no PR run saw
        # the combination, so the record does not count.
        gates, _compare = self.tested_push(parents=["8" * 40])
        self.assertTrue(gates["windows"])
        self.assertEqual(self.outputs["tested"], "false")

    def test_only_a_passing_run_from_this_repository_vouches_for_a_tree(self):
        for run in ({"conclusion": "failure"},
                    {"head_repository": {"full_name": "someone/fork"}},
                    {"path": ".github/workflows/public-ci.yml"}):
            with self.subTest(run=run):
                gates, _compare = self.tested_push(run=run)
                self.assertTrue(gates["windows"])
                self.assertEqual(self.outputs["tested"], "false")

    def test_missing_base_runs_all_gates_without_asking_github(self):
        gates, compare = self.gates(base="0" * 40)
        self.assertTrue(all(gates.values()))
        compare.assert_not_called()

    def test_a_renamed_dependency_selects_its_gate_by_either_path(self):
        # A PR that moved a bake input out of tools/biome/ and touched only docs otherwise.
        gates, _compare = self.gates(comparison={"status": "diverged", "files": [
            {"filename": "recipe.py", "previous_filename": "tools/biome/recipe.py"},
            {"filename": "README.md"}]})
        self.assertTrue(gates["biome"])
        self.assertFalse(gates["terrain"])

    def test_a_push_that_is_not_a_fast_forward_runs_all_gates(self):
        gates, _compare = self.gates(pull_request=False, comparison={
            "status": "diverged", "files": [{"filename": "README.md"}]})
        self.assertTrue(all(gates.values()))
        gates, _compare = self.gates(pull_request=False, comparison={
            "status": "ahead", "files": [{"filename": "README.md"}]})
        self.assertFalse(any(gates.values()))

    def test_a_push_tests_mains_tip_from_the_last_successful_run(self):
        # A superseded run carried a bake input; the range from the last green run to main's
        # tip still selects its gate. The tip, not this run's own push ("b"), is what every
        # job checks out, so an older push's run that cancelled a newer one still tests it.
        gates, compare = self.gates(pull_request=False, runs=[{"head_sha": "c" * 40}],
                                    comparison={"status": "ahead", "files": [
                                        {"filename": "tools/biome/recipe.py"}]})
        self.assertEqual(compare.call_args.args[1:3], ("c" * 40, self.TIP))
        self.assertEqual(self.checkout, self.TIP)
        self.assertTrue(gates["biome"])

    def test_a_push_with_no_successful_run_still_tests_the_tip_with_all_gates(self):
        gates, compare = self.gates(pull_request=False, runs=[])
        self.assertTrue(all(gates.values()))
        self.assertEqual(self.checkout, self.TIP)
        compare.assert_not_called()

    def test_a_pull_request_keeps_its_own_merge_commit(self):
        self.gates(comparison={"status": "ahead", "files": [{"filename": "README.md"}]})
        self.assertEqual(self.checkout, "")

    def test_a_possibly_truncated_file_list_runs_all_gates(self):
        files = [{"filename": f"docs/{index}.md"} for index in range(ci_changes.COMPARE_FILE_LIMIT)]
        gates, _compare = self.gates(comparison={"status": "ahead", "files": files})
        self.assertTrue(all(gates.values()))

    def test_an_unreachable_api_runs_all_gates(self):
        gates, _compare = self.gates(error=urllib.error.URLError("offline"))
        self.assertTrue(all(gates.values()))


class IntegrationSelectionTests(unittest.TestCase):
    def test_only_marked_cases_run_and_failures_propagate(self):
        calls = []
        with patch.dict(os.environ, {"MATTEKAR_SLOW_TESTS": "1"}):
            class Cases(unittest.TestCase):
                def test_portable(self):
                    calls.append("portable")

                @slow_tests.slow
                def test_bake(self):
                    calls.append("bake")
                    self.fail("regression")

        suite = unittest.TestSuite([unittest.defaultTestLoader.loadTestsFromTestCase(Cases)])
        selected = unittest.TestSuite(slow_tests.integration_tests(suite))
        result = unittest.TestResult()
        selected.run(result)
        self.assertEqual(calls, ["bake"])
        self.assertEqual(len(result.failures), 1)
        self.assertFalse(result.wasSuccessful())


if __name__ == "__main__":
    unittest.main()
