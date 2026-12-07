#!/usr/bin/env python3
"""Tests for tools/check_vendored_binaries.py.

Each test builds a throwaway git repo in a temp dir and runs the real checker
against it as a subprocess, so what is exercised is the actual CLI contract --
exit codes, messages, index-vs-working-tree reads -- and not an importable
subset of it.

Most repos are only `git init` + `git add`, since the checker reads the index.
The tests that need history (the ones covering how --staged classifies a path
whose working copy has drifted from the index) commit with an identity and
signing setting passed on the command line, so nothing here depends on the
user's global git configuration.

Run directly (as CI does):  python -B tools/test_check_vendored_binaries.py
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

CHECKER = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       "check_vendored_binaries.py")
MANIFEST = "tools/vendored-binaries.json"

MZ = b"MZ\x90\x00" + b"\x00" * 60      # DOS/PE
ELF = b"\x7fELF\x02\x01\x01" + b"\x00" * 57
PNG = b"\x89PNG\r\n\x1a\n" + b"\x00" * 56
TAR = b"\x00" * 257 + b"ustar\x0000" + b"\x00" * 247   # marker at offset 257

# Every executable signature the checker claims to recognise, so the table is
# tested as a table rather than through whichever two members tests happen to use.
EXECUTABLE_SIGNATURES = [
    (b"MZ\x90\x00", "DOS/PE executable"),
    (b"\x7fELF\x02\x01", "ELF executable"),
    (b"\xfe\xed\xfa\xce", "Mach-O executable"),
    (b"\xfe\xed\xfa\xcf", "Mach-O executable"),
    (b"\xce\xfa\xed\xfe", "Mach-O executable"),
    (b"\xcf\xfa\xed\xfe", "Mach-O executable"),
    (b"\xca\xfe\xba\xbe", "Mach-O universal binary or Java class"),
    (b"\xbe\xba\xfe\xca", "Mach-O universal binary"),
    (b"\xca\xfe\xba\xbf", "Mach-O universal binary"),
    (b"\xbf\xba\xfe\xca", "Mach-O universal binary"),
    (b"\x00asm\x01\x00", "WebAssembly module"),
]

ARCHIVE_SIGNATURES = [
    (b"PK\x03\x04", "archive (zip family)"),
    (b"PK\x05\x06", "archive (empty zip)"),
    (b"\x1f\x8b\x08", "archive (gzip)"),
    (b"BZh9", "archive (bzip2)"),
    (b"\xfd7zXZ\x00", "archive (xz)"),
    (b"7z\xbc\xaf\x27\x1c", "archive (7z)"),
    (b"Rar!\x1a\x07", "archive (rar)"),
    (b"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", "archive (MSI/OLE compound file)"),
    (b"MSCF", "archive (cab)"),
    (b"\x04\x22\x4d\x18", "archive (lz4)"),
    (b"\x28\xb5\x2f\xfd", "archive (zstd)"),
    (b"!<arch>\n", "static/import library (ar archive)"),
]

# Same length as MZ, different bytes. Needed to exercise the hash comparison on
# its own: a different-length swap is caught by the cheaper size check first.
MZ_ALT = MZ[:-4] + b"\xde\xad\xbe\xef"


def entry(path: str, data: bytes, **over) -> dict:
    e = {
        "path": path,
        "version": "v1.0.0",
        "upstream": "https://example.invalid/releases/tag/v1.0.0",
        "asset": os.path.basename(path),
        "sha256": hashlib.sha256(data).hexdigest(),
        "size": len(data),
    }
    e.update(over)
    return e


class CheckerTestCase(unittest.TestCase):
    def setUp(self) -> None:
        self.repo = tempfile.mkdtemp(prefix="vendored-binaries-test-")
        self.addCleanup(shutil.rmtree, self.repo, ignore_errors=True)
        self.git("init", "-q", "-b", "main")

    # -- helpers -----------------------------------------------------------
    def git(self, *args: str) -> None:
        subprocess.run(["git", *args], cwd=self.repo, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def write(self, relpath: str, data: bytes) -> str:
        full = os.path.join(self.repo, relpath.replace("/", os.sep))
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "wb") as fh:
            fh.write(data)
        return full

    def write_manifest(self, entries: list, **extra) -> None:
        doc = {"binaries": entries}
        doc.update(extra)
        self.write(MANIFEST, (json.dumps(doc, indent=2) + "\n").encode("ascii"))

    def add(self, *paths: str) -> None:
        self.git("add", "-f", *paths)

    def commit(self, message: str = "base") -> None:
        """Commit the index. Identity and signing are passed per-invocation so
        the test does not inherit (or require) the developer's git config."""
        self.git("-c", "user.name=test", "-c", "user.email=test@example.invalid",
                 "-c", "commit.gpgsign=false", "commit", "-q", "-m", message)

    def run_checker(self, *args: str) -> tuple[int, str]:
        proc = subprocess.run([sys.executable, "-B", CHECKER, *args],
                              cwd=self.repo, capture_output=True, text=True)
        return proc.returncode, proc.stdout + proc.stderr

    def setup_clean(self, data: bytes = MZ, path: str = "tools/vendor/app.exe"):
        self.write(path, data)
        self.write_manifest([entry(path, data)])
        self.add(path, MANIFEST)
        return path

    def assertFails(self, args, needle: str) -> str:
        code, out = self.run_checker(*args)
        self.assertEqual(code, 1, f"expected failure, got rc=0:\n{out}")
        self.assertIn(needle, out)
        return out

    def assertPasses(self, *args: str) -> str:
        code, out = self.run_checker(*args)
        self.assertEqual(code, 0, f"expected success:\n{out}")
        return out


