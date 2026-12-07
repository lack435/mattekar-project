#!/usr/bin/env python3
"""Tests for tools/check_large_files.py.

Each test builds a throwaway git repo in a temp dir, stages files, and runs the real
checker against it as a subprocess. The checker reads only the index, so no commit,
identity or git-lfs install is needed: every file is staged as its exact bytes, an LFS
pointer as its literal text.

Run directly (as CI does):  python -B tools/test_check_large_files.py
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

CHECKER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "check_large_files.py")
OVER_LIMIT = 8 * 1024 * 1024 + 1
POINTER = (b"version https://git-lfs.github.com/spec/v1\n"
           b"oid sha256:" + b"0" * 64 + b"\nsize 99999999\n")


class LargeFileCheckTest(unittest.TestCase):
    def setUp(self) -> None:
        self.repo = tempfile.mkdtemp(prefix="large-files-test-")
        self.addCleanup(shutil.rmtree, self.repo, ignore_errors=True)
        subprocess.run(["git", "init", "-q", "-b", "main", self.repo], check=True)
        self.stage(".gitattributes", b"art/** filter=lfs -diff merge=lfs -text\n")

    def stage(self, path: str, data: bytes) -> None:
        # Store the exact bytes: `git add` would run a globally installed LFS clean filter
        # and turn the plain blob under test into a pointer.
        full = os.path.join(self.repo, path)
        os.makedirs(os.path.dirname(full) or self.repo, exist_ok=True)
        with open(full, "wb") as handle:
            handle.write(data)
        object_name = subprocess.run(
            ["git", "-C", self.repo, "hash-object", "-w", "--no-filters", "--", path],
            capture_output=True, text=True, check=True).stdout.strip()
        subprocess.run(["git", "-C", self.repo, "update-index", "--add", "--cacheinfo",
                        f"100644,{object_name},{path}"], check=True)

    def run_checker(self) -> subprocess.CompletedProcess:
        return subprocess.run([sys.executable, "-B", CHECKER], cwd=self.repo,
                              capture_output=True, text=True)

    def test_small_plain_files_pass(self) -> None:
        self.stage("src/main.cpp", b"int main() { return 0; }\n")
        self.stage("art/tree.fbx", POINTER)
        self.assertEqual(self.run_checker().returncode, 0)

    def test_large_plain_blob_fails(self) -> None:
        self.stage("content/house.uasset", b"\0" * OVER_LIMIT)
        result = self.run_checker()
        self.assertEqual(result.returncode, 1)
        self.assertIn("content/house.uasset", result.stderr)

    def test_large_blob_at_limit_passes(self) -> None:
        self.stage("content/house.uasset", b"\0" * (OVER_LIMIT - 1))
        self.assertEqual(self.run_checker().returncode, 0)

    def test_pinned_vendored_binary_passes(self) -> None:
        self.stage("tools/tool.exe", b"\0" * OVER_LIMIT)
        self.stage("tools/vendored-binaries.json",
                   json.dumps({"binaries": [{"path": "tools/tool.exe"}]}).encode())
        self.assertEqual(self.run_checker().returncode, 0)

    def test_plain_content_at_lfs_path_fails_even_when_small(self) -> None:
        # Committed without git-lfs: the real bytes land in history however small the file.
        self.stage("art/sho/exterior.fbx", b"FBX" * 1000)
        result = self.run_checker()
        self.assertEqual(result.returncode, 1)
        self.assertIn("art/sho/exterior.fbx", result.stderr)
        self.assertIn("LFS path", result.stderr)

    def test_tiny_plain_content_at_lfs_path_fails(self) -> None:
        # Smaller than any pointer-size cutoff: only the content shows it is not a pointer.
        self.stage("art/icon.png", b"\x89PNG\r\n\x1a\n")
        result = self.run_checker()
        self.assertEqual(result.returncode, 1)
        self.assertIn("art/icon.png", result.stderr)

    def test_empty_file_at_lfs_path_passes(self) -> None:
        # git-lfs leaves an empty file as an empty blob rather than writing a pointer.
        self.stage("art/empty.png", b"")
        self.assertEqual(self.run_checker().returncode, 0)

    def test_reads_the_index_not_the_working_tree(self) -> None:
        self.stage("content/house.uasset", b"\0" * OVER_LIMIT)
        with open(os.path.join(self.repo, "content/house.uasset"), "wb") as handle:
            handle.write(b"small now")
        self.assertEqual(self.run_checker().returncode, 1)


if __name__ == "__main__":
    unittest.main()
