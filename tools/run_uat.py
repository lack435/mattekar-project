"""Run this checkout's AutomationTool with workspace-confined UBA state.

Arguments already parsed by Python are safely quoted for RunUAT.bat. Tokens
that Epic's batch file could reparse as cmd syntax are rejected instead of
handed to cmd.exe. Use this instead of invoking the engine batch file directly
so UBA never falls back to machine-global ProgramData. Runs sharing one engine
are serialized around UBT's shared environment-XmlConfig file.
"""

from __future__ import annotations

import os
from pathlib import Path
import subprocess
import sys
from typing import Mapping, Sequence

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import commit_charge  # noqa: E402
import uba_workspace  # noqa: E402
import ue_engine  # noqa: E402
import windows_batch  # noqa: E402


REPO = Path(__file__).resolve().parents[1]
_INTERNAL = "--mattekar-run-uat-worker"


def runuat_path(repo: os.PathLike[str] | str) -> Path:
    return (ue_engine.engine_root(repo) / "Engine" / "Build" / "BatchFiles"
            / "RunUAT.bat")


def invocation(repo: os.PathLike[str] | str, args: Sequence[str],
               runuat: os.PathLike[str] | str | None = None,
               base_environment: Mapping[str, str] | None = None
               ) -> tuple[list[str], dict[str, str]]:
    """Build the command and environment shared by CLI and Python callers."""
    repo_path = Path(os.path.abspath(repo))
    batch = (Path(os.path.abspath(runuat)) if runuat is not None
             else runuat_path(repo_path))
    if not batch.is_file():
        raise FileNotFoundError(f"batch file not found at {batch}")
    env = uba_workspace.environment(repo_path, base_environment)
    # UAT forwards -ubtargs verbatim. A nested -UBARootDir has UBT command-line
    # precedence over the authoritative environment XmlConfig, so reject every
    # spelling instead of letting a caller escape checkout confinement.
    if any("-ubarootdir" in str(arg).lower() for arg in args):
        raise ValueError("run_uat owns UBT RootDir; do not override it")
    worker = Path(__file__).resolve()
    return [sys.executable, str(worker), _INTERNAL, str(repo_path), str(batch),
            *map(str, args)], env


def _run_batch(repo: Path, batch: Path, args: Sequence[str]) -> int:
    env = uba_workspace.environment(repo)
    if any("-ubarootdir" in str(arg).lower() for arg in args):
        raise ValueError("run_uat owns UBT RootDir; do not override it")
    command = windows_batch.command(batch, args, env)
    uba_root = Path(env["UBA_ROOT"])
    uba_root.mkdir(parents=True, exist_ok=True)
    print(f"[uat] UBA_ROOT={uba_root}", flush=True)
    commit_charge.warn()
    engine = batch.parents[3]
    with ue_engine.config_lock(engine):
        return subprocess.run(command, cwd=repo, env=env,
                              check=False).returncode


def run(args: Sequence[str], repo: os.PathLike[str] | str = REPO,
        runuat: os.PathLike[str] | str | None = None) -> int:
    command, env = invocation(repo, args, runuat=runuat)
    uba_root = Path(env["UBA_ROOT"])
    uba_root.mkdir(parents=True, exist_ok=True)
    return subprocess.run(command, cwd=os.path.abspath(repo), env=env,
                          check=False).returncode


def main(argv: Sequence[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    if args and args[0] == _INTERNAL:
        if len(args) < 3:
            print("run_uat: malformed internal invocation", file=sys.stderr)
            return 2
        try:
            return _run_batch(Path(args[1]), Path(args[2]), args[3:])
        except (OSError, ValueError) as exc:
            print(f"run_uat: {exc}", file=sys.stderr)
            return 2
    if not args:
        print("usage: py tools/run_uat.py <RunUAT arguments...>", file=sys.stderr)
        return 2
    try:
        return run(args)
    except (OSError, ValueError) as exc:
        print(f"run_uat: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