class TestIntegrity(CheckerTestCase):
    def test_clean_tree_passes(self):
        self.setup_clean()
        self.assertIn("passed (working tree)", self.assertPasses())
        self.assertIn("passed (index)", self.assertPasses("--staged"))

    def test_hash_mismatch_fails(self):
        path = self.setup_clean()
        self.write_manifest([entry(path, MZ, sha256="a" * 64)])
        self.add(MANIFEST)
        self.assertFails([], "SHA-256 mismatch")

    def test_size_mismatch_fails(self):
        path = self.setup_clean()
        self.write_manifest([entry(path, MZ, size=99)])
        self.add(MANIFEST)
        # Size is checked first: it names the likelier fault more usefully.
        out = self.assertFails([], "size mismatch")
        self.assertNotIn("SHA-256 mismatch", out)

    def test_missing_binary_fails(self):
        path = self.setup_clean()
        os.remove(os.path.join(self.repo, path.replace("/", os.sep)))
        self.assertFails([], "not present or unreadable")

    def test_swapped_binary_fails(self):
        """The drift this whole gate exists to catch."""
        path = self.setup_clean()
        self.write(path, MZ_ALT)
        self.assertFails([], "SHA-256 mismatch")

    def test_entry_for_a_tool_absent_from_the_checkout_is_skipped(self):
        """The public mirror exports the manifest but not the private tools it pins."""
        self.write("tools/other/readme.txt", b"hello\n")
        self.write_manifest([entry("tools/private_tool/tool.exe", MZ)])
        self.add("tools/other/readme.txt", MANIFEST)
        self.assertIn("skipped 1 entry", self.assertPasses())
        self.assertIn("skipped 1 entry", self.assertPasses("--staged"))

    def test_tool_dir_holding_only_a_symlink_is_not_absent(self):
        """A tracked symlink still means the tool directory is in the checkout."""
        self.write_manifest([entry("tools/vendor/app.exe", MZ)])
        self.add(MANIFEST)
        blob = subprocess.run(["git", "hash-object", "-w", "--stdin"], cwd=self.repo,
                              input=b"target", capture_output=True, check=True).stdout.decode().strip()
        self.git("update-index", "--add", "--cacheinfo", f"120000,{blob},tools/vendor/link")
        self.assertFails(["--staged"], "not present or unreadable")

    def test_binary_missing_while_its_tool_dir_remains_still_fails(self):
        self.write("tools/vendor/README.md", b"docs\n")
        self.write_manifest([entry("tools/vendor/app.exe", MZ)])
        self.add("tools/vendor/README.md", MANIFEST)
        self.assertFails([], "not present or unreadable")
        self.assertFails(["--staged"], "not present or unreadable")


