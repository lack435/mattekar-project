"""Build the UE engine fork + editor + Program tools, the standard way (ADR 0009).

Encodes the lessons from a live fresh-machine build so the process is correct by
construction:

  * GitDependencies.exe is called DIRECTLY, not via Setup.bat -- Setup.bat drops into
    `pause` on a download error and wedges headless. The .git/ue-gitdeps cache makes
    this resumable; hardy flags ride out transient TLS errors.
  * Only the machine-local ENGINE-scope BuildConfiguration.xml is written. The
    PROJECT-scope file (ue/Saved/UnrealBuildTool/BuildConfiguration.xml) is CHECKED IN
     (SourceFileWorkingSet Provider=None and WindowsPlatform CompilerVersion=Latest) and must never be touched by tooling.
  * The editor's runtime Program tools are built explicitly -- RunUBT MattekarEditor does NOT
    build them, and building the whole UE5.sln fails on test targets (AutoRTFM etc.).

Usable as a script (`py tools/build_engine.py`) or imported (`build()`), and invoked
by the unreal-mcp `build_engine` tool.
"""

import argparse
import os
import subprocess
import sys
import uuid

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _provision as p  # noqa: E402
import run_ubt  # noqa: E402
import uba_workspace  # noqa: E402
import ue_engine  # noqa: E402
import windows_batch  # noqa: E402

ENGINE_REPO = "lack435/UnrealEngine"
ENGINE_BRANCH = "release"
ENGINE_BUILDS_KEY = r"Software\Epic Games\Unreal Engine\Builds"  # under HKCU

# Editor target config (repo default). Program tools are always Development -- that is
# the config the editor resolves at runtime (e.g. ShaderCompileWorker.exe, no suffix).
EDITOR_CONFIG = "Development"
PROGRAM_TOOLS = [
    "ShaderCompileWorker",     # runtime shader compilation (else the editor cannot render)
    "InterchangeWorker",       # asset import worker (datpipe/nightly glTF import)
    "UnrealLightmass",         # static lighting build
    "CrashReportClientEditor",
    "EpicWebHelper",           # web-widget helper
    "UnrealPak",               # cook/package
    "LiveCodingConsole",       # Live Coding compile server; carries the fork's -NoAutoShow (#1684)
]

# Machine-local config for engine-only builds (no -project): disable adaptive unity,
# UBA detouring and git working-set probes, and select the latest supported compiler.
# UE 5.8 still uses the UBA executor when bAllowUBAExecutor=false.
ENGINE_BUILDCONFIG = """<?xml version="1.0" encoding="utf-8"?>
<Configuration xmlns="https://www.unrealengine.com/BuildConfiguration">
  <BuildConfiguration>
    <bUseAdaptiveUnityBuild>false</bUseAdaptiveUnityBuild>
    <bAllowUBAExecutor>false</bAllowUBAExecutor>
  </BuildConfiguration>
  <SourceFileWorkingSet>
    <Provider>None</Provider>
  </SourceFileWorkingSet>
  <WindowsPlatform>
    <CompilerVersion>Latest</CompilerVersion>
  </WindowsPlatform>
</Configuration>
"""


def _run_bat(bat, *args, check=True):
    # UE ships .bat entry points; use the shared quoting boundary so a checkout
    # path cannot become cmd.exe syntax. GenerateProjectFiles invokes UBT, so
    # give indirect batch paths the same authoritative UBA configuration.
    env = uba_workspace.environment(p.REPO)
    command = windows_batch.command(bat, args, env)
    p.log("run: " + command)
    with ue_engine.config_lock(p.ENGINE):
        result = subprocess.run(command, env=env, check=False)
    if check and result.returncode != 0:
        raise RuntimeError(f"command failed ({result.returncode}): {bat}")
    return result.returncode


def editor_exe(config):
    """Path to the built editor for `config`. Development has no suffix; every other
    config (DebugGame, Debug, ...) uses -Win64-<config>."""
    suffix = "" if config == "Development" else f"-Win64-{config}"
    return os.path.join(p.ENGINE, "Engine", "Binaries", "Win64", f"UnrealEditor{suffix}.exe")


def clone_engine():
    if os.path.exists(os.path.join(p.ENGINE, "Setup.bat")):
        p.log("engine: already cloned, skipping")
        return
    if p.which("gh"):
        p.run(["gh", "repo", "clone", ENGINE_REPO, p.ENGINE, "--", "-b", ENGINE_BRANCH])
    else:
        p.ensure_clone(f"https://github.com/{ENGINE_REPO}.git", p.ENGINE,
                       branch=ENGINE_BRANCH)


