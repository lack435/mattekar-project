"""Resolve the real shared Unreal Engine tree for a checkout or worktree."""

from __future__ import annotations

from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import subprocess


def engine_root(repo: os.PathLike[str] | str) -> Path:
    repo_path = Path(os.path.abspath(repo))
    local = repo_path / "engine"
    if local.is_dir():
        return local

    # Linked worktrees intentionally have no engine junction. Git's common dir
    # belongs to the primary checkout, whose gitignored engine tree is shared.
    try:
        result = subprocess.run(
            ["git", "-C", str(repo_path), "rev-parse", "--git-common-dir"],
            text=True, encoding="utf-8", stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, check=False)
    except (OSError, UnicodeError):
        result = None
    if result is not None and result.returncode == 0 and result.stdout.strip():
        common = Path(result.stdout.strip())
        if not common.is_absolute():
            common = repo_path / common
        shared = Path(os.path.abspath(common)).parent / "engine"
        if shared.is_dir():
            return shared
    return local


@contextmanager
def config_lock(engine: os.PathLike[str] | str):
    """Serialize UBT environment-XmlConfig users of one shared engine."""
    if os.name != "nt":
        yield
        return

    import ctypes
    from ctypes import wintypes

    identity = os.path.normcase(os.path.abspath(engine)).encode("utf-8")
    # Global namespace covers interactive and scheduled/nightly Windows sessions
    # that still share the same engine Intermediate directory.
    name = "Global\\MattekarUbtXmlConfig-" + hashlib.sha256(identity).hexdigest()
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateMutexW.argtypes = (wintypes.LPVOID, wintypes.BOOL,
                                      wintypes.LPCWSTR)
    kernel32.CreateMutexW.restype = wintypes.HANDLE
    kernel32.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    kernel32.ReleaseMutex.argtypes = (wintypes.HANDLE,)
    kernel32.ReleaseMutex.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
    kernel32.CloseHandle.restype = wintypes.BOOL

    handle = kernel32.CreateMutexW(None, False, name)
    if not handle:
        raise OSError(ctypes.get_last_error(), "CreateMutexW failed")
    try:
        wait = kernel32.WaitForSingleObject(handle, 0xffffffff)
        if wait not in (0, 0x80):  # WAIT_OBJECT_0 or WAIT_ABANDONED
            raise OSError(ctypes.get_last_error(),
                          f"WaitForSingleObject failed ({wait})")
        try:
            yield
        finally:
            if not kernel32.ReleaseMutex(handle):
                raise OSError(ctypes.get_last_error(), "ReleaseMutex failed")
    finally:
        kernel32.CloseHandle(handle)