class TestCoverageSweep(CheckerTestCase):
    """Regressions for the bypasses a name-based allowlist would let through."""

    def test_unregistered_exe_is_caught(self):
        self.setup_clean()
        self.write("tools/rogue.exe", MZ)
        self.add("tools/rogue.exe")
        self.assertFails([], "tools/rogue.exe: tracked DOS/PE executable")

    def test_unregistered_dot_com_is_caught(self):
        """.com is a real Windows executable extension, absent from any list."""
        self.setup_clean()
        self.write("tools/rogue.com", MZ)
        self.add("tools/rogue.com")
        self.assertFails([], "tools/rogue.com: tracked DOS/PE executable")

    def test_unregistered_extensionless_binary_is_caught(self):
        self.setup_clean()
        self.write("tools/rogue", ELF)
        self.add("tools/rogue")
        self.assertFails([], "tools/rogue: tracked ELF executable")

    def test_unregistered_versioned_so_is_caught(self):
        """libfoo.so.1 -- final extension is '.1', which no allowlist has."""
        self.setup_clean()
        self.write("tools/libfoo.so.1", ELF)
        self.add("tools/libfoo.so.1")
        self.assertFails([], "tools/libfoo.so.1: tracked ELF executable")

    def test_every_executable_signature_is_recognised(self):
        for sig, kind in EXECUTABLE_SIGNATURES:
            with self.subTest(kind=kind, sig=sig.hex()):
                self.setUp()
                self.setup_clean()
                self.write("tools/rogue.dat", sig + b"\x00" * 64)
                self.add("tools/rogue.dat")
                self.assertFails([], f"tools/rogue.dat: tracked {kind}")

    def test_every_archive_signature_is_recognised(self):
        """Archives carry executables without carrying executable magic, and are
        matched by signature so a renamed archive cannot slip past."""
        for sig, kind in ARCHIVE_SIGNATURES:
            with self.subTest(kind=kind, sig=sig.hex()):
                self.setUp()
                self.setup_clean()
                # .dat, not .zip/.tgz: proves the name plays no part.
                self.write("tools/bundle.dat", sig + b"\x00" * 64)
                self.add("tools/bundle.dat")
                self.assertFails([], f"tools/bundle.dat: tracked {kind}")

    def test_tar_is_caught_by_its_offset_marker(self):
        """tar has no signature at offset 0 -- the marker sits at byte 257."""
        self.setup_clean()
        self.write("tools/bundle.dat", TAR)
        self.add("tools/bundle.dat")
        self.assertFails([], "tools/bundle.dat: tracked archive (tar)")

    def test_data_assets_are_not_flagged(self):
        """Repo-produced binary assets are out of scope, as for the ASCII check."""
        self.setup_clean()
        self.write("re/assets/mesh.bin", b"\x00\x01\x02\x03" * 16)
        self.write("re/assets/pic.png", PNG)
        self.write("docs/notes.md", b"# notes\n")
        self.add("re/assets/mesh.bin", "re/assets/pic.png", "docs/notes.md")
        self.assertPasses()

    def test_registered_binary_is_not_double_reported(self):
        """A manifest entry satisfies the sweep; it must not also be flagged."""
        path = self.setup_clean()
        self.assertNotIn(path + ": tracked", self.assertPasses())

    def test_symlink_is_not_followed(self):
        """A symlink named *.exe must not be resolved to its target."""
        target = self.write("real_binary", MZ)
        link = os.path.join(self.repo, "link.exe")
        try:
            os.symlink(target, link)
        except (OSError, NotImplementedError, AttributeError):
            self.skipTest("symlinks not available to this user")
        if not os.path.islink(link):
            self.skipTest("symlink was materialized as a copy")
        self.setup_clean()
        self.add("link.exe")
        code, out = self.run_checker()
        self.assertNotIn("link.exe", out)
        self.assertEqual(code, 0, out)


