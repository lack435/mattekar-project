#!/usr/bin/env python3
"""Install this repo's git hooks into .git/hooks and set its push negotiation.

Git does not run hooks straight from a tracked directory, so version-controlled
hooks under tools/hooks/ have to be copied (or symlinked) into .git/hooks. Run:

    python tools/install_hooks.py

It copies tools/hooks/* into .git/hooks/ and marks them executable. Honours
core.hooksPath if you have set one, except one pointing at tools/hooks itself, which
it refuses (Git LFS writes its hooks there). The repo's pre-push replaces Git LFS's own
pre-push hook, so it runs `git lfs pre-push` itself.

A copy goes stale when tools/hooks/ changes (or when `git lfs install --force`
puts LFS's stock pre-push back), and a stale pre-push skips the content gate
without a word (GH #5017). stale_hooks() names the copies that differ from their
source; setup's prereq check and every agent session start
(tools/hooks/refresh_git_hooks.py) reinstall them.

It also sets push.negotiate in this checkout (GH #3592). A push excludes only the
remote tips this checkout already has, so pushing a new branch after main moved on
GitHub but before the next fetch sends the branch's whole history -- gigabytes
here. Negotiation asks the remote for common commits first, so when it succeeds
the push leaves the shared history out; if it fails, git warns and pushes as
before.
"""
from __future__ import annotations

import os
import shutil
import stat
import subprocess
import tempfile

# Recognized client-side git hook filenames. Only these get installed; other
# files in tools/hooks/ (e.g. the agent PreToolUse guards) are left alone.
GIT_HOOK_NAMES = {
    "applypatch-msg", "pre-applypatch", "post-applypatch",
    "pre-commit", "pre-merge-commit", "prepare-commit-msg", "commit-msg",
    "post-commit", "pre-rebase", "post-checkout", "post-merge",
    "pre-push", "post-rewrite", "pre-auto-gc",
}


def hook_dirs(start: str | None = None) -> tuple[str, str, str]:
    """(checkout root, tools/hooks source dir, installed hooks dir) for the checkout holding
    `start` (default: the one this script lives in, so setup.bat works from anywhere)."""
    start = start or os.path.dirname(os.path.abspath(__file__))
    root = subprocess.check_output(
        ["git", "rev-parse", "--show-toplevel"], text=True, cwd=start, timeout=30
    ).strip()
    # `--git-path hooks` resolves the hooks dir the way git itself does --
    # honouring core.hooksPath and pointing at the shared common dir from inside
    # a linked worktree (where --git-dir would give the wrong per-worktree path).
    dst_dir = subprocess.check_output(
        ["git", "rev-parse", "--git-path", "hooks"], text=True, cwd=root, timeout=30
    ).strip()
    if not os.path.isabs(dst_dir):
        dst_dir = os.path.join(root, dst_dir)
    return root, os.path.join(root, "tools", "hooks"), dst_dir


def repo_hooks(src_dir: str) -> list[str]:
    """The git hooks tools/hooks/ carries. It also holds the agent guards (ascii_guard.py,
    ...), which are not git hooks and must NOT be copied into .git/hooks."""
    return sorted(name for name in os.listdir(src_dir)
                  if name in GIT_HOOK_NAMES and os.path.isfile(os.path.join(src_dir, name)))


HOOKS_PATH_IS_SOURCE = (
    "core.hooksPath points at tools/hooks, so git runs the tracked files there and "
    "`git lfs install` overwrites them in place, where no copy can be compared. Remove the "
    "setting from the config file `git config --show-origin --get core.hooksPath` names, "
    "restore tools/hooks, then run `python tools/install_hooks.py`.")


def hooks_dir_is_source(src_dir: str, dst_dir: str) -> bool:
    """True when git's hooks dir is tools/hooks itself (core.hooksPath set to it)."""
    try:
        return os.path.samefile(src_dir, dst_dir)
    except OSError:
        return False


def _is_current(src: str, dst: str) -> bool:
    try:
        with open(src, "rb") as source, open(dst, "rb") as installed:
            if source.read() != installed.read():
                return False
    except OSError:
        return False
    # Git skips a hook without the execute bit; Windows has none to lose.
    return os.name == "nt" or os.access(dst, os.X_OK)


def stale_hooks(src_dir: str, dst_dir: str) -> list[str]:
    """The repo hooks whose installed copy is missing, differs byte for byte from its source,
    or is not executable."""
    return [name for name in repo_hooks(src_dir)
            if not _is_current(os.path.join(src_dir, name), os.path.join(dst_dir, name))]


def install(src_dir: str, dst_dir: str, names: list[str]) -> None:
    """Copy each named hook into dst_dir, executable. Each lands whole (copy to a temporary
    file of its own, then rename), so a push or commit that starts meanwhile never runs half
    a hook and two installers at once never write one file."""
    os.makedirs(dst_dir, exist_ok=True)
    for name in names:
        handle, partial = tempfile.mkstemp(prefix=f".{name}.", suffix=".installing", dir=dst_dir)
        os.close(handle)
        try:
            shutil.copyfile(os.path.join(src_dir, name), partial)
            mode = os.stat(partial).st_mode
            os.chmod(partial, mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
            os.replace(partial, os.path.join(dst_dir, name))
        finally:
            if os.path.exists(partial):
                os.remove(partial)


def main() -> int:
    root, src_dir, dst_dir = hook_dirs()
    names = repo_hooks(src_dir)
    if not names:
        print(f"No hooks found in {src_dir}")
        return 1
    if hooks_dir_is_source(src_dir, dst_dir):
        print(HOOKS_PATH_IS_SOURCE)
        return 1
    install(src_dir, dst_dir, names)
    print(f"Installed {len(names)} hook(s) into {dst_dir}: {', '.join(names)}")

    # .git/config is shared by every linked worktree, so one run covers them all.
    subprocess.run(["git", "config", "--local", "push.negotiate", "true"], cwd=root, check=True)
    print("Set push.negotiate: when negotiation succeeds, a push after main moves leaves out "
          "the history the remote already has")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
