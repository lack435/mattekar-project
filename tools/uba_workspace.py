"""Keep Unreal Build Accelerator state inside the active Mattekar checkout.

UBA normally uses Windows' CommonApplicationData known folder. That location is
machine-specific and outside Codex's workspace sandbox. Repository-owned UE
launchers use this module so every checkout and worktree gets a writable, isolated
UBA root without granting access to a machine-global cache.
"""

from __future__ import annotations

import os
from pathlib import Path
from typing import Mapping


RELATIVE_ROOT = Path("ue") / "Saved" / "UnrealBuildAccelerator"
XML_ROOT_ENV = "UnrealBuildTool_UnrealBuildAccelerator__RootDir"


def _is_reparse(path: Path) -> bool:
    try:
        attributes = getattr(os.lstat(path), "st_file_attributes", 0)
    except OSError:
        return False
    return bool(path.is_symlink() or getattr(path, "is_junction", lambda: False)()
                or attributes & 0x400)


def root(repo: os.PathLike[str] | str) -> Path:
    """Return the absolute checkout-owned UBA root."""
    repo_path = Path(os.path.abspath(repo))
    result = repo_path / RELATIVE_ROOT
    current = result
    while current != repo_path:
        if _is_reparse(current):
            raise ValueError(f"UBA workspace path contains a reparse point: {current}")
        parent = current.parent
        if parent == current:
            raise ValueError(f"UBA workspace path escapes the checkout: {result}")
        current = parent
    if _is_reparse(repo_path):
        raise ValueError(f"UBA checkout path is a reparse point: {repo_path}")
    try:
        confined = os.path.commonpath((str(repo_path), str(result))) == str(repo_path)
    except ValueError:
        confined = False
    if not confined:
        raise ValueError(f"UBA workspace path escapes the checkout: {result}")
    return result


def environment(repo: os.PathLike[str] | str,
                base: Mapping[str, str] | None = None) -> dict[str, str]:
    """Copy an environment and force UBT/UBA to the checkout-owned root."""
    result = dict(os.environ if base is None else base)
    workspace_root = str(root(repo))
    forced_keys = {"UBA_ROOT", XML_ROOT_ENV}
    forced_key_names = {key.casefold() for key in forced_keys}
    for key in list(result):
        if key.casefold() in forced_key_names:
            del result[key]
    result["UBA_ROOT"] = workspace_root
    # UBT turns UnrealBuildTool_<Category>__<Field> variables into its final
    # XmlConfig input layer. RootDir from a machine-global BuildConfiguration.xml
    # otherwise takes precedence over UBA_ROOT inside UBAExecutor.Init().
    result[XML_ROOT_ENV] = workspace_root
    return result


def command_argument(repo: os.PathLike[str] | str) -> str:
    """Return the highest-precedence UBT command-line root override."""
    return f"-UBARootDir={root(repo)}"