class TestStagedMode(CheckerTestCase):
    def test_index_bytes_are_what_is_checked(self):
        """--staged must read the index, not the working tree."""
        path = self.setup_clean()
        # Working tree diverges but is NOT staged: the commit is still clean.
        self.write(path, MZ_ALT)
        self.assertFails([], "SHA-256 mismatch")
        self.assertPasses("--staged")

    def test_staged_swap_is_caught(self):
        path = self.setup_clean()
        self.write(path, MZ_ALT)
        self.add(path)
        self.assertFails(["--staged"], "SHA-256 mismatch")

    def test_staged_binary_deleted_from_working_tree_is_still_swept(self):
        """Stage a rogue binary, delete it on disk: the commit still carries it."""
        self.setup_clean()
        self.write("tools/ghost.exe", MZ)
        self.add("tools/ghost.exe")
        os.remove(os.path.join(self.repo, "tools", "ghost.exe"))
        self.assertFails(["--staged"], "tools/ghost.exe: tracked DOS/PE executable")

    # The two below need a base commit. Without one every indexed path is an
    # addition, so the sweep's "read the index" branch is taken for everything
    # and the working-tree branch -- where the interesting mistakes live -- is
    # never reached at all.

    def test_unstaged_edit_does_not_fail_an_unrelated_commit(self):
        """A local edit that makes a benign tracked file LOOK executable must
        not fail --staged: the index, which is what gets committed, is clean."""
        self.setup_clean()
        self.write("re/assets/mesh.bin", b"\x00\x01\x02\x03" * 16)
        self.add("re/assets/mesh.bin")
        self.commit()
        # Regenerated locally into something that sniffs as an executable, and
        # deliberately NOT staged.
        self.write("re/assets/mesh.bin", ELF)
        self.assertPasses("--staged")
        # The working-tree mode is a different question and should flag it.
        self.assertFails([], "re/assets/mesh.bin: tracked ELF executable")

    def test_unregistered_binary_in_the_index_cannot_hide_behind_the_worktree(self):
        """The mirror case: an unregistered executable already in the index is
        not excused by a benign unstaged working copy."""
        self.setup_clean()
        self.write("tools/rogue.exe", MZ)
        self.add("tools/rogue.exe")
        self.commit()
        # Working copy replaced with harmless text, unstaged. The index -- and
        # so the next commit -- still carries the binary.
        self.write("tools/rogue.exe", b"just text now\n")
        self.assertFails(["--staged"], "tools/rogue.exe: tracked DOS/PE executable")

    def test_assume_unchanged_cannot_hide_an_index_binary(self):
        """assume-unchanged suppresses the stat check, so `git diff` reports the
        path clean whatever is on disk. The index still carries the binary."""
        self.setup_clean()
        self.write("tools/rogue.exe", MZ)
        self.add("tools/rogue.exe")
        self.commit()
        self.git("update-index", "--assume-unchanged", "tools/rogue.exe")
        self.write("tools/rogue.exe", b"just text now\n")
        # Sanity: git itself now calls the tree clean.
        diff = subprocess.run(["git", "diff", "--name-only"], cwd=self.repo,
                              capture_output=True, text=True).stdout
        self.assertEqual(diff.strip(), "")
        self.assertFails(["--staged"], "tools/rogue.exe: tracked DOS/PE executable")

    def test_skip_worktree_absent_from_disk_cannot_hide_an_index_binary(self):
        """skip-worktree lets the file be missing entirely; the commit still
        carries it, so a silent skip would be a free bypass."""
        self.setup_clean()
        self.write("tools/rogue.exe", MZ)
        self.add("tools/rogue.exe")
        self.commit()
        self.git("update-index", "--skip-worktree", "tools/rogue.exe")
        os.remove(os.path.join(self.repo, "tools", "rogue.exe"))
        self.assertFails(["--staged"], "tools/rogue.exe: tracked DOS/PE executable")

    def test_sparse_checkout_sweeps_the_index_beyond_its_cone(self):
        """A sparse checkout leaves every path outside its cone skip-worktree and
        off disk, so the sweep reads them all from the index (#4893): read together,
        a binary among them is still found, two paths sharing one blob are both
        named, and a tree with none passes. Big blobs stream through whole, so the
        next one's header is not misread."""
        self.setup_clean()
        for i in range(40):
            self.write(f"docs/page{i}.md", f"page {i}\n".encode("ascii") * (i + 1))
        self.write("assets/big.bin", b"\x00" * (3 << 20))
        self.write("tools/a/rogue.exe", MZ)
        self.write("tools/b/rogue.exe", MZ)
        self.add("docs", "assets/big.bin", "tools/a/rogue.exe", "tools/b/rogue.exe")
        self.commit()
        listed = subprocess.run(["git", "ls-files"], cwd=self.repo, capture_output=True,
                                text=True, check=True).stdout.split()
        outside = [p for p in listed if p != MANIFEST and not p.startswith("tools/vendor/")]
        self.git("update-index", "--skip-worktree", *outside)
        for path in outside:
            os.remove(os.path.join(self.repo, *path.split("/")))
        code, out = self.run_checker("--staged")
        self.assertEqual(code, 1, out)
        self.assertIn("tools/a/rogue.exe: tracked DOS/PE executable", out)
        self.assertIn("tools/b/rogue.exe: tracked DOS/PE executable", out)
        self.assertNotIn("docs/", out)
        self.assertNotIn("assets/big.bin", out)
        self.git("update-index", "--force-remove", "tools/a/rogue.exe", "tools/b/rogue.exe")
        self.assertPasses("--staged")