def configure_engine_git():
    """Turn on core.fscache in the engine checkout's own git config. Git for Windows sets it only in
    its system config, which the cross-review server ignores when it checks nested repositories;
    without it `git status` on this tree takes ~6.5 s, past the server's 3 s probe, and every review
    then warns that engine/'s changes could not be determined."""
    if os.path.isdir(os.path.join(p.ENGINE, ".git")):
        p.run(["git", "-C", p.ENGINE, "config", "core.fscache", "true"])


def sync_dependencies():
    if not os.path.exists(p.GITDEPS):
        p.die(f"GitDependencies.exe not found at {p.GITDEPS} (bad/incomplete clone?)")
    # Direct call (not Setup.bat) + resilient flags; resumes from .git/ue-gitdeps.
    p.run([p.GITDEPS, "--threads=4", "--max-retries=20",
           "--http-timeout-multiplier=3"], cwd=p.ENGINE)


def register_engine():
    """List this source engine among the user's Unreal builds, as UnrealVersionSelector /register does.

    That program also checks the Unreal file associations, and waits for a click when they do not
    verify (#9730), so it is not run: -project builds need no file association."""
    if os.name != "nt":
        return
    import winreg

    engine = os.path.abspath(p.ENGINE)
    with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, ENGINE_BUILDS_KEY, 0,
                            winreg.KEY_READ | winreg.KEY_WRITE) as key:
        for index in range(winreg.QueryInfoKey(key)[1]):
            path = winreg.EnumValue(key, index)[1]
            if isinstance(path, str) and os.path.normcase(os.path.normpath(path)) == os.path.normcase(engine):
                p.log("engine already registered")
                return
        winreg.SetValueEx(key, "{" + str(uuid.uuid4()).upper() + "}", 0, winreg.REG_SZ, engine.replace("\\", "/"))
    p.log("registered the engine for this user")


def write_engine_scope_config():
    d = os.path.join(p.ENGINE, "Engine", "Saved", "UnrealBuildTool")
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "BuildConfiguration.xml"), "w", encoding="utf-8") as f:
        f.write(ENGINE_BUILDCONFIG)
    p.log("wrote engine-scope BuildConfiguration.xml (project-scope left untouched)")


def build_editor(config=EDITOR_CONFIG):
    args = ["MattekarEditor", "Win64", config, f"-project={p.UPROJECT}", "-WaitMutex"]
    if run_ubt.run(args, repo=p.REPO) != 0:
        raise RuntimeError("MattekarEditor build failed")


def build_program_tools():
    """Build the curated editor Program tools (Win64 Development). Continues past a
    failing target and reports a summary -- one flaky tool should not sink the build."""
    failed = []
    for t in PROGRAM_TOOLS:
        p.log(f"program tool: {t} (Win64 Development)")
        rc = run_ubt.run([t, "Win64", "Development", "-WaitMutex"], repo=p.REPO)
        if rc != 0:
            failed.append(t)
    if failed:
        p.warn("program tools failed: " + ", ".join(failed))
    return failed


def verify(config=EDITOR_CONFIG):
    editor = editor_exe(config)
    missing = [x for x in (editor, p.SCW_EXE) if not os.path.exists(x)]
    if missing:
        p.die("build finished but required binaries are missing:\n  " +
              "\n  ".join(missing))
    p.log("engine build verified: editor + ShaderCompileWorker present")


def build(config=EDITOR_CONFIG, skip_clone=False, tools_only=False):
    """Full standard engine build. Returns list of failed program tools (empty = clean)."""
    if tools_only:
        return build_program_tools()
    if not skip_clone:
        clone_engine()
    configure_engine_git()
    sync_dependencies()
    register_engine()
    _run_bat(p.GENPROJ)
    write_engine_scope_config()
    build_editor(config)
    failed = build_program_tools()
    verify(config)
    p.log("ENGINE BUILD OK" + (f" (program tools failed: {failed})" if failed else ""))
    return failed


def main():
    ap = argparse.ArgumentParser(description="Build the UE engine fork + editor + Program tools.")
    ap.add_argument("--config", default=EDITOR_CONFIG, help="editor config (default Development)")
    ap.add_argument("--skip-clone", action="store_true", help="assume engine/ already cloned")
    ap.add_argument("--tools-only", action="store_true",
                    help="only (re)build the Program tool set, nothing else")
    args = ap.parse_args()
    try:
        failed = build(config=args.config, skip_clone=args.skip_clone,
                       tools_only=args.tools_only)
    except (OSError, RuntimeError, ValueError) as e:
        p.die(str(e), code=1)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
