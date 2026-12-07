"""Portable UBA-root and RunUAT launcher contracts."""

import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from tools import (build_engine, run_uat, run_ubt, uba_workspace, ue_engine,
                   windows_batch)


class UbaWorkspaceTests(unittest.TestCase):
    def test_root_is_absolute_checkout_owned_and_machine_independent(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp) / "checkout"
            expected = repo / "ue" / "Saved" / "UnrealBuildAccelerator"
            self.assertEqual(uba_workspace.root(repo), expected)
            self.assertTrue(uba_workspace.root(repo).is_absolute())

    def test_environment_overrides_a_machine_global_root(self):
        with tempfile.TemporaryDirectory() as temp:
            env = uba_workspace.environment(temp, {
                "PATH": "test-path",
                "UBA_ROOT": r"D:\ProgramData\Epic\UnrealBuildAccelerator",
                uba_workspace.XML_ROOT_ENV:
                    r"D:\ProgramData\Epic\UnrealBuildAccelerator",
                "uba_root": r"E:\other-global-root",
                "unrealbuildtool_unrealbuildaccelerator__rootdir":
                    r"E:\other-global-root",
            })
            self.assertEqual(env["PATH"], "test-path")
            self.assertEqual(env["UBA_ROOT"], str(uba_workspace.root(temp)))
            self.assertEqual(env[uba_workspace.XML_ROOT_ENV],
                             str(uba_workspace.root(temp)))
            self.assertNotIn("uba_root", env)
            self.assertNotIn(
                "unrealbuildtool_unrealbuildaccelerator__rootdir", env)

    def test_uat_invocation_uses_checkout_root_and_preserves_arguments(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            batch = run_uat.runuat_path(repo)
            batch.parent.mkdir(parents=True)
            batch.write_text("@echo off\n", encoding="ascii")
            command, env = run_uat.invocation(
                repo, ["-NoCompile", "BuildCookRun", "-project=project with spaces"],
                base_environment={"PATH": "test-path"})
            self.assertEqual(
                command,
                [run_uat.sys.executable, str(Path(run_uat.__file__).resolve()),
                 run_uat._INTERNAL, str(repo), str(batch), "-NoCompile",
                 "BuildCookRun", "-project=project with spaces"])
            self.assertEqual(env["UBA_ROOT"], str(uba_workspace.root(repo)))
            self.assertEqual(env[uba_workspace.XML_ROOT_ENV],
                             str(uba_workspace.root(repo)))

    def test_ubt_invocation_forces_command_line_root(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            batch = run_ubt.runubt_path(repo)
            batch.parent.mkdir(parents=True)
            batch.write_text("@echo off\n", encoding="ascii")
            command, env = run_ubt.invocation(repo, ["-Help"])
            self.assertEqual(
                command,
                [run_ubt.sys.executable, str(Path(run_ubt.__file__).resolve()),
                 run_ubt._INTERNAL, str(repo), str(batch), "-Help"])
            self.assertEqual(env[uba_workspace.XML_ROOT_ENV],
                             str(uba_workspace.root(repo)))
            completed = mock.Mock(returncode=0)
            with (mock.patch.object(run_ubt.windows_batch, "command",
                                    return_value="safe-command") as build,
                  mock.patch.object(run_ubt.subprocess, "run",
                                    return_value=completed)):
                self.assertEqual(run_ubt._run_batch(repo, batch, ["-Help"]), 0)
            self.assertIn(uba_workspace.command_argument(repo), build.call_args.args[1])
            with self.assertRaises(ValueError):
                run_ubt.invocation(repo, [r"-UBARootDir=C:\ProgramData"])

    def test_uat_invocation_rejects_nested_ubt_root_override(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            batch = run_uat.runuat_path(repo)
            batch.parent.mkdir(parents=True)
            batch.write_text("@echo off\n", encoding="ascii")
            with self.assertRaises(ValueError):
                run_uat.invocation(
                    repo, ["BuildCookRun", "-ubtargs=-NoUBA "
                           r"-UBARootDir=C:\ProgramData"])

    def test_runner_creates_root_and_forwards_exit_code(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            batch = run_uat.runuat_path(repo)
            batch.parent.mkdir(parents=True)
            batch.write_text("@echo off\n", encoding="ascii")
            completed = mock.Mock(returncode=7)
            with mock.patch.object(run_uat.subprocess, "run", return_value=completed) as call:
                self.assertEqual(run_uat.run(["BuildCookRun"], repo=repo), 7)
            self.assertTrue(uba_workspace.root(repo).is_dir())
            self.assertEqual(call.call_args.kwargs["env"]["UBA_ROOT"],
                             str(uba_workspace.root(repo)))

    @unittest.skipUnless(os.name == "nt", "RunUAT is a Windows batch launcher")
    def test_real_batch_invocation_survives_epic_style_reparse(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp) / "checkout spaces"
            batch = run_uat.runuat_path(repo)
            batch.parent.mkdir(parents=True)
            expected_root = uba_workspace.root(repo)
            batch.write_text(
                "@echo off\n"
                "setlocal EnableDelayedExpansion\n"
                "set ARGUMENT=%1\n"
                "set ARGUMENT=%ARGUMENT:\"=%\n"
                f'if not "%UBA_ROOT%"=="{expected_root}" exit /b 8\n'
                'if not "%ARGUMENT%"=="argument with spaces" exit /b 9\n'
                'if not "%~2"=="-ddc=(ZenLocal(Sandbox=AcRunA1))" exit /b 10\n'
                "echo BATCH_OK\n"
                "exit /b 0\n",
                encoding="ascii")
            command, env = run_uat.invocation(
                repo, ["argument with spaces", "-ddc=(ZenLocal(Sandbox=AcRunA1))"])
            result = run_uat.subprocess.run(
                command, cwd=repo, env=env, text=True, encoding="utf-8",
                stdout=run_uat.subprocess.PIPE, stderr=run_uat.subprocess.STDOUT,
                check=False)
            self.assertEqual(result.returncode, 0, result.stdout)
            self.assertIn("BATCH_OK", result.stdout)
            self.assertNotIn("Microsoft Windows", result.stdout)

    @unittest.skipUnless(os.name == "nt", "named mutex is a Windows boundary")
    def test_uat_and_ubt_workers_sharing_an_engine_are_serialized(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            batch = (root / "shared-engine" / "Engine" / "Build" / "BatchFiles"
                     / "RunUAT.bat")
            batch.parent.mkdir(parents=True)
            log = root / "order.log"
            batch.write_text(
                "@echo off\n"
                'echo %~1-start>>"%~2"\n'
                "ping 127.0.0.1 -n 2 >nul\n"
                'echo %~1-end>>"%~2"\n',
                encoding="ascii")
            repos = [root / "worktree-one", root / "worktree-two"]
            for repo in repos:
                repo.mkdir()
            first, first_env = run_uat.invocation(
                repos[0], ["one", str(log)], runuat=batch)
            second, second_env = run_ubt.invocation(
                repos[1], ["two", str(log)], runubt=batch)
            processes = [
                run_uat.subprocess.Popen(first, cwd=repos[0], env=first_env),
                run_uat.subprocess.Popen(second, cwd=repos[1], env=second_env),
            ]
            self.assertEqual([process.wait(timeout=15) for process in processes], [0, 0])
            lines = log.read_text(encoding="ascii").splitlines()
            self.assertIn(lines, (["one-start", "one-end", "two-start", "two-end"],
                                  ["two-start", "two-end", "one-start", "one-end"]))

    def test_batch_launcher_rejects_reparsed_cmd_syntax(self):
        with tempfile.TemporaryDirectory() as temp:
            batch = Path(temp) / "probe.bat"
            batch.write_text("@echo off\n", encoding="ascii")
            unsafe = ["%PATH%", "!PATH!", "a&ver", "a|ver", "a<input",
                      "a>output", "a^&ver", '-ExecCmds="quit"']
            for argument in unsafe:
                with self.subTest(argument=argument), self.assertRaises(ValueError):
                    windows_batch.command(batch, [argument])
            unsafe_batch = Path(temp) / "probe & ver.bat"
            unsafe_batch.write_text("@echo off\n", encoding="ascii")
            with self.assertRaises(ValueError):
                windows_batch.command(unsafe_batch, ["-Help"])

    def test_worktree_resolves_primary_engine_but_keeps_its_own_uba_root(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            primary = root / "primary"
            worktree = root / "worktree"
            worktree.mkdir()
            batch = (primary / "engine" / "Engine" / "Build" / "BatchFiles"
                     / "RunUAT.bat")
            batch.parent.mkdir(parents=True)
            batch.write_text("@echo off\n", encoding="ascii")
            git_result = mock.Mock(returncode=0, stdout=str(primary / ".git"))
            with mock.patch.object(ue_engine.subprocess, "run", return_value=git_result):
                self.assertEqual(run_uat.runuat_path(worktree), batch)
                command, env = run_uat.invocation(worktree, ["-Help"])
            self.assertIn(str(batch), command)
            self.assertEqual(env["UBA_ROOT"], str(uba_workspace.root(worktree)))

    def test_uba_root_rejects_a_reparse_component(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            saved = repo / "ue" / "Saved"
            saved.mkdir(parents=True)
            original = uba_workspace._is_reparse
            with mock.patch.object(
                    uba_workspace, "_is_reparse",
                    side_effect=lambda path: path == saved or original(path)):
                with self.assertRaises(ValueError):
                    uba_workspace.root(repo)

    def test_uba_root_rejects_a_reparse_checkout(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            with mock.patch.object(
                    uba_workspace, "_is_reparse",
                    side_effect=lambda path: path == repo):
                with self.assertRaises(ValueError):
                    uba_workspace.root(repo)

    def test_engine_builds_pass_the_checkout_root_to_ubt(self):
        with mock.patch.object(build_engine.run_ubt, "run", return_value=0) as run:
            build_engine.build_editor("DebugGame")
        self.assertEqual(run.call_args.args[0][:3],
                         ["MattekarEditor", "Win64", "DebugGame"])
        self.assertEqual(run.call_args.kwargs["repo"], build_engine.p.REPO)

        with mock.patch.object(build_engine.run_ubt, "run", return_value=0) as run:
            self.assertEqual(build_engine.build_program_tools(), [])
        self.assertEqual(run.call_count, len(build_engine.PROGRAM_TOOLS))
        self.assertTrue(all(call.kwargs["repo"] == build_engine.p.REPO
                            for call in run.call_args_list))
        self.assertTrue(all("runubt" not in call.kwargs
                            for call in run.call_args_list))

    def test_generate_project_batch_uses_authoritative_uba_environment(self):
        with tempfile.TemporaryDirectory() as temp:
            batch = Path(temp) / "GenerateProjectFiles.bat"
            batch.write_text("@echo off\n", encoding="ascii")
            completed = mock.Mock(returncode=0)
            # This batch is mocked; its configuration lock belongs to this fixture too.
            with (mock.patch.object(build_engine.p, "ENGINE", Path(temp) / "engine"),
                  mock.patch.object(build_engine.subprocess, "run", return_value=completed) as call):
                self.assertEqual(build_engine._run_bat(batch), 0)
            env = call.call_args.kwargs["env"]
            self.assertEqual(env["UBA_ROOT"],
                             str(uba_workspace.root(build_engine.p.REPO)))
            self.assertEqual(env[uba_workspace.XML_ROOT_ENV], env["UBA_ROOT"])


class FsrBinariesGateTests(unittest.TestCase):
    """#2048: a -project checkout without the gitignored FSR signed DLLs stops before UBT."""

    def _checkout(self, temp: str, with_loader: bool) -> Path:
        checkout = Path(temp) / "worktree"
        signedbin = (checkout / "ue" / "Plugins" / "third_party" / "AMD" / "FSR" / "Source"
                     / "fidelityfx-sdk" / "Kits" / "FidelityFX" / "signedbin")
        signedbin.mkdir(parents=True)
        (checkout / "ue" / "Mattekar.uproject").write_text("{}", encoding="ascii")
        if with_loader:
            (signedbin / "amd_fidelityfx_loader_dx12.lib").write_bytes(b"!<arch>")
        return checkout

    def test_missing_loader_names_the_fetch_command(self):
        with tempfile.TemporaryDirectory() as temp:
            checkout = self._checkout(temp, with_loader=False)
            project = checkout / "ue" / "Mattekar.uproject"
            with self.assertRaises(FileNotFoundError) as caught:
                run_ubt.check_fsr_binaries(
                    ["MattekarEditor", "Win64", "DebugGame", f'-project="{project}"'])
            self.assertIn("fetch-fsr", str(caught.exception))
            self.assertIn(str(checkout / "tools" / "third_party_plugins.py"),
                          str(caught.exception))

    def test_installed_loader_or_no_project_builds(self):
        with tempfile.TemporaryDirectory() as temp:
            project = self._checkout(temp, with_loader=True) / "ue" / "Mattekar.uproject"
            run_ubt.check_fsr_binaries(["MattekarEditor", f"-Project={project}"])
        run_ubt.check_fsr_binaries(["ShaderCompileWorker", "Win64", "Development"])


if __name__ == "__main__":
    unittest.main()