class TestManifestSchema(CheckerTestCase):
    def bad_manifest(self, entries, needle, **extra):
        self.write("tools/vendor/app.exe", MZ)
        self.write_manifest(entries, **extra)
        self.add("tools/vendor/app.exe", MANIFEST)
        self.assertFails([], needle)

    def test_missing_required_field(self):
        e = entry("tools/vendor/app.exe", MZ)
        del e["version"]
        self.bad_manifest([e], "missing field(s) version")

    def test_missing_asset_field(self):
        e = entry("tools/vendor/app.exe", MZ)
        del e["asset"]
        self.bad_manifest([e], "missing field(s) asset")

    def test_empty_text_field(self):
        self.bad_manifest([entry("tools/vendor/app.exe", MZ, version="  ")],
                          "'version' must be a non-empty string")

    def test_escaping_binary_path_rejected(self):
        """Otherwise '../tool.exe' would look like an absent tool and be skipped."""
        for path in ("../tool.exe", "tools/./app.exe", "tools//app.exe", "C:/tool.exe"):
            with self.subTest(path=path):
                self.bad_manifest([entry(path, MZ)], "'path' must stay inside the repo")

    def test_non_hex_sha(self):
        self.bad_manifest([entry("tools/vendor/app.exe", MZ, sha256="z" * 64)],
                          "'sha256' must be 64 lowercase hex chars")

    def test_uppercase_sha(self):
        self.bad_manifest([entry("tools/vendor/app.exe", MZ,
                                 sha256=hashlib.sha256(MZ).hexdigest().upper())],
                          "'sha256' must be")

    def test_boolean_size_rejected(self):
        self.bad_manifest([entry("tools/vendor/app.exe", MZ, size=True)],
                          "'size' must be a non-negative integer")

    def test_backslash_path_rejected(self):
        self.bad_manifest([entry("tools\\vendor\\app.exe", MZ)],
                          "must use forward slashes")

    def test_duplicate_entries_rejected(self):
        e = entry("tools/vendor/app.exe", MZ)
        self.bad_manifest([e, dict(e)], "duplicate entry")

    def test_non_object_top_level(self):
        self.write(MANIFEST, b"[1, 2]\n")
        self.add(MANIFEST)
        self.assertFails([], "top level must be a JSON object")

    def test_invalid_json(self):
        self.write(MANIFEST, b"not json\n")
        self.add(MANIFEST)
        self.assertFails([], "not valid UTF-8 JSON")

    def test_absent_manifest(self):
        self.assertFails([], "not found")


