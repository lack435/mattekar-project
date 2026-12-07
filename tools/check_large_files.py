#!/usr/bin/env python3
"""Fail when large content is committed as a plain Git blob.

Two rules over the index -- what the next commit holds, and what a CI checkout holds:

  * A path that .gitattributes routes to LFS (`filter=lfs`) must be stored as an LFS
    pointer. A plain blob there was committed without git-lfs, or before the rule existed.
  * Any other blob over MAX_BYTES must be a vendored binary pinned in
    tools/vendored-binaries.json. Large art belongs in LFS (ADR 0053) or in art-lab,
    never in plain history, where every reused CI workspace and clone carries it.

The authored World Art packages reached ~1.5 GiB of plain blobs this way (#3510), and the
8 GiB Linux runners filled. The pre-commit hook and the Linux CI job run this.

Run:  python tools/check_large_files.py
"""
from __future__ import annotations

import json
import subprocess
import sys

MAX_BYTES = 8 * 1024 * 1024
# An LFS pointer is about 130 bytes; anything larger at an LFS path holds real content.
POINTER_MAX_BYTES = 1024
POINTER_HEADER = b"version https://git-lfs.github.com/spec/v1\n"
MANIFEST = "tools/vendored-binaries.json"


def git(root: str, *args: str, stdin: bytes | None = None) -> bytes:
    return subprocess.run(["git", "-C", root, *args], input=stdin, capture_output=True,
                          check=True).stdout


def index_blobs(root: str) -> dict[str, tuple[str, int]]:
    """(object name, size) of every regular file blob in the index, keyed by path."""
    object_by_path: dict[str, str] = {}
    for record in git(root, "ls-files", "-s", "-z").split(b"\0"):
        if not record:
            continue
        meta, path = record.split(b"\t", 1)
        mode, object_name, _stage = meta.split()
        if mode in (b"100644", b"100755"):
            object_by_path[path.decode()] = object_name.decode()
    if not object_by_path:
        return {}
    names = "\n".join(object_by_path.values()).encode() + b"\n"
    sizes: dict[str, int] = {}
    for line in git(root, "cat-file", "--batch-check=%(objectname) %(objectsize)",
                    stdin=names).decode().splitlines():
        object_name, size = line.split()
        sizes[object_name] = int(size)
    return {path: (name, sizes[name]) for path, name in object_by_path.items()}


def pointer_object_names(root: str, candidates: set[str]) -> set[str]:
    """The candidate blobs whose content is an LFS pointer, read in one `cat-file --batch`."""
    if not candidates:
        return set()
    names = sorted(candidates)
    output = git(root, "cat-file", "--batch", stdin="\n".join(names).encode() + b"\n")
    pointers: set[str] = set()
    offset = 0
    for _ in names:
        header_end = output.index(b"\n", offset)
        object_name, _type, size = output[offset:header_end].decode().split()
        content = output[header_end + 1:header_end + 1 + int(size)]
        if content.startswith(POINTER_HEADER):
            pointers.add(object_name)
        offset = header_end + 1 + int(size) + 1
    return pointers


def plain_at_lfs_paths(root: str, blobs: dict[str, tuple[str, int]], lfs: set[str]) -> list[str]:
    """LFS paths not stored as a pointer. git-lfs keeps an empty file as an empty blob, so
    that passes; a blob larger than any pointer fails unread."""
    small = {blobs[path][0] for path in lfs if 0 < blobs[path][1] <= POINTER_MAX_BYTES}
    pointers = pointer_object_names(root, small)
    return [path for path in lfs if blobs[path][1] > 0 and blobs[path][0] not in pointers]


def lfs_paths(root: str, paths: list[str]) -> set[str]:
    """The paths whose index .gitattributes set `filter=lfs`."""
    if not paths:
        return set()
    stdin = b"\0".join(path.encode() for path in paths) + b"\0"
    fields = git(root, "check-attr", "--cached", "-z", "--stdin", "filter", stdin=stdin).split(b"\0")
    return {fields[i].decode() for i in range(0, len(fields) - 2, 3) if fields[i + 2] == b"lfs"}


def pinned_paths(root: str) -> set[str]:
    try:
        manifest = json.loads(git(root, "show", f":{MANIFEST}"))
    except subprocess.CalledProcessError:
        return set()
    return {entry["path"] for entry in manifest.get("binaries", [])}


def mib(size: int) -> str:
    return f"{size / (1024 * 1024):.1f} MiB"


def main() -> int:
    root = git(".", "rev-parse", "--show-toplevel").decode().strip()
    blobs = index_blobs(root)
    sizes = {path: size for path, (_name, size) in blobs.items()}
    lfs = lfs_paths(root, sorted(blobs))
    pinned = pinned_paths(root)
    not_pointers = sorted(plain_at_lfs_paths(root, blobs, lfs), key=lambda path: -sizes[path])
    too_large = sorted((path for path, size in sizes.items()
                        if size > MAX_BYTES and path not in lfs and path not in pinned),
                       key=lambda path: -sizes[path])
    for path in not_pointers:
        print(f"{path}: {mib(sizes[path])} plain blob at an LFS path", file=sys.stderr)
    for path in too_large:
        print(f"{path}: {mib(sizes[path])} plain blob over {mib(MAX_BYTES)}", file=sys.stderr)
    if not_pointers:
        print("Install git-lfs (`git lfs install`), then restage: "
              "git add --renormalize -- <path>", file=sys.stderr)
    if too_large:
        print("Route large art to LFS in .gitattributes (or keep it in art-lab); pin a "
              f"vendored binary in {MANIFEST}.", file=sys.stderr)
    if not_pointers or too_large:
        return 1
    print(f"Large-file check passed: {len(sizes)} blobs, {len(lfs)} LFS paths.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
