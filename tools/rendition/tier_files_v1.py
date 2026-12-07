"""File operations the shipped Base tier directories share (meshrep cache, biome tiers).

A tier is tens of thousands of small files, and on a player's system drive the first read of a
freshly written file waits on the antivirus scan: about 5 ms a file on the 2026-09-25 rehearsal
machine, or over three minutes for the 38,735-file meshrep tier (issue #1670). Scans of
different files overlap, so hashing and copying run on a thread pool (16 threads measured 11x
faster than one), and directory listings take each file's type and reparse attribute from the
directory scan instead of resolving every path.
"""

from __future__ import annotations

import hashlib
import os
import shutil
import stat
import uuid
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Callable, Iterable, TypeVar

# The work is waiting on scans and disk rather than on the interpreter, so it scales past the
# core count; the cap keeps open handles and threads bounded on large machines.
WORKERS = min(32, 2 * (os.cpu_count() or 1))

_REPARSE = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)

T = TypeVar("T")
R = TypeVar("R")


def thread_map(function: Callable[[T], R], items: Iterable[T]) -> list[R]:
    """`function` over `items` on the pool, results in item order; the first failure raises."""
    items = list(items)
    if len(items) < 2:
        return [function(item) for item in items]
    with ThreadPoolExecutor(max_workers=min(WORKERS, len(items))) as executor:
        return list(executor.map(function, items))


def sha256(path: Path) -> bytes:
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.digest()


def sha256_files(paths: Iterable[Path]) -> list[bytes]:
    return thread_map(sha256, paths)


def is_ordinary_file(entry: os.DirEntry) -> bool:
    """A regular file that is neither a symbolic link nor any other reparse point.

    A direct entry of an ordinary directory that passes this cannot lead outside it, so the
    caller needs no per-file path resolution once the directory itself is checked."""
    if entry.is_symlink() or not entry.is_file(follow_symlinks=False):
        return False
    return not getattr(entry.stat(follow_symlinks=False), "st_file_attributes", 0) & _REPARSE


def copy_replacing(source: Path, target: Path) -> None:
    """Copy through a temporary name in the target's directory and atomically replace it."""
    temporary = target.with_name(f".{target.name}.{uuid.uuid4().hex}.tmp")
    try:
        shutil.copy2(source, temporary)
        os.replace(temporary, target)
    finally:
        if temporary.exists():
            temporary.unlink()