class TestProvisionedSection(CheckerTestCase):
    """The optional 'provisioned' list (ADR 0042) is shape-checked, never byte-checked:
    its entries describe inputs that are deliberately NOT in the tree."""

    def provisioned(self, **over) -> dict:
        e = {
            "id": "vendor-thing",
            "kind": "fetched",
            "version": "1.2.3",
            "upstream": "https://example.invalid/vendor",
            "asset": "vendor-thing-1.2.3.zip",
            "url": "https://cdn.example.invalid/third_party/vendor-thing-1.2.3.zip",
            "sha256": "a" * 64,
            "size": 12345,
            "install_dir": "ue/Plugins/third_party/Vendor",
        }
        e.update(over)
        return e

    def with_provisioned(self, entries) -> None:
        path = self.setup_clean()
        self.write_manifest([entry(path, MZ)], provisioned=entries)
        self.add(MANIFEST)

    def test_valid_entries_pass_without_being_present(self):
        self.with_provisioned([
            self.provisioned(),
            self.provisioned(id="src", kind="vendored-source"),
            self.provisioned(id="dev", kind="developer-supplied"),
        ])
        self.assertPasses()
        self.assertPasses("--staged")

    def test_unknown_kind_fails(self):
        self.with_provisioned([self.provisioned(kind="downloaded")])
        self.assertFails([], "'kind' must be one of")

    def test_fetched_entry_needs_an_https_url(self):
        self.with_provisioned([self.provisioned(url="http://cdn.example.invalid/x.zip")])
        self.assertFails([], "needs an https 'url'")
        e = self.provisioned()
        del e["url"]
        self.with_provisioned([e])
        self.assertFails([], "needs an https 'url'")

    def test_missing_field_and_duplicate_id_fail(self):
        e = self.provisioned()
        del e["install_dir"]
        self.with_provisioned([e])
        self.assertFails([], "missing field(s) install_dir")
        self.with_provisioned([self.provisioned(), self.provisioned()])
        self.assertFails([], "duplicate id")

    def fetched_files(self, **over) -> dict:
        from check_vendored_binaries import file_pins_digest
        pins = [{"name": "a.dll", "sha256": "a" * 64, "size": 3},
                {"name": "b.lib", "sha256": "b" * 64, "size": 4}]
        e = self.provisioned(kind="fetched-files", base_url="https://cdn.example.invalid/v1/",
                             files=pins, sha256=file_pins_digest(pins), size=7)
        del e["url"]
        e.update(over)
        return e

    def test_fetched_files_entry_is_valid_when_its_digest_matches_its_pins(self):
        self.with_provisioned([self.fetched_files()])
        self.assertPasses()
        self.assertPasses("--staged")

    def test_fetched_files_entry_rejects_drift_and_bad_pins(self):
        self.with_provisioned([self.fetched_files(sha256="c" * 64)])
        self.assertFails([], "must be the digest of its 'files' pins")
        self.with_provisioned([self.fetched_files(size=8)])
        self.assertFails([], "'size' must be the total")
        self.with_provisioned([self.fetched_files(base_url="http://cdn.example.invalid/v1/")])
        self.assertFails([], "needs an https 'base_url'")
        self.with_provisioned([self.fetched_files(files=[])])
        self.assertFails([], "non-empty 'files' list")
        self.with_provisioned([self.fetched_files(
            files=[{"name": "../x.dll", "sha256": "a" * 64, "size": 1}])])
        self.assertFails([], "'name' must be a plain file name")

    def test_digest_and_size_are_validated_like_binaries(self):
        self.with_provisioned([self.provisioned(sha256="Z" * 64)])
        self.assertFails([], "'sha256' must be 64 lowercase hex chars")
        self.with_provisioned([self.provisioned(size=-1)])
        self.assertFails([], "'size' must be a non-negative integer")

    def test_escaping_install_dir_fails(self):
        """install_dir is where the installer WRITES, so it must stay inside the repo:
        no backslashes, no absolute/UNC/drive-qualified paths, no dot segments."""
        for bad in ("ue\\Plugins\\x", "/abs/x", "//unc/share/x", "C:/x", "c:x",
                    "../outside", "ue/../../outside", "ue/./x", "ue//x", ""):
            with self.subTest(install_dir=bad):
                self.with_provisioned([self.provisioned(install_dir=bad)])
                self.assertFails([], "'install_dir' must be")
        self.with_provisioned([self.provisioned(install_dir="ue/Plugins/third_party/Vendor")])
        self.assertPasses()

    def test_non_list_section_fails(self):
        self.with_provisioned({"id": "x"})
        self.assertFails([], "'provisioned' must be a list")


