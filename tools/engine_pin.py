"""The oldest engine-fork commit main's content and code need, and a check that engine/ has it.

Content can depend on an engine-fork patch with no error when it is missing: an older engine
ignores an unknown cvar and renders the content wrong (#8431, where fork #45's
r.Translucency.AfterMotionBlur.Display was missing and additive surfaces drew through walls).
Raise MINIMUM_ENGINE_COMMIT in the same PR that starts to depend on a newer fork patch.

setup.bat --check, setup_and_refresh.py and the unreal-mcp build_editor / launch_editor tools
report a behind engine. Run this file directly for the same check:

  py tools/engine_pin.py        # exit 0 = engine/ has the pin (or cannot be checked), 1 = behind
"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ue_engine  # noqa: E402

# lack435/UnrealEngine feature/engine-update-9873-9944-9954: volumetric cloud shadow early-out (#9944),
# stateless GPU-scene instanced dithered LOD cross-fade (#9873), and conservative min/max scaled
# instance radii for GPU-scene CPU LOD ranges (#9954).
MINIMUM_ENGINE_COMMIT = "5cc123fefda19d654f2babf53cfbdf0ca1f1e5ca"

UPDATE_HINT = ("update it with `git -C engine pull --ff-only` on the fork's release branch, then "
               "rebuild the engine and editor (`py tools/setup_and_refresh.py`, or the unreal-mcp "
               "build_engine tool)")


def engine_status(repo: os.PathLike[str] | str, minimum: str = MINIMUM_ENGINE_COMMIT,
                  timeout: float = 30) -> tuple[str, Path]:
    """("current" | "behind" | "unchecked", engine path). Unchecked: the engine is not a git
    checkout, or git failed or timed out; a missing engine is reported elsewhere."""
    engine = Path(ue_engine.engine_root(repo))
    if not (engine / ".git").exists():
        return "unchecked", engine
    try:
        result = subprocess.run(
            ["git", "-C", str(engine), "merge-base", "--is-ancestor", minimum, "HEAD"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False, timeout=timeout)
    except (OSError, subprocess.SubprocessError):
        return "unchecked", engine
    # 0: an ancestor; 1: not one; 128: the commit is not in the local engine history (not fetched).
    if result.returncode == 0:
        return "current", engine
    if result.returncode in (1, 128):
        return "behind", engine
    return "unchecked", engine


def engine_behind_message(repo: os.PathLike[str] | str, minimum: str = MINIMUM_ENGINE_COMMIT,
                          timeout: float = 30) -> str | None:
    """A one-line warning when the engine checkout lacks `minimum`, else None (also when it
    cannot be checked)."""
    status, engine = engine_status(repo, minimum, timeout)
    if status != "behind":
        return None
    return (f"engine/ ({engine}) is behind the engine-fork commit main needs "
            f"({minimum[:12]}): content may render wrong with no error; {UPDATE_HINT}.")


def main() -> int:
    repo = Path(__file__).resolve().parent.parent
    status, engine = engine_status(repo)
    if status == "behind":
        print("WARNING: " + engine_behind_message(repo))
        return 1
    if status == "unchecked":
        print(f"could not check {engine}: not a git checkout, or git failed.")
        return 0
    print(f"engine/ has the engine-fork commit main needs ({MINIMUM_ENGINE_COMMIT[:12]}).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