class TestUpdateMode(CheckerTestCase):
    def test_update_repins_hash_and_size(self):
        path = self.setup_clean()
        new = MZ_ALT + b"grown"
        self.write(path, new)
        self.assertFails([], "size mismatch")

        code, out = self.run_checker("--update", path)
        self.assertEqual(code, 0, out)
        self.assertIn("sha256", out)
        self.assertPasses()

        with open(os.path.join(self.repo, MANIFEST), encoding="ascii") as fh:
            doc = json.load(fh)
        self.assertEqual(doc["binaries"][0]["sha256"],
                         hashlib.sha256(new).hexdigest())
        self.assertEqual(doc["binaries"][0]["size"], len(new))

    def test_update_preserves_unrelated_fields_and_order(self):
        path = self.setup_clean()
        self.write_manifest([entry(path, MZ, size=1, notes="keep me")],
                            _README=["a doc line"])
        self.add(MANIFEST)
        full = os.path.join(self.repo, MANIFEST.replace("/", os.sep))
        with open(full, "rb") as fh:
            before = fh.read()

        code, out = self.run_checker("--update", path)
        self.assertEqual(code, 0, out)
        with open(full, "rb") as fh:
            after = fh.read()
        # Guard against a vacuous pass: the file must actually have been rewritten.
        self.assertNotEqual(before, after)

        with open(os.path.join(self.repo, MANIFEST), encoding="ascii") as fh:
            doc = json.load(fh)
        self.assertEqual(doc["binaries"][0]["size"], len(MZ))
        self.assertEqual(list(doc), ["binaries", "_README"])
        self.assertEqual(doc["_README"], ["a doc line"])
        self.assertEqual(doc["binaries"][0]["notes"], "keep me")
        self.assertEqual(list(doc["binaries"][0]),
                         ["path", "version", "upstream", "asset",
                          "sha256", "size", "notes"])

    def test_update_writes_lf_only(self):
        """The repo is `* text=auto eol=lf`; a CRLF rewrite would churn the file."""
        path = self.setup_clean()
        # Seed the manifest with CRLF so a rewrite is both required and visible;
        # otherwise this test passes without --update having done anything.
        full = os.path.join(self.repo, MANIFEST.replace("/", os.sep))
        with open(full, "rb") as fh:
            crlf = fh.read().replace(b"\n", b"\r\n")
        self.write(MANIFEST, crlf)
        self.write(path, MZ + b"x")

        code, out = self.run_checker("--update", path)
        self.assertEqual(code, 0, out)
        with open(full, "rb") as fh:
            raw = fh.read()
        self.assertNotIn(b"\r\n", raw)
        self.assertTrue(raw.endswith(b"\n"))
        self.assertEqual(json.loads(raw)["binaries"][0]["size"], len(MZ) + 1)

    def test_update_accepts_windows_and_dot_slash_spellings(self):
        path = self.setup_clean()
        self.write(path, MZ + b"y")
        code, out = self.run_checker("--update", "./" + path)
        self.assertEqual(code, 0, out)
        self.write(path, MZ + b"z")
        code, out = self.run_checker("--update", path.replace("/", "\\"))
        self.assertEqual(code, 0, out)

    def test_update_rejects_unknown_path(self):
        self.setup_clean()
        code, out = self.run_checker("--update", "tools/nope.exe")
        self.assertEqual(code, 2)
        self.assertIn("no such entry", out)

    def test_update_is_idempotent(self):
        path = self.setup_clean()
        code, out = self.run_checker("--update", path)
        self.assertEqual(code, 0)
        self.assertIn("already up to date", out)


class TestCli(CheckerTestCase):
    def test_list(self):
        path = self.setup_clean()
        out = self.assertPasses("--list")
        self.assertIn(path, out)
        self.assertIn("v1.0.0", out)

    def test_help(self):
        self.setup_clean()
        code, out = self.run_checker("--help")
        self.assertEqual(code, 0)
        self.assertIn("usage:", out)

    def test_unknown_option(self):
        self.setup_clean()
        code, out = self.run_checker("--bogus")
        self.assertEqual(code, 2)
        self.assertIn("unknown option", out)

    def test_mutually_exclusive_flags(self):
        self.setup_clean()
        code, out = self.run_checker("--staged", "--list")
        self.assertEqual(code, 2)
        self.assertIn("mutually exclusive", out)

    def test_paths_without_update(self):
        self.setup_clean()
        code, out = self.run_checker("tools/vendor/app.exe")
        self.assertEqual(code, 2)
        self.assertIn("only accepted with --update", out)

    def test_update_without_paths(self):
        self.setup_clean()
        code, out = self.run_checker("--update")
        self.assertEqual(code, 2)
        self.assertIn("at least one path", out)

    def test_runs_from_a_subdirectory(self):
        """git ls-files and `git show :path` are both cwd-relative."""
        self.setup_clean()
        sub = os.path.join(self.repo, "tools", "vendor")
        proc = subprocess.run([sys.executable, "-B", CHECKER], cwd=sub,
                              capture_output=True, text=True)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("1 binary verified", proc.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
